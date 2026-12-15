#include "worker.h"

#include "maint_text.h"

#include <QDate>
#include <QMetaType>
#include <QMutexLocker>
#include <QThread>

#include <memory>

namespace arp {
namespace dbmaint {

namespace {

class WorkerProgress : public ProgressSink {
public:
    explicit WorkerProgress(TaskWorker *worker, QAtomicInt *cancel)
        : m_worker(worker)
        , m_cancel(cancel) {
    }

    void report(int done, int total, const QString &text)
    {
        if (m_worker != 0) {
            emit m_worker->taskProgress(done, total, text);
        }
    }

    bool cancelled() const
    {
        return m_cancel != 0 && m_cancel->loadAcquire() != 0;
    }

private:
    TaskWorker *m_worker;
    QAtomicInt *m_cancel;
};

} // namespace

struct TaskWorker::SessionLease {
    std::unique_ptr<OwnedDatabaseSession> owned;
    Session *session;

    SessionLease()
        : session(nullptr)
    {
    }
};

TaskWorker::TaskWorker(QAtomicInt *cancel, QObject *parent)
    : QObject(parent)
    , m_cancel(cancel)
    , m_session(0)
    , m_sessionThread(nullptr)
    , m_sessionHasDatabase(false)
    , m_hasDbConfig(false)
    , m_busy(false)
    , m_planValid(false) {
    qRegisterMetaType<QVector<QStringList> >("QVector<QStringList>");
}

void TaskWorker::setSession(Session *session)
{
    QMutexLocker lock(&m_configMutex);
    m_session = session;
    m_sessionThread = session != nullptr ? QThread::currentThread() : nullptr;
    m_sessionHasDatabase = session != nullptr && session->database() != nullptr;
}

void TaskWorker::setDatabaseConfig(const arp::db::DatabaseConfig &config)
{
    QMutexLocker lock(&m_configMutex);
    m_dbConfig = config;
    m_hasDbConfig = !config.driver.isEmpty() && !config.library.isEmpty();
}

void TaskWorker::clearDatabaseConfig()
{
    QMutexLocker lock(&m_configMutex);
    m_dbConfig = arp::db::DatabaseConfig();
    m_hasDbConfig = false;
}

bool TaskWorker::acquireSession(SessionLease *lease, QString *errorMessage)
{
    bool hasConfig = false;
    arp::db::DatabaseConfig config;
    Session *external = nullptr;
    QThread *ownerThread = nullptr;
    bool externalHasDb = false;
    {
        QMutexLocker lock(&m_configMutex);
        hasConfig = m_hasDbConfig;
        config = m_dbConfig;
        external = m_session;
        ownerThread = m_sessionThread;
        externalHasDb = m_sessionHasDatabase;
    }
    if (hasConfig) {
        lease->owned.reset(new OwnedDatabaseSession());
        if (!lease->owned->open(config, errorMessage)) {
            lease->owned.reset();
            return false;
        }
        lease->session = lease->owned.get();
        return true;
    }
    if (external != nullptr) {
        if ((externalHasDb || external->database() != nullptr)
            && QThread::currentThread() != ownerThread) {
            if (errorMessage != nullptr) {
                *errorMessage = trLine("数据库连接不能跨线程使用");
            }
            return false;
        }
        lease->session = external;
        return true;
    }
    if (errorMessage != nullptr) {
        *errorMessage = trLine("会话未打开");
    }
    return false;
}

bool TaskWorker::begin(const QString &token)
{
    if (m_busy) {
        emit taskFailed(token, trLine("正在执行其他任务"));
        return false;
    }
    m_busy = true;
    if (m_cancel != 0) {
        m_cancel->storeRelease(0);
    }
    return true;
}

void TaskWorker::finish()
{
    m_busy = false;
}

QVector<QStringList> TaskWorker::gridRows(const SqlResult &result) const
{
    QVector<QStringList> rows;
    for (int r = 0; r < result.rows.size(); ++r) {
        QStringList line;
        for (int c = 0; c < result.rows.at(r).size(); ++c) {
            const SqlValue value = result.rows.at(r).at(c);
            line.append(value.isNull ? QString() : value.text);
        }
        rows.append(line);
    }
    return rows;
}

void TaskWorker::reloadUpgrade()
{
    const QString token = QString::fromLatin1(taskid::kUpgradeLoad);
    if (!begin(token)) {
        return;
    }
    UpgradeView view;
    QString error;
    SessionLease lease;
    if (!acquireSession(&lease, &error) || !arp::dbmaint::loadUpgrade(lease.session, &view, &error)) {
        finish();
        emit taskFailed(token, error);
        return;
    }
    QStringList fields;
    fields << (view.hasSys ? QString::fromLatin1("1") : QString::fromLatin1("0"));
    fields << view.sysId << view.cfgVersion << view.updateTime << view.version << view.years;
    fields << (view.hasDb ? QString::fromLatin1("1") : QString::fromLatin1("0"));
    fields << view.dbId << view.modifyFlag << view.dbVersion << view.modifyResult;
    finish();
    emit upgradeReady(fields);
    emit taskMessage(token, true, trLine("已读取版本"));
}

void TaskWorker::writeCfg(QString id, QString version, QString timeText, QString operatorName)
{
    const QString token = QString::fromLatin1(taskid::kUpgradeCfg);
    if (!begin(token)) {
        return;
    }
    QString error;
    SessionLease lease;
    if (!acquireSession(&lease, &error)
        || !writeCfgVersion(lease.session, id, version, timeText, operatorName, &error)) {
        finish();
        emit taskFailed(token, error);
        return;
    }
    UpgradeView view;
    if (!arp::dbmaint::loadUpgrade(lease.session, &view, &error)) {
        finish();
        emit taskFailed(token, error);
        return;
    }
    QStringList fields;
    fields << (view.hasSys ? QString::fromLatin1("1") : QString::fromLatin1("0"));
    fields << view.sysId << view.cfgVersion << view.updateTime << view.version << view.years;
    fields << (view.hasDb ? QString::fromLatin1("1") : QString::fromLatin1("0"));
    fields << view.dbId << view.modifyFlag << view.dbVersion << view.modifyResult;
    finish();
    emit upgradeReady(fields);
    emit taskMessage(token, true, trLine("已写回配置版本和更新时间"));
}

void TaskWorker::previewCleanup()
{
    const QString token = QString::fromLatin1(taskid::kCleanupPreview);
    if (!begin(token)) {
        return;
    }
    CleanupPlan plan;
    QString error;
    SessionLease lease;
    if (!acquireSession(&lease, &error)
        || !arp::dbmaint::previewCleanup(lease.session, QDate::currentDate(), &plan, &error)) {
        m_planValid = false;
        finish();
        emit taskFailed(token, error);
        return;
    }
    m_plan = plan;
    m_planValid = true;
    QStringList titles;
    QStringList tables;
    QStringList notes;
    QStringList totals;
    QStringList deletes;
    QStringList selectable;
    for (int i = 0; i < plan.items.size(); ++i) {
        titles << plan.items.at(i).title;
        tables << plan.items.at(i).table;
        notes << plan.items.at(i).note;
        totals << QString::number(plan.items.at(i).totalCount);
        deletes << QString::number(plan.items.at(i).deleteCount);
        selectable << (plan.items.at(i).selectable ? QString::fromLatin1("1") : QString::fromLatin1("0"));
    }
    finish();
    emit cleanupReady(plan.sysId,
                      plan.yearsText,
                      plan.cutoff,
                      plan.blockReason,
                      plan.canDelete ? QString::fromLatin1("1") : QString::fromLatin1("0"),
                      titles,
                      tables,
                      notes,
                      totals,
                      deletes,
                      selectable);
    emit taskMessage(token, true, plan.canDelete ? trLine("已生成清理预览") : plan.blockReason);
}

void TaskWorker::commitCleanup(QStringList tables)
{
    const QString token = QString::fromLatin1(taskid::kCleanupCommit);
    if (!begin(token)) {
        return;
    }
    if (!m_planValid) {
        finish();
        emit taskFailed(token, trLine("请先预览"));
        return;
    }
    WorkerProgress progress(this, m_cancel);
    QString summary;
    QString error;
    SessionLease lease;
    const bool ok = acquireSession(&lease, &error)
                    && runCleanup(lease.session, m_plan, tables, &progress, &summary, &error);
    m_planValid = false;
    finish();
    if (!ok) {
        emit taskFailed(token, error);
        return;
    }
    emit taskMessage(token, true, summary);
}

void TaskWorker::writeRetention(QString id, QString years, QString operatorName)
{
    const QString token = QString::fromLatin1(taskid::kRetention);
    if (!begin(token)) {
        return;
    }
    QString error;
    SessionLease lease;
    if (!acquireSession(&lease, &error)
        || !arp::dbmaint::writeRetention(lease.session, id, years, operatorName, &error)) {
        finish();
        emit taskFailed(token, error);
        return;
    }
    m_planValid = false;
    finish();
    emit taskMessage(token, true, trLine("已写回历史数据保存年数"));
}

void TaskWorker::loadHistory(QString table)
{
    const QString token = QString::fromLatin1(taskid::kHistory);
    if (!begin(token)) {
        return;
    }
    SqlResult result;
    int total = 0;
    QString error;
    SessionLease lease;
    if (!acquireSession(&lease, &error)
        || !arp::dbmaint::loadHistory(lease.session, table, &result, &total, &error)) {
        finish();
        emit taskFailed(token, error);
        return;
    }
    emit tableReady(token, result.columns, gridRows(result), total);
    finish();
    emit taskMessage(token, true, trLine("已读取历史记录"));
}

} // namespace dbmaint
} // namespace arp
