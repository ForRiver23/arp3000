#ifndef ARP_DB_QT_SQL_DRIVER_IMPL_INC
#define ARP_DB_QT_SQL_DRIVER_IMPL_INC

#if !defined(ARP_DB_QT_DRIVER) || !defined(ARP_DB_DRIVER_TAG) || !defined(ARP_DB_CONNECT_ODBC)
#error "driver TU must define ARP_DB_QT_DRIVER, ARP_DB_DRIVER_TAG and ARP_DB_CONNECT_ODBC"
#endif

#ifndef ARP_DB_DRIVER_BUILD
#error "ARP_DB_DRIVER_BUILD is required"
#endif

#if ARP_DB_CONNECT_ODBC
#  ifndef ARP_DB_ODBC_DRIVER
#    error "ODBC driver name is not defined"
#  endif
#endif

#include "arp_db_api.h"

#include <QByteArray>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QString>
#include <QVariant>
#include <QVector>

#include <cstring>
#include <exception>
#include <new>

static_assert(ARP_DB_API_VERSION == 1, "arp_db ABI version is 1");

namespace {

struct ApiState {
    ArpDbApi api;
    QByteArray lastError;
    QVector<ArpDbConnection *> connections;
    unsigned nextId;

    ApiState()
        : nextId(0)
    {
        std::memset(&api, 0, sizeof(api));
    }
};

struct ConnectionState {
    QString name;
    QString password;
};

static QString textFrom(const char *text)
{
    if (!text)
        return QString();
    return QString::fromUtf8(text);
}

static QString scrubPassword(QString text, const QString &password)
{
    if (!password.isEmpty())
        text.replace(password, QLatin1String("***"));
    return text;
}

static void setError(ApiState *state, const QString &message, const QString &password)
{
    state->lastError = scrubPassword(message, password).toUtf8();
}

static ApiState *stateFrom(ArpDbApi *api)
{
    if (!api || !api->impl)
        return nullptr;
    return static_cast<ApiState *>(api->impl);
}

static void removeNamed(const QString &name)
{
    if (!QSqlDatabase::contains(name))
        return;
    {
        QSqlDatabase db = QSqlDatabase::database(name, false);
        if (db.isValid())
            db.close();
    }
    QSqlDatabase::removeDatabase(name);
}

static ConnectionState *findConnection(ApiState *state, ArpDbConnection *connection, bool remove)
{
    if (!state || !connection)
        return nullptr;
    for (int i = 0; i < state->connections.size(); ++i) {
        if (state->connections.at(i) != connection)
            continue;
        if (remove)
            state->connections.removeAt(i);
        return reinterpret_cast<ConnectionState *>(connection);
    }
    return nullptr;
}

static void closeConnection(ApiState *state, ArpDbConnection *connection)
{
    ConnectionState *conn = findConnection(state, connection, true);
    if (!conn)
        return;
    removeNamed(conn->name);
    conn->password.fill(QLatin1Char('\0'));
    conn->password.clear();
    delete conn;
}

static void applyConnection(QSqlDatabase *db,
                            const QString &host,
                            int port,
                            const QString &database,
                            const QString &user,
                            const QString &password)
{
#if ARP_DB_CONNECT_ODBC
    if (database.contains(QLatin1Char('='))) {
        db->setDatabaseName(database);
    } else {
        QString connectionString = QString::fromLatin1("DRIVER={");
        connectionString += QLatin1String(ARP_DB_ODBC_DRIVER);
        connectionString += QLatin1Char('}');
        if (!host.isEmpty()) {
            connectionString += QLatin1String(";SERVER=");
            connectionString += host;
        }
        if (port > 0) {
            connectionString += QLatin1String(";TCP_PORT=");
            connectionString += QString::number(port);
        }
        if (!database.isEmpty()) {
            connectionString += QLatin1String(";DATABASE=");
            connectionString += database;
        }
        db->setDatabaseName(connectionString);
    }
#else
    db->setHostName(host);
    db->setPort(port);
    db->setDatabaseName(database);
#endif
    db->setUserName(user);
    db->setPassword(password);
}

static int openImpl(ApiState *state, const ArpDbOpenParams *params, ArpDbConnection **outConnection)
{
    if (!outConnection) {
        setError(state, QString::fromUtf8(u8"open 参数为空"), QString());
        return ARP_DB_ERR_ARGUMENT;
    }
    *outConnection = nullptr;
    if (!params) {
        setError(state, QString::fromUtf8(u8"open 参数为空"), QString());
        return ARP_DB_ERR_ARGUMENT;
    }
    if (params->port < 0 || params->port > 65535) {
        setError(state, QString::fromUtf8(u8"端口超出范围"), QString());
        return ARP_DB_ERR_ARGUMENT;
    }

    const QString password = textFrom(params->password);
    const QString host = textFrom(params->host);
    const QString database = textFrom(params->database);
    const QString user = textFrom(params->user);
    const QString qtDriver = QString::fromLatin1(ARP_DB_QT_DRIVER);

    if (!QSqlDatabase::isDriverAvailable(qtDriver)) {
        setError(state,
                 QString::fromUtf8(u8"Qt SQL 驱动不可用: ") + qtDriver,
                 password);
        return ARP_DB_ERR_OPEN;
    }

    state->nextId += 1;
    const QString connectionName =
        QString::fromLatin1("arpdb-" ARP_DB_DRIVER_TAG "-%1-%2")
            .arg(static_cast<qulonglong>(reinterpret_cast<quintptr>(state)))
            .arg(state->nextId);

    QSqlDatabase db = QSqlDatabase::addDatabase(qtDriver, connectionName);
    if (!db.isValid()) {
        const QString err = db.lastError().text();
        db = QSqlDatabase();
        removeNamed(connectionName);
        setError(state,
                 err.isEmpty() ? QString::fromUtf8(u8"无法创建连接") : err,
                 password);
        return ARP_DB_ERR_OPEN;
    }

    applyConnection(&db, host, params->port, database, user, password);
    if (!db.open()) {
        const QString err = db.lastError().text();
        db.close();
        db = QSqlDatabase();
        removeNamed(connectionName);
        setError(state,
                 err.isEmpty() ? QString::fromUtf8(u8"无法打开连接") : err,
                 password);
        return ARP_DB_ERR_OPEN;
    }

    ConnectionState *conn = nullptr;
    try {
        conn = new ConnectionState();
    } catch (const std::bad_alloc &) {
        db.close();
        db = QSqlDatabase();
        removeNamed(connectionName);
        setError(state, QString::fromUtf8(u8"内存不足"), password);
        return ARP_DB_ERR_OPEN;
    }
    conn->name = connectionName;
    conn->password = password;
    state->connections.append(reinterpret_cast<ArpDbConnection *>(conn));
    *outConnection = reinterpret_cast<ArpDbConnection *>(conn);
    state->lastError.clear();
    return ARP_DB_OK;
}

static int execImpl(ApiState *state, ArpDbConnection *connection, const char *sql)
{
    ConnectionState *conn = findConnection(state, connection, false);
    if (!conn) {
        setError(state, QString::fromUtf8(u8"连接未打开"), QString());
        return ARP_DB_ERR_CLOSED;
    }
    if (!sql || sql[0] == '\0') {
        setError(state, QString::fromUtf8(u8"SQL 为空"), conn->password);
        return ARP_DB_ERR_ARGUMENT;
    }
    if (!QSqlDatabase::contains(conn->name)) {
        setError(state, QString::fromUtf8(u8"连接已关闭"), conn->password);
        return ARP_DB_ERR_CLOSED;
    }

    QSqlDatabase db = QSqlDatabase::database(conn->name, false);
    QSqlQuery query(db);
    if (!query.exec(QString::fromUtf8(sql))) {
        const QString err = query.lastError().text();
        setError(state,
                 err.isEmpty() ? QString::fromUtf8(u8"执行失败") : err,
                 conn->password);
        return ARP_DB_ERR_EXEC;
    }
    state->lastError.clear();
    return ARP_DB_OK;
}

static int queryImpl(ApiState *state,
                     ArpDbConnection *connection,
                     const char *sql,
                     ArpDbRowCallback callback,
                     void *userData)
{
    ConnectionState *conn = findConnection(state, connection, false);
    if (!conn) {
        setError(state, QString::fromUtf8(u8"连接未打开"), QString());
        return ARP_DB_ERR_CLOSED;
    }
    if (!callback) {
        setError(state, QString::fromUtf8(u8"query 回调为空"), conn->password);
        return ARP_DB_ERR_ARGUMENT;
    }
    if (!sql || sql[0] == '\0') {
        setError(state, QString::fromUtf8(u8"SQL 为空"), conn->password);
        return ARP_DB_ERR_ARGUMENT;
    }
    if (!QSqlDatabase::contains(conn->name)) {
        setError(state, QString::fromUtf8(u8"连接已关闭"), conn->password);
        return ARP_DB_ERR_CLOSED;
    }

    QSqlDatabase db = QSqlDatabase::database(conn->name, false);
    QSqlQuery query(db);
    query.setForwardOnly(true);
    if (!query.exec(QString::fromUtf8(sql))) {
        const QString err = query.lastError().text();
        setError(state,
                 err.isEmpty() ? QString::fromUtf8(u8"查询失败") : err,
                 conn->password);
        return ARP_DB_ERR_QUERY;
    }

    const QSqlRecord record = query.record();
    const int columnCount = record.count();
    QVector<QByteArray> names(columnCount);
    QVector<const char *> namePtrs(columnCount);
    for (int i = 0; i < columnCount; ++i) {
        names[i] = record.fieldName(i).toUtf8();
        namePtrs[i] = names[i].constData();
    }

    while (query.next()) {
        QVector<QByteArray> values(columnCount);
        QVector<const char *> valuePtrs(columnCount);
        for (int column = 0; column < columnCount; ++column) {
            if (query.isNull(column)) {
                valuePtrs[column] = nullptr;
            } else {
                values[column] = query.value(column).toString().toUtf8();
                valuePtrs[column] = values[column].constData();
            }
        }
        const int stop = callback(userData,
                                  columnCount,
                                  columnCount > 0 ? namePtrs.constData() : nullptr,
                                  columnCount > 0 ? valuePtrs.constData() : nullptr);
        if (stop != 0)
            break;
    }

    state->lastError.clear();
    return ARP_DB_OK;
}

static const char *apiLastError(ArpDbApi *api)
{
    ApiState *state = stateFrom(api);
    if (!state)
        return "";
    return state->lastError.constData();
}

static void apiDestroy(ArpDbApi *api)
{
    ApiState *state = stateFrom(api);
    if (!state)
        return;
    try {
        QVector<ArpDbConnection *> leftover;
        leftover.reserve(state->connections.size());
        for (int i = 0; i < state->connections.size(); ++i)
            leftover.append(state->connections.at(i));
        for (int i = 0; i < leftover.size(); ++i)
            closeConnection(state, leftover.at(i));
    } catch (...) {
    }
    delete state;
}

static void apiClose(ArpDbApi *api, ArpDbConnection *connection)
{
    ApiState *state = stateFrom(api);
    if (!state)
        return;
    try {
        closeConnection(state, connection);
    } catch (...) {
    }
}

static int apiOpen(ArpDbApi *api, const ArpDbOpenParams *params, ArpDbConnection **outConnection)
{
    ApiState *state = stateFrom(api);
    if (!state)
        return ARP_DB_ERR_ARGUMENT;
    try {
        return openImpl(state, params, outConnection);
    } catch (const std::exception &ex) {
        const QString password = (params && params->password)
            ? QString::fromUtf8(params->password)
            : QString();
        setError(state, QString::fromUtf8(ex.what()), password);
        return ARP_DB_ERR_OPEN;
    } catch (...) {
        setError(state, QString::fromUtf8(u8"打开连接异常"), QString());
        return ARP_DB_ERR_OPEN;
    }
}

static int apiExec(ArpDbApi *api, ArpDbConnection *connection, const char *sql)
{
    ApiState *state = stateFrom(api);
    if (!state)
        return ARP_DB_ERR_ARGUMENT;
    try {
        return execImpl(state, connection, sql);
    } catch (const std::exception &ex) {
        setError(state, QString::fromUtf8(ex.what()), QString());
        return ARP_DB_ERR_EXEC;
    } catch (...) {
        setError(state, QString::fromUtf8(u8"执行异常"), QString());
        return ARP_DB_ERR_EXEC;
    }
}

static int apiQuery(ArpDbApi *api,
                    ArpDbConnection *connection,
                    const char *sql,
                    ArpDbRowCallback callback,
                    void *userData)
{
    ApiState *state = stateFrom(api);
    if (!state)
        return ARP_DB_ERR_ARGUMENT;
    try {
        return queryImpl(state, connection, sql, callback, userData);
    } catch (const std::exception &ex) {
        setError(state, QString::fromUtf8(ex.what()), QString());
        return ARP_DB_ERR_QUERY;
    } catch (...) {
        setError(state, QString::fromUtf8(u8"查询异常"), QString());
        return ARP_DB_ERR_QUERY;
    }
}

}

extern "C" ARP_DB_DRIVER_EXPORT ArpDbApi *arp_db_create(int api_version)
{
    if (api_version != ARP_DB_API_VERSION)
        return nullptr;
    try {
        ApiState *state = new ApiState();
        state->api.destroy = &apiDestroy;
        state->api.open = &apiOpen;
        state->api.close = &apiClose;
        state->api.exec = &apiExec;
        state->api.query = &apiQuery;
        state->api.last_error = &apiLastError;
        state->api.impl = state;
        return &state->api;
    } catch (...) {
        return nullptr;
    }
}

#endif
