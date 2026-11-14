#include "dbmaint_session.h"

#include "arp/db/database.h"

#include <QByteArray>
#include <QString>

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
    return d->config.driver.compare(QLatin1String("sqlite"), Qt::CaseInsensitive) == 0
               ? SqlDialectSqlite
               : SqlDialectOracle;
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

} // namespace dbmaint
} // namespace arp
