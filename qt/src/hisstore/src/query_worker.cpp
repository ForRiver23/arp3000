#include "arp/hisstore/query_worker.h"

#include "arp/hisstore/history_backend.h"
#include "arp/hisstore/history_store_config.h"

#include "arp/db/database.h"

#include <QElapsedTimer>
#include <QMutex>
#include <QMutexLocker>
#include <QThread>
#include <QWaitCondition>

#include <memory>

namespace arp {
namespace hisstore {

namespace {

/*
 * 按界面线程那条连接的配置在本线程开一条新连接：直接按配置对象装载，不经文件。
 * 配置里没有口令，只有口令环境变量名；驱动库是宿主实际装载的路径（libraryPath），已经解析过。
 */
bool openCopy(const arp::db::DatabaseConfig &config, arp::db::Database *db, QString *error) {
    return db->loadFromConfig(config, QString(), error) && db->open(error);
}

} // namespace

QueryContext::QueryContext(HistoryBackend *backend, arp::db::Database *database, quint64 ticket,
                           const std::atomic<quint64> *latest)
    : m_backend(backend)
    , m_database(database)
    , m_ticket(ticket)
    , m_latest(latest)
{
}

HistoryBackend *QueryContext::backend() const {
    return m_backend;
}

arp::db::Database *QueryContext::database() const {
    return m_database;
}

bool QueryContext::cancelled() const {
    return m_latest != nullptr && m_latest->load() != m_ticket;
}

/* 工作线程和它与界面线程共用的状态（都在 mutex 下）。 */
class QueryWorker::Thread : public QThread {
public:
    explicit Thread(QueryWorker *owner)
        : m_owner(owner)
        , m_latest(0)
        , m_stopping(false)
        , m_nextTicket(0)
        , m_pendingTicket(0)
        , m_runningTicket(0)
        , m_lastTicket(0)
        , m_lastOk(false)
        , m_sourceVersion(0)
        , m_useConfig(false)
        , m_external(nullptr)
    {
    }

    void run() override;
    bool doneLocked(quint64 ticket) const {
        return ticket != m_pendingTicket && ticket != m_runningTicket;
    }

