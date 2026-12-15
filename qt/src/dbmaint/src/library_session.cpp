#include "session.h"

#include "arp/db/database.h"

#include <QByteArray>
#include <QString>
#include <QThread>

namespace arp {
namespace dbmaint {

/* 会话走 arp::db::Database：驱动库、C ABI 和口令读取都在 arp_db 里。这里只管配置与会话生命周期。 */
struct LibrarySession::Data {
    QString iniPath;
    arp::db::DatabaseConfig config;
    arp::db::Database *db;

    Data()
        : db(0)
    {
    }
};

LibrarySession::LibrarySession()
    : d(new Data())
{
}

LibrarySession::~LibrarySession()
{
    close();
    delete d;
}

bool LibrarySession::loadIni(const QString &iniPath, QString *errorMessage)
{
    close();
    arp::db::DatabaseConfig config;
    if (!arp::db::Database::loadConfig(iniPath, &config, errorMessage)) {
        return false;
    }
    /* 口令只允许从 ARP_DB_PASSWORD 读，错误信息里不带变量的值。 */
    if (!config.passwordEnv.isEmpty() && config.passwordEnv != QLatin1String("ARP_DB_PASSWORD")) {
        if (errorMessage != 0) {
            *errorMessage = QString::fromUtf8("口令只能从环境变量 ARP_DB_PASSWORD 读取");
        }
        return false;
    }
    d->iniPath = iniPath;
    d->config = config;
    return true;
}

bool LibrarySession::open(QString *errorMessage)
{
    close();
    if (d->iniPath.isEmpty()) {
        if (errorMessage != 0) {
            *errorMessage = QString::fromUtf8("还没有读取配置");
        }
        return false;
    }
    /* 先查口令变量，免得驱动库没装时报错信息里看不到它。 */
    if (!d->config.passwordEnv.isEmpty()
        && !qEnvironmentVariableIsSet(d->config.passwordEnv.toUtf8().constData())) {
        if (errorMessage != 0) {
            *errorMessage = QString::fromUtf8("未设置环境变量: %1").arg(d->config.passwordEnv);
        }
        return false;
    }
    arp::db::Database *db = new arp::db::Database();
    if (!db->loadFromIni(d->iniPath, errorMessage) || !db->open(errorMessage)) {
        delete db;
        return false;
    }
    d->db = db;
    return true;
}

void LibrarySession::close()
{
    if (d->db != 0) {
        d->db->close();
        delete d->db;
        d->db = 0;
    }
}

bool LibrarySession::isOpen() const
{
    return d->db != 0 && d->db->isOpen();
}

bool LibrarySession::exec(const QString &sql, QString *errorMessage)
{
    if (d->db == 0) {
        if (errorMessage != 0) {
            *errorMessage = QString::fromUtf8("连接未打开");
        }
        return false;
    }
    return d->db->exec(sql, errorMessage);
}

bool LibrarySession::query(const QString &sql,
                           RowCallback callback,
                           void *userData,
                           QString *errorMessage)
{
    if (d->db == 0) {
        if (errorMessage != 0) {
            *errorMessage = QString::fromUtf8("连接未打开");
        }
        return false;
    }
    return d->db->query(sql, callback, userData, errorMessage);
}

bool LibrarySession::execScript(const QString &path, QString *errorMessage)
{
    if (d->db == 0) {
        if (errorMessage != 0) {
            *errorMessage = QString::fromUtf8("连接未打开");
        }
        return false;
    }
    int statementCount = 0;
    return d->db->execScript(path, &statementCount, errorMessage);
}

arp::db::Database *LibrarySession::database() const
{
    return d->db;
}

SqlDialect LibrarySession::dialect() const
{
    return sessionDialectOf(d->config.driver);
}

QString LibrarySession::driverName() const
{
    return d->config.driver;
}

QString LibrarySession::host() const
{
    return d->config.host;
}

QString LibrarySession::databaseName() const
{
    return d->config.database;
}

QString LibrarySession::userName() const
{
    return d->config.user;
}

QString LibrarySession::libraryPath() const
{
    return d->config.library;
}

bool extractDatabaseConfig(const arp::db::Database *database, arp::db::DatabaseConfig *config)
{
    if (database == nullptr || config == nullptr) {
        return false;
    }
    arp::db::DatabaseConfig out;
    out.driver = database->driver();
    out.library = database->libraryPath();
    if (out.library.isEmpty()) {
        out.library = database->libraryName();
    }
    out.host = database->host();
    out.port = database->port();
    out.database = database->databaseName();
    out.user = database->user();
    out.passwordEnv = database->passwordEnv();
    if (out.driver.isEmpty() || out.library.isEmpty()) {
        return false;
    }
    *config = out;
    return true;
}

bool isSqliteMemoryDatabase(const arp::db::DatabaseConfig &config)
{
    if (config.driver.compare(QLatin1String("sqlite"), Qt::CaseInsensitive) != 0) {
        return false;
    }
    const QString name = config.database.trimmed();
    if (name.isEmpty() || name.compare(QLatin1String(":memory:"), Qt::CaseInsensitive) == 0) {
        return true;
    }
    return name.startsWith(QLatin1String("file:"), Qt::CaseInsensitive)
           && name.contains(QLatin1String("mode=memory"), Qt::CaseInsensitive)
           && !name.contains(QLatin1String("cache=shared"), Qt::CaseInsensitive);
}

OwnedDatabaseSession::OwnedDatabaseSession()
{
}

OwnedDatabaseSession::~OwnedDatabaseSession()
{
    close();
}

bool OwnedDatabaseSession::open(const arp::db::DatabaseConfig &config, QString *errorMessage)
{
    close();
    std::unique_ptr<arp::db::Database> fresh(new arp::db::Database());
    if (!fresh->loadFromConfig(config, QString(), errorMessage) || !fresh->open(errorMessage)) {
        return false;
    }
    m_driver = config.driver;
    m_db = std::move(fresh);
    return true;
}

void OwnedDatabaseSession::close()
{
    if (m_db) {
        m_db->close();
        m_db.reset();
    }
    m_driver.clear();
}

bool OwnedDatabaseSession::isOpen() const
{
    return m_db && m_db->isOpen();
}

bool OwnedDatabaseSession::exec(const QString &sql, QString *errorMessage)
{
    if (!isOpen()) {
        if (errorMessage != nullptr) {
            *errorMessage = QString::fromUtf8("连接未打开");
        }
        return false;
    }
    return m_db->exec(sql, errorMessage);
}

bool OwnedDatabaseSession::query(const QString &sql,
                                 RowCallback callback,
                                 void *userData,
                                 QString *errorMessage)
{
    if (!isOpen()) {
        if (errorMessage != nullptr) {
            *errorMessage = QString::fromUtf8("连接未打开");
        }
        return false;
    }
    return m_db->query(sql, callback, userData, errorMessage);
}

SqlDialect OwnedDatabaseSession::dialect() const
{
    return sessionDialectOf(m_driver);
}

arp::db::Database *OwnedDatabaseSession::database() const
{
    return m_db.get();
}

BorrowedDatabaseSession::BorrowedDatabaseSession(arp::db::Database *database)
    : m_database(database)
    , m_ownerThread(QThread::currentThread())
{
}

bool BorrowedDatabaseSession::sameThread(QString *errorMessage) const
{
    if (QThread::currentThread() != m_ownerThread) {
        if (errorMessage != nullptr) {
            *errorMessage = QString::fromUtf8("数据库连接不能跨线程使用");
        }
        return false;
    }
    return true;
}

bool BorrowedDatabaseSession::isOpen() const
{
    return m_database != nullptr && QThread::currentThread() == m_ownerThread && m_database->isOpen();
}

bool BorrowedDatabaseSession::exec(const QString &sql, QString *errorMessage)
{
    if (!sameThread(errorMessage)) {
        return false;
    }
    if (m_database == nullptr || !m_database->isOpen()) {
        if (errorMessage != nullptr) {
            *errorMessage = QString::fromUtf8("连接未打开");
        }
        return false;
    }
    return m_database->exec(sql, errorMessage);
}

bool BorrowedDatabaseSession::query(const QString &sql,
                                    RowCallback callback,
                                    void *userData,
                                    QString *errorMessage)
{
    if (!sameThread(errorMessage)) {
        return false;
    }
    if (m_database == nullptr || !m_database->isOpen()) {
        if (errorMessage != nullptr) {
            *errorMessage = QString::fromUtf8("连接未打开");
        }
        return false;
    }
    return m_database->query(sql, callback, userData, errorMessage);
}

SqlDialect BorrowedDatabaseSession::dialect() const
{
    if (m_database == nullptr || QThread::currentThread() != m_ownerThread) {
        return SqlDialectOracle;
    }
    return sessionDialectOf(m_database->driver());
}

arp::db::Database *BorrowedDatabaseSession::database() const
{
    return QThread::currentThread() == m_ownerThread ? m_database : nullptr;
}

ScopedArchiveDb::ScopedArchiveDb(arp::db::Database *hostDb, QString *errorMessage)
    : m_active(nullptr)
{
    if (hostDb == nullptr || !hostDb->isOpen()) {
        if (errorMessage != nullptr) {
            *errorMessage = QString::fromUtf8("连接未打开");
        }
        return;
    }
    arp::db::DatabaseConfig config;
    if (!hostDb->inTransaction() && extractDatabaseConfig(hostDb, &config)
        && !isSqliteMemoryDatabase(config)) {
        QString cloneError;
        if (m_owned.open(config, &cloneError)) {
            m_active = m_owned.database();
            return;
        }
    }
    m_active = hostDb;
}

arp::db::Database *ScopedArchiveDb::database() const
{
    return m_active;
}

} // namespace dbmaint
} // namespace arp