    QueryWorker *m_owner;
    std::atomic<quint64> m_latest;
    mutable QMutex m_mutex;
    QWaitCondition m_changed;
    bool m_stopping;
    quint64 m_nextTicket;
    quint64 m_pendingTicket;
    Job m_pendingJob;
    quint64 m_runningTicket;
    quint64 m_lastTicket;
    bool m_lastOk;
    QString m_lastError;
    int m_sourceVersion;
    bool m_useConfig;
    arp::db::DatabaseConfig m_config;
    HistoryBackend *m_external;
};

void QueryWorker::Thread::run() {
    /* 本线程的连接：在这里开、用、关。 */
    std::unique_ptr<arp::db::Database> db;
    /* 历史后端按本进程的历史存放位置建（关系库或 ClickHouse，history_store_config.h），
     * 关系库后端用本线程这条连接，ClickHouse 后端用它读登记。 */
    std::unique_ptr<HistoryBackend> historyBackend;
    int openedVersion = -1;
    bool reopen = false;
    for (;;) {
        Job job;
        quint64 ticket = 0;
        int version = 0;
        bool useConfig = false;
        arp::db::DatabaseConfig config;
        HistoryBackend *external = nullptr;
        {
            QMutexLocker lock(&m_mutex);
            while (!m_stopping && m_pendingTicket == 0) {
                m_changed.wait(&m_mutex);
            }
            if (m_stopping) {
                break;
            }
            job = m_pendingJob;
            ticket = m_pendingTicket;
            m_pendingJob = Job();
            m_pendingTicket = 0;
            m_runningTicket = ticket;
            version = m_sourceVersion;
            useConfig = m_useConfig;
            config = m_config;
            external = m_external;
        }
        QString error;
        HistoryBackend *backend = external;
        if (useConfig) {
            if (db == nullptr || version != openedVersion || reopen) {
                historyBackend.reset();
                db.reset();
                openedVersion = version;
                reopen = false;
                std::unique_ptr<arp::db::Database> fresh(new arp::db::Database);
                if (openCopy(config, fresh.get(), &error)) {
                    db = std::move(fresh);
                    historyBackend = createHistoryBackend(defaultHistoryStore(), db.get(), &error);
                    if (!historyBackend) {
                        error = QStringLiteral("历史数据的存放位置不可用：%1").arg(error);
                        /* 下一次查询再试一次（例如口令环境变量后来设上了）。 */
                        reopen = true;
                    }
                } else {
                    error = QStringLiteral("查询连不上数据库：%1").arg(error);
                }
            }
            backend = historyBackend.get();
        } else if (db != nullptr) {
            historyBackend.reset();
            db.reset();
            openedVersion = -1;
        }
        bool ok = false;
        if (backend == nullptr) {
            if (error.isEmpty()) {
                error = QStringLiteral("没有接入数据库");
            }
        } else {
            const QueryContext context(backend, useConfig ? db.get() : nullptr, ticket, &m_latest);
            ok = job(context, &error);
            /* 用库时查询出错多半是连接断了，下一次重开；被新查询取代而停下的不算。 */
            reopen = !ok && useConfig && !context.cancelled();
        }
        /* 先发 finished 再算跑完：wait 返回时 finished 已经排进接收方的事件队列。 */
        emit m_owner->finished(ticket, ok, error);
        {
            QMutexLocker lock(&m_mutex);
            m_runningTicket = 0;
            m_lastTicket = ticket;
            m_lastOk = ok;
            m_lastError = error;
            m_changed.wakeAll();
        }
    }
    historyBackend.reset();
    db.reset();
}

QueryWorker::QueryWorker(QObject *parent)
    : QObject(parent)
    , m_thread(new Thread(this))
{
}

QueryWorker::~QueryWorker() {
    {
        QMutexLocker lock(&m_thread->m_mutex);
        m_thread->m_stopping = true;
        m_thread->m_latest.store(0);
        m_thread->m_pendingJob = Job();
        m_thread->m_pendingTicket = 0;
        m_thread->m_changed.wakeAll();
    }
    m_thread->wait();
    delete m_thread;
}

void QueryWorker::useDatabase(const arp::db::Database *source) {
    QMutexLocker lock(&m_thread->m_mutex);
    m_thread->m_useConfig = source != nullptr;
    m_thread->m_external = nullptr;
    m_thread->m_config = arp::db::DatabaseConfig();
    if (source != nullptr) {
        m_thread->m_config.driver = source->driver();
        m_thread->m_config.library = source->libraryPath();
        m_thread->m_config.host = source->host();
        m_thread->m_config.port = source->port();
        m_thread->m_config.database = source->databaseName();
        m_thread->m_config.user = source->user();
        m_thread->m_config.passwordEnv = source->passwordEnv();
    }
    ++m_thread->m_sourceVersion;
}

void QueryWorker::useBackend(HistoryBackend *backend) {
    QMutexLocker lock(&m_thread->m_mutex);
    m_thread->m_useConfig = false;
    m_thread->m_external = backend;
    ++m_thread->m_sourceVersion;
}

bool QueryWorker::hasSource() const {
    QMutexLocker lock(&m_thread->m_mutex);
    return m_thread->m_useConfig || m_thread->m_external != nullptr;
}

quint64 QueryWorker::submit(const Job &job) {
    QMutexLocker lock(&m_thread->m_mutex);
    const quint64 ticket = ++m_thread->m_nextTicket;
    m_thread->m_latest.store(ticket);
    m_thread->m_pendingTicket = ticket;
    m_thread->m_pendingJob = job;
    m_thread->m_changed.wakeAll();
    if (!m_thread->isRunning()) {
        m_thread->start();
    }
    return ticket;
}

bool QueryWorker::wait(quint64 ticket, int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    QMutexLocker lock(&m_thread->m_mutex);
    while (!m_thread->doneLocked(ticket)) {
        if (timeoutMs < 0) {
            m_thread->m_changed.wait(&m_thread->m_mutex);
            continue;
        }
        const qint64 left = timeoutMs - timer.elapsed();
        if (left <= 0) {
            return false;
        }
        m_thread->m_changed.wait(&m_thread->m_mutex, static_cast<unsigned long>(left));
    }
    return true;
}

bool QueryWorker::lastResult(quint64 ticket, bool *ok, QString *error) const {
    QMutexLocker lock(&m_thread->m_mutex);
    if (ticket == 0 || ticket != m_thread->m_lastTicket) {
        return false;
    }
    *ok = m_thread->m_lastOk;
    *error = m_thread->m_lastError;
    return true;
}

bool QueryWorker::isBusy() const {
    QMutexLocker lock(&m_thread->m_mutex);
    return m_thread->m_pendingTicket != 0 || m_thread->m_runningTicket != 0;
}

} // namespace hisstore
} // namespace arp
