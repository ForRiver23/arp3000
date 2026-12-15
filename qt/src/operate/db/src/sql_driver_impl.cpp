#include "sql_driver_impl.h"

#include <QAtomicInt>
#include <QByteArray>
#include <QDateTime>
#include <QMetaType>
#include <QSqlDatabase>
#include <QSqlDriver>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QString>
#include <QVariant>
#include <QVector>

#include <climits>
#include <cstring>
#include <exception>
#include <new>

static_assert(ARP_DB_API_VERSION == 4, "arp_db ABI version is 4");

namespace {

struct ApiState {
    ArpDbApi api;
    QByteArray lastError;
    QVector<ArpDbConnection *> connections;
    QString driverTag;
    QString qtDriver;
    QString odbcDriver;
    QString connectOptions;

    ApiState() {
        std::memset(&api, 0, sizeof(api));
    }
};

/*
 * Qt 的连接名在整个进程里共用。同一进程可以有多个 Database（每个一份 ApiState），
 * 所以序号按进程计，名字里再带上 ApiState 的地址，两个 Database 同时打开也不会撞名。
 */
QAtomicInt g_connectionSerial;

struct ConnectionState {
    QString name;
    QString password;
    bool inTransaction;

    ConnectionState()
        : inTransaction(false) {
    }
};

QString textFrom(const char *text) {
    if (text == 0) {
        return QString();
    }
    return QString::fromUtf8(text);
}

QString scrubPassword(QString text, const QString &password) {
    if (!password.isEmpty()) {
        text.replace(password, QLatin1String("***"));
    }
    return text;
}

void setError(ApiState *state, const QString &message, const QString &password) {
    state->lastError = scrubPassword(message, password).toUtf8();
}

ApiState *stateFrom(ArpDbApi *api) {
    if (api == 0 || api->impl == 0) {
        return 0;
    }
    return static_cast<ApiState *>(api->impl);
}

void removeNamed(const QString &name) {
    if (!QSqlDatabase::contains(name)) {
        return;
    }
    {
        QSqlDatabase db = QSqlDatabase::database(name, false);
        if (db.isValid()) {
            db.close();
        }
    }
    QSqlDatabase::removeDatabase(name);
}

ConnectionState *findConnection(ApiState *state, ArpDbConnection *connection, bool remove) {
    if (state == 0 || connection == 0) {
        return 0;
    }
    for (int i = 0; i < state->connections.size(); ++i) {
        if (state->connections.at(i) != connection) {
            continue;
        }
        if (remove) {
            state->connections.removeAt(i);
        }
        return reinterpret_cast<ConnectionState *>(connection);
    }
    return 0;
}

void closeConnection(ApiState *state, ArpDbConnection *connection) {
    ConnectionState *conn = findConnection(state, connection, true);
    if (conn == 0) {
        return;
    }
    /* 关闭时还有进行中的事务就先回滚，不把半截的改动留给数据库自己处理。 */
    if (conn->inTransaction && QSqlDatabase::contains(conn->name)) {
        QSqlDatabase db = QSqlDatabase::database(conn->name, false);
        if (db.isOpen()) {
            db.rollback();
        }
    }
    conn->inTransaction = false;
    removeNamed(conn->name);
    conn->password.fill(QLatin1Char('\0'));
    conn->password.clear();
    delete conn;
}

void applyConnection(QSqlDatabase *db,
                     const ApiState *state,
                     const QString &host,
                     int port,
                     const QString &database,
                     const QString &user,
                     const QString &password) {
    if (!state->odbcDriver.isEmpty()) {
        if (database.contains(QLatin1Char('='))) {
            db->setDatabaseName(database);
        } else {
            QString connectionString = QString::fromLatin1("DRIVER={");
            connectionString += state->odbcDriver;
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
    } else {
        db->setHostName(host);
        if (port > 0) {
            db->setPort(port);
        }
        db->setDatabaseName(database);
    }
    db->setUserName(user);
    db->setPassword(password);
    if (!state->connectOptions.isEmpty()) {
        db->setConnectOptions(state->connectOptions);
    }
}

int openImpl(ApiState *state, const ArpDbOpenParams *params, ArpDbConnection **outConnection) {
    if (outConnection == 0) {
        setError(state, QString::fromUtf8("open 参数为空"), QString());
        return ARP_DB_ERR_ARGUMENT;
    }
    *outConnection = 0;
    if (params == 0) {
        setError(state, QString::fromUtf8("open 参数为空"), QString());
        return ARP_DB_ERR_ARGUMENT;
    }
    if (params->port < 0 || params->port > 65535) {
        setError(state, QString::fromUtf8("端口超出范围"), QString());
        return ARP_DB_ERR_ARGUMENT;
    }

    const QString password = textFrom(params->password);
    const QString host = textFrom(params->host);
    const QString database = textFrom(params->database);
    const QString user = textFrom(params->user);

    if (!state->odbcDriver.isEmpty() && !database.contains(QLatin1Char('='))) {
        auto hasUnsafeOdbcChar = [](const QString &value) {
            return value.contains(QLatin1Char(';')) || value.contains(QLatin1Char('{'))
                   || value.contains(QLatin1Char('}')) || value.contains(QLatin1Char('\r'))
                   || value.contains(QLatin1Char('\n'));
        };
        if (hasUnsafeOdbcChar(host) || hasUnsafeOdbcChar(database)) {
            setError(state, QString::fromUtf8("ODBC 连接参数包含非法分隔符"), password);
            return ARP_DB_ERR_ARGUMENT;
        }
    }

    if (!QSqlDatabase::isDriverAvailable(state->qtDriver)) {
        setError(state, QString::fromUtf8("Qt SQL 驱动不可用: ") + state->qtDriver, password);
        return ARP_DB_ERR_OPEN;
    }

    const QString connectionName =
        QString::fromLatin1("arpdb-%1-%2-%3")
            .arg(state->driverTag)
            .arg(QString::number(reinterpret_cast<quintptr>(state), 16))
            .arg(g_connectionSerial.fetchAndAddOrdered(1) + 1);

    QSqlDatabase db = QSqlDatabase::addDatabase(state->qtDriver, connectionName);
    if (!db.isValid()) {
        const QString err = db.lastError().text();
        db = QSqlDatabase();
        removeNamed(connectionName);
        setError(state, err.isEmpty() ? QString::fromUtf8("无法创建连接") : err, password);
        return ARP_DB_ERR_OPEN;
    }

    applyConnection(&db, state, host, params->port, database, user, password);
    if (!db.open()) {
        const QString err = db.lastError().text();
        db.close();
        db = QSqlDatabase();
        removeNamed(connectionName);
        setError(state, err.isEmpty() ? QString::fromUtf8("无法打开连接") : err, password);
        return ARP_DB_ERR_OPEN;
    }
    /*
     * MySQL 会话初始化，三条语句任一失败都关掉连接报错，不带着半初始化的会话往下走：
     *   SET NAMES utf8mb4：客户端字符集用 utf8mb4（AGENTS.md「字符编码」），中文和四字节字符不变成问号；
     *   ANSI_QUOTES：双引号是标识符（与 Oracle、达梦、SQLite 相同），各模块统一写标准 SQL
     *     （arp/db/sql_dialect.h），不用为 MySQL 换反引号；
     *   time_zone：与本机 Qt::LocalTime 偏移对齐，避免服务器缺省 UTC 导致 DATETIME 读写偏差。
     */
    if (state->driverTag == QLatin1String("mysql")) {
        const int offsetSec = QDateTime::currentDateTime().offsetFromUtc();
        const QChar sign = offsetSec < 0 ? QLatin1Char('-') : QLatin1Char('+');
        const int absSec = offsetSec < 0 ? -offsetSec : offsetSec;
        const QString tz = QStringLiteral("%1%2:%3")
                               .arg(sign)
                               .arg(absSec / 3600, 2, 10, QLatin1Char('0'))
                               .arg((absSec % 3600) / 60, 2, 10, QLatin1Char('0'));
        const QString steps[] = {
            QStringLiteral("SET NAMES utf8mb4"),
            QStringLiteral("SET SESSION sql_mode = CONCAT(@@SESSION.sql_mode, ',ANSI_QUOTES')"),
            QStringLiteral("SET SESSION time_zone = '%1'").arg(tz)};
        const char *const labels[] = {"设置会话字符集 utf8mb4 失败: ",
                                      "设置会话的 ANSI_QUOTES 失败: ",
                                      "设置会话时区失败: "};
        QString failure;
        {
            QSqlQuery session(db);
            for (int i = 0; i < 3 && failure.isEmpty(); ++i) {
                if (!session.exec(steps[i])) {
                    failure = QString::fromUtf8(labels[i]) + session.lastError().text();
                }
            }
        }
        if (!failure.isEmpty()) {
            db.close();
            db = QSqlDatabase();
            removeNamed(connectionName);
            setError(state, failure, password);
            return ARP_DB_ERR_OPEN;
        }
    } else if (state->driverTag == QLatin1String("sqlite")) {
        // 多进程同时访问本地 SQLite（例如 scada 写事件、查询方读表或崩后热日志恢复）时，
        // 留出短暂等锁窗口，避免瞬时碰撞立刻报 database is locked；长独占锁仍会很快返回失败。
        QSqlQuery busy(db);
        busy.exec(QStringLiteral("PRAGMA busy_timeout = 200"));
    }

    ConnectionState *conn = 0;
    try {
        conn = new ConnectionState();
    } catch (const std::bad_alloc &) {
        db.close();
        db = QSqlDatabase();
        removeNamed(connectionName);
        setError(state, QString::fromUtf8("内存不足"), password);
        return ARP_DB_ERR_OPEN;
    }
    conn->name = connectionName;
    conn->password = password;
    state->connections.append(reinterpret_cast<ArpDbConnection *>(conn));
    *outConnection = reinterpret_cast<ArpDbConnection *>(conn);
    state->lastError.clear();
    return ARP_DB_OK;
}

int execImpl(ApiState *state, ArpDbConnection *connection, const char *sql) {
    ConnectionState *conn = findConnection(state, connection, false);
    if (conn == 0) {
        setError(state, QString::fromUtf8("连接未打开"), QString());
        return ARP_DB_ERR_CLOSED;
    }
    if (sql == 0 || sql[0] == '\0') {
        setError(state, QString::fromUtf8("SQL 为空"), conn->password);
        return ARP_DB_ERR_ARGUMENT;
    }
    if (!QSqlDatabase::contains(conn->name)) {
        setError(state, QString::fromUtf8("连接已关闭"), conn->password);
        return ARP_DB_ERR_CLOSED;
    }

    QSqlDatabase db = QSqlDatabase::database(conn->name, false);
    QSqlQuery query(db);
    if (!query.exec(QString::fromUtf8(sql))) {
        const QString err = query.lastError().text();
        setError(state, err.isEmpty() ? QString::fromUtf8("执行失败") : err, conn->password);
        return ARP_DB_ERR_EXEC;
    }
    state->lastError.clear();
    return ARP_DB_OK;
}

int queryImpl(ApiState *state,
              ArpDbConnection *connection,
              const char *sql,
              ArpDbRowCallback callback,
              void *userData) {
    ConnectionState *conn = findConnection(state, connection, false);
    if (conn == 0) {
        setError(state, QString::fromUtf8("连接未打开"), QString());
        return ARP_DB_ERR_CLOSED;
    }
    if (callback == 0) {
        setError(state, QString::fromUtf8("query 回调为空"), conn->password);
        return ARP_DB_ERR_ARGUMENT;
    }
    if (sql == 0 || sql[0] == '\0') {
        setError(state, QString::fromUtf8("SQL 为空"), conn->password);
        return ARP_DB_ERR_ARGUMENT;
    }
    if (!QSqlDatabase::contains(conn->name)) {
        setError(state, QString::fromUtf8("连接已关闭"), conn->password);
        return ARP_DB_ERR_CLOSED;
    }

    QSqlDatabase db = QSqlDatabase::database(conn->name, false);
    QSqlQuery query(db);
    query.setForwardOnly(true);
    if (!query.exec(QString::fromUtf8(sql))) {
        const QString err = query.lastError().text();
        setError(state, err.isEmpty() ? QString::fromUtf8("查询失败") : err, conn->password);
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

    /* 缓冲提到行循环外复用，避免逐行反复分配临时数组。 */
    QVector<QByteArray> values(columnCount);
    QVector<const char *> valuePtrs(columnCount);
    const char *const *nameData = columnCount > 0 ? namePtrs.constData() : 0;
    const char *const *valueData = columnCount > 0 ? valuePtrs.constData() : 0;
    while (query.next()) {
        for (int column = 0; column < columnCount; ++column) {
            if (query.isNull(column)) {
                valuePtrs[column] = 0;
            } else {
                values[column] = query.value(column).toString().toUtf8();
                valuePtrs[column] = values[column].constData();
            }
        }
        const int stop = callback(userData, columnCount, nameData, valueData);
        if (stop != 0) {
            break;
        }
    }

    state->lastError.clear();
    return ARP_DB_OK;
}

extern "C" const char *apiLastError(ArpDbApi *api) {
    ApiState *state = stateFrom(api);
    if (state == 0) {
        return "";
    }
    return state->lastError.constData();
}

extern "C" void apiDestroy(ArpDbApi *api) {
    ApiState *state = stateFrom(api);
    if (state == 0) {
        return;
    }
    try {
        QVector<ArpDbConnection *> leftover;
        leftover.reserve(state->connections.size());
        for (int i = 0; i < state->connections.size(); ++i) {
            leftover.append(state->connections.at(i));
        }
        for (int i = 0; i < leftover.size(); ++i) {
            closeConnection(state, leftover.at(i));
        }
    } catch (...) {
    }
    delete state;
}

extern "C" void apiClose(ArpDbApi *api, ArpDbConnection *connection) {
    ApiState *state = stateFrom(api);
    if (state == 0) {
        return;
    }
    try {
        closeConnection(state, connection);
    } catch (...) {
    }
}

extern "C" int apiOpen(ArpDbApi *api, const ArpDbOpenParams *params, ArpDbConnection **outConnection) {
    ApiState *state = stateFrom(api);
    if (state == 0) {
        return ARP_DB_ERR_ARGUMENT;
    }
    try {
        return openImpl(state, params, outConnection);
    } catch (const std::exception &ex) {
        QString password;
        if (params != 0 && params->password != 0) {
            password = QString::fromUtf8(params->password);
        }
        setError(state, QString::fromUtf8(ex.what()), password);
        return ARP_DB_ERR_OPEN;
    } catch (...) {
        setError(state, QString::fromUtf8("打开连接异常"), QString());
        return ARP_DB_ERR_OPEN;
    }
}

extern "C" int apiExec(ArpDbApi *api, ArpDbConnection *connection, const char *sql) {
    ApiState *state = stateFrom(api);
    if (state == 0) {
        return ARP_DB_ERR_ARGUMENT;
    }
    try {
        return execImpl(state, connection, sql);
    } catch (const std::exception &ex) {
        setError(state, QString::fromUtf8(ex.what()), QString());
        return ARP_DB_ERR_EXEC;
    } catch (...) {
        setError(state, QString::fromUtf8("执行异常"), QString());
        return ARP_DB_ERR_EXEC;
    }
}

extern "C" int apiQuery(ArpDbApi *api,
                        ArpDbConnection *connection,
                        const char *sql,
                        ArpDbRowCallback callback,
                        void *userData) {
    ApiState *state = stateFrom(api);
    if (state == 0) {
        return ARP_DB_ERR_ARGUMENT;
    }
    try {
        return queryImpl(state, connection, sql, callback, userData);
    } catch (const std::exception &ex) {
        setError(state, QString::fromUtf8(ex.what()), QString());
        return ARP_DB_ERR_QUERY;
    } catch (...) {
        setError(state, QString::fromUtf8("查询异常"), QString());
        return ARP_DB_ERR_QUERY;
    }
}

/* 校验参数缓冲区指针与长度边界，防止越界读或 size_t 转 int 截断变负。 */
bool validParams(const ArpDbParam *params, int count) {
    for (int i = 0; i < count; ++i) {
        const ArpDbParam &param = params[i];
        if (param.type == ARP_DB_PARAM_TEXT || param.type == ARP_DB_PARAM_BYTES) {
            if (param.length > static_cast<size_t>(INT_MAX)
                || (param.length > 0 && param.data == 0)) {
                return false;
            }
        }
    }
    return true;
}

/* 参数绑定：参数类型与 arp_db_api.h 中的常量一一对应。 */
QVariant variantOf(const ArpDbParam &param) {
    switch (param.type) {
    case ARP_DB_PARAM_TEXT:
        return QVariant(param.length == 0
                            ? QString::fromUtf8("", 0)
                            : QString::fromUtf8(static_cast<const char *>(param.data),
                                                static_cast<int>(param.length)));
    case ARP_DB_PARAM_BYTES:
        return QVariant(param.length == 0
                            ? QByteArray("", 0)
                            : QByteArray(static_cast<const char *>(param.data),
                                         static_cast<int>(param.length)));
    case ARP_DB_PARAM_INTEGER:
        return QVariant(static_cast<qlonglong>(param.integer));
    case ARP_DB_PARAM_REAL:
        return QVariant(param.real);
    default:
        return QVariant();
    }
}

/* 占位符 ? 按位置绑定。参数个数必须等于占位符个数，由 Qt 检查。 */
bool bindAll(QSqlQuery *query, const ArpDbParam *params, int count) {
    for (int i = 0; i < count; ++i) {
        query->bindValue(i, variantOf(params[i]));
    }
    return true;
}

/* out_affected 可为空。行数只对 INSERT、UPDATE、DELETE 有意义，给不出时是 -1。 */
int execParamsImpl(ApiState *state,
                   ArpDbConnection *connection,
                   const char *sql,
                   const ArpDbParam *params,
                   int count,
                   int64_t *outAffected) {
    if (outAffected != 0) {
        *outAffected = -1;
    }
    ConnectionState *conn = findConnection(state, connection, false);
    if (conn == 0) {
        setError(state, QString::fromUtf8("连接未打开"), QString());
        return ARP_DB_ERR_CLOSED;
    }
    if (sql == 0 || sql[0] == '\0' || count < 0 || (count > 0 && params == 0)
        || !validParams(params, count)) {
        setError(state, QString::fromUtf8("SQL 或参数无效"), conn->password);
        return ARP_DB_ERR_ARGUMENT;
    }
    if (!QSqlDatabase::contains(conn->name)) {
        setError(state, QString::fromUtf8("连接已关闭"), conn->password);
        return ARP_DB_ERR_CLOSED;
    }
    QSqlDatabase db = QSqlDatabase::database(conn->name, false);
    QSqlQuery query(db);
    if (!query.prepare(QString::fromUtf8(sql))) {
        const QString err = query.lastError().text();
        setError(state, err.isEmpty() ? QString::fromUtf8("准备语句失败") : err, conn->password);
        return ARP_DB_ERR_EXEC;
    }
    bindAll(&query, params, count);
    if (!query.exec()) {
        const QString err = query.lastError().text();
        setError(state, err.isEmpty() ? QString::fromUtf8("执行失败") : err, conn->password);
        return ARP_DB_ERR_EXEC;
    }
    if (outAffected != 0) {
        *outAffected = static_cast<int64_t>(query.numRowsAffected());
    }
    state->lastError.clear();
    return ARP_DB_OK;
}

/* 事务三个函数共用：找到连接并确认它还开着。 */
ConnectionState *openConnectionState(ApiState *state, ArpDbConnection *connection, int *rc) {
    ConnectionState *conn = findConnection(state, connection, false);
    if (conn == 0) {
        setError(state, QString::fromUtf8("连接未打开"), QString());
        *rc = ARP_DB_ERR_CLOSED;
        return 0;
    }
    if (!QSqlDatabase::contains(conn->name)) {
        setError(state, QString::fromUtf8("连接已关闭"), conn->password);
        *rc = ARP_DB_ERR_CLOSED;
        return 0;
    }
    *rc = ARP_DB_OK;
    return conn;
}

/*
 * 事务用 QSqlDatabase 的事务接口，由各 Qt 驱动按自己的方式实现：
 * QSQLITE 执行 BEGIN、COMMIT、ROLLBACK；QMYSQL 执行 BEGIN WORK、COMMIT、ROLLBACK；
 * QOCI 关掉每条语句后的自动提交，提交和回滚调 OCITransCommit、OCITransRollback；
 * QODBC（达梦）关掉 SQL_ATTR_AUTOCOMMIT，提交和回滚调 SQLEndTran，结束后恢复自动提交。
 * 不用 exec("BEGIN")：QOCI 不认这条语句，QODBC 下它也不会关掉自动提交。
 */
int beginImpl(ApiState *state, ArpDbConnection *connection) {
    int rc = ARP_DB_OK;
    ConnectionState *conn = openConnectionState(state, connection, &rc);
    if (conn == 0) {
        return rc;
    }
    if (conn->inTransaction) {
        setError(state, QString::fromUtf8("事务已经开始，不支持嵌套"), conn->password);
        return ARP_DB_ERR_TRANSACTION;
    }
    QSqlDatabase db = QSqlDatabase::database(conn->name, false);
    if (db.driver() == 0 || !db.driver()->hasFeature(QSqlDriver::Transactions)) {
        setError(state, QString::fromUtf8("数据库不支持事务"), conn->password);
        return ARP_DB_ERR_UNSUPPORTED;
    }
    if (!db.transaction()) {
        const QString err = db.lastError().text();
        setError(state, err.isEmpty() ? QString::fromUtf8("开始事务失败") : err, conn->password);
        return ARP_DB_ERR_TRANSACTION;
    }
    conn->inTransaction = true;
    state->lastError.clear();
    return ARP_DB_OK;
}

/* 提交失败时回滚这次事务，返回后连接不在事务里，调用方不用再判断要不要回滚。 */
int commitImpl(ApiState *state, ArpDbConnection *connection) {
    int rc = ARP_DB_OK;
    ConnectionState *conn = openConnectionState(state, connection, &rc);
    if (conn == 0) {
        return rc;
    }
    if (!conn->inTransaction) {
        setError(state, QString::fromUtf8("没有进行中的事务"), conn->password);
        return ARP_DB_ERR_TRANSACTION;
    }
    conn->inTransaction = false;
    QSqlDatabase db = QSqlDatabase::database(conn->name, false);
    if (!db.commit()) {
        const QString err = db.lastError().text();
        db.rollback();
        setError(state,
                 QString::fromUtf8("提交失败，已回滚: %1")
                     .arg(err.isEmpty() ? QString::fromUtf8("原因未知") : err),
                 conn->password);
        return ARP_DB_ERR_TRANSACTION;
    }
    state->lastError.clear();
    return ARP_DB_OK;
}

int rollbackImpl(ApiState *state, ArpDbConnection *connection) {
    int rc = ARP_DB_OK;
    ConnectionState *conn = openConnectionState(state, connection, &rc);
    if (conn == 0) {
        return rc;
    }
    if (!conn->inTransaction) {
        setError(state, QString::fromUtf8("没有进行中的事务"), conn->password);
        return ARP_DB_ERR_TRANSACTION;
    }
    conn->inTransaction = false;
    QSqlDatabase db = QSqlDatabase::database(conn->name, false);
    if (!db.rollback()) {
        const QString err = db.lastError().text();
        setError(state, err.isEmpty() ? QString::fromUtf8("回滚失败") : err, conn->password);
        return ARP_DB_ERR_TRANSACTION;
    }
    state->lastError.clear();
    return ARP_DB_OK;
}

int queryParamsImpl(ApiState *state,
                    ArpDbConnection *connection,
                    const char *sql,
                    const ArpDbParam *params,
                    int count,
                    ArpDbTypedRowCallback callback,
                    void *userData) {
    ConnectionState *conn = findConnection(state, connection, false);
    if (conn == 0) {
        setError(state, QString::fromUtf8("连接未打开"), QString());
        return ARP_DB_ERR_CLOSED;
    }
    if (callback == 0 || sql == 0 || sql[0] == '\0' || count < 0 || (count > 0 && params == 0)
        || !validParams(params, count)) {
        setError(state, QString::fromUtf8("SQL、参数或回调无效"), conn->password);
        return ARP_DB_ERR_ARGUMENT;
    }
    if (!QSqlDatabase::contains(conn->name)) {
        setError(state, QString::fromUtf8("连接已关闭"), conn->password);
        return ARP_DB_ERR_CLOSED;
    }
    QSqlDatabase db = QSqlDatabase::database(conn->name, false);
    QSqlQuery query(db);
    query.setForwardOnly(true);
    if (!query.prepare(QString::fromUtf8(sql))) {
        const QString err = query.lastError().text();
        setError(state, err.isEmpty() ? QString::fromUtf8("准备语句失败") : err, conn->password);
        return ARP_DB_ERR_QUERY;
    }
    bindAll(&query, params, count);
    if (!query.exec()) {
        const QString err = query.lastError().text();
        setError(state, err.isEmpty() ? QString::fromUtf8("查询失败") : err, conn->password);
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

    /* 行级缓冲提到循环外复用，整数与浮点列直接按原生值传出，不经字符串格式化。 */
    QVector<QByteArray> cells(columnCount);
    QVector<ArpDbValue> values(columnCount);
    const bool isSqlite = (state->driverTag == QLatin1String("sqlite"));
    const char *const *nameData = columnCount > 0 ? namePtrs.constData() : 0;
    const ArpDbValue *valueData = columnCount > 0 ? values.constData() : 0;

    while (query.next()) {
        for (int column = 0; column < columnCount; ++column) {
            ArpDbValue &value = values[column];
            value.type = ARP_DB_VALUE_NULL;
            value.reserved = 0;
            value.length = 0;
            value.data = 0;
            value.integer = 0;
            value.real = 0.0;

            const QVariant variant = query.value(column);
            const int metaType = variant.userType();
            const bool binary = (metaType == QMetaType::QByteArray);
            /*
             * SQLite 上 SQL NULL 的 userType 是 QString，空二进制的 userType 是 QByteArray，
             * 两者的 isNull() 都为真；但 MySQL/Oracle/达梦上 NULL BLOB 的 userType 也是 QByteArray，
             * 因此空二进制特判只用于 sqlite，其余驱动一律以 query.isNull 判定 SQL NULL。
             */
            if (query.isNull(column) && !(isSqlite && binary)) {
                continue;
            }
            switch (metaType) {
            case QMetaType::Int:
            case QMetaType::LongLong:
            case QMetaType::Long:
            case QMetaType::Short:
            case QMetaType::SChar:
            case QMetaType::Bool:
            case QMetaType::UInt:
            case QMetaType::UShort:
            case QMetaType::UChar:
                value.type = ARP_DB_VALUE_INTEGER;
                value.integer = static_cast<int64_t>(variant.toLongLong());
                break;
            case QMetaType::ULongLong: {
                const qulonglong raw = variant.toULongLong();
                if (raw <= static_cast<qulonglong>(LLONG_MAX)) {
                    value.type = ARP_DB_VALUE_INTEGER;
                    value.integer = static_cast<int64_t>(raw);
                } else {
                    cells[column] = variant.toString().toUtf8();
                    value.type = ARP_DB_VALUE_TEXT;
                    value.length = static_cast<size_t>(cells[column].size());
                    value.data = cells[column].constData();
                }
                break;
            }
            case QMetaType::Double:
            case QMetaType::Float:
                value.type = ARP_DB_VALUE_REAL;
                value.real = variant.toDouble();
                break;
            case QMetaType::QByteArray:
                cells[column] = variant.toByteArray();
                value.type = ARP_DB_VALUE_BYTES;
                value.length = static_cast<size_t>(cells[column].size());
                value.data = cells[column].constData();
                break;
            default:
                cells[column] = variant.toString().toUtf8();
                value.type = ARP_DB_VALUE_TEXT;
                value.length = static_cast<size_t>(cells[column].size());
                value.data = cells[column].constData();
                break;
            }
        }
        const int stop = callback(userData, columnCount, nameData, valueData);
        if (stop != 0) {
            break;
        }
    }
    state->lastError.clear();
    return ARP_DB_OK;
}

extern "C" int apiExecParams(ArpDbApi *api,
                             ArpDbConnection *connection,
                             const char *sql,
                             const ArpDbParam *params,
                             int32_t paramCount) {
    ApiState *state = stateFrom(api);
    if (state == 0) {
        return ARP_DB_ERR_ARGUMENT;
    }
    try {
        return execParamsImpl(state, connection, sql, params, paramCount, 0);
    } catch (const std::exception &ex) {
        setError(state, QString::fromUtf8(ex.what()), QString());
        return ARP_DB_ERR_EXEC;
    } catch (...) {
        setError(state, QString::fromUtf8("执行异常"), QString());
        return ARP_DB_ERR_EXEC;
    }
}

extern "C" int apiQueryParams(ArpDbApi *api,
                              ArpDbConnection *connection,
                              const char *sql,
                              const ArpDbParam *params,
                              int32_t paramCount,
                              ArpDbTypedRowCallback callback,
                              void *userData) {
    ApiState *state = stateFrom(api);
    if (state == 0) {
        return ARP_DB_ERR_ARGUMENT;
    }
    try {
        return queryParamsImpl(state, connection, sql, params, paramCount, callback, userData);
    } catch (const std::exception &ex) {
        setError(state, QString::fromUtf8(ex.what()), QString());
        return ARP_DB_ERR_QUERY;
    } catch (...) {
        setError(state, QString::fromUtf8("查询异常"), QString());
        return ARP_DB_ERR_QUERY;
    }
}

extern "C" int apiExecParamsAffected(ArpDbApi *api,
                                     ArpDbConnection *connection,
                                     const char *sql,
                                     const ArpDbParam *params,
                                     int32_t paramCount,
                                     int64_t *outAffected) {
    ApiState *state = stateFrom(api);
    if (state == 0) {
        return ARP_DB_ERR_ARGUMENT;
    }
    try {
        return execParamsImpl(state, connection, sql, params, paramCount, outAffected);
    } catch (const std::exception &ex) {
        setError(state, QString::fromUtf8(ex.what()), QString());
        return ARP_DB_ERR_EXEC;
    } catch (...) {
        setError(state, QString::fromUtf8("执行异常"), QString());
        return ARP_DB_ERR_EXEC;
    }
}

typedef int (*TransactionStep)(ApiState *state, ArpDbConnection *connection);

int runTransactionStep(ArpDbApi *api, ArpDbConnection *connection, TransactionStep step) {
    ApiState *state = stateFrom(api);
    if (state == 0) {
        return ARP_DB_ERR_ARGUMENT;
    }
    try {
        return step(state, connection);
    } catch (const std::exception &ex) {
        setError(state, QString::fromUtf8(ex.what()), QString());
        return ARP_DB_ERR_TRANSACTION;
    } catch (...) {
        setError(state, QString::fromUtf8("事务异常"), QString());
        return ARP_DB_ERR_TRANSACTION;
    }
}

extern "C" int apiBegin(ArpDbApi *api, ArpDbConnection *connection) {
    return runTransactionStep(api, connection, beginImpl);
}

extern "C" int apiCommit(ArpDbApi *api, ArpDbConnection *connection) {
    return runTransactionStep(api, connection, commitImpl);
}

extern "C" int apiRollback(ArpDbApi *api, ArpDbConnection *connection) {
    return runTransactionStep(api, connection, rollbackImpl);
}

} // namespace

ArpDbApi *arp_sql_driver_create(int requestedVersion,
                                const char *driverTag,
                                const char *qtDriver,
                                const char *odbcDriver,
                                const char *connectOptions) {
    if (requestedVersion != ARP_DB_API_VERSION || driverTag == 0 || qtDriver == 0) {
        return 0;
    }
    if (driverTag[0] == '\0' || qtDriver[0] == '\0') {
        return 0;
    }
    try {
        ApiState *state = new ApiState();
        state->driverTag = QString::fromLatin1(driverTag);
        state->qtDriver = QString::fromLatin1(qtDriver);
        if (odbcDriver != 0) {
            state->odbcDriver = QString::fromLatin1(odbcDriver);
        }
        if (connectOptions != 0) {
            state->connectOptions = QString::fromLatin1(connectOptions);
        }
        ArpDbApi &api = state->api;
        api.destroy = apiDestroy;
        api.open = apiOpen;
        api.close = apiClose;
        api.exec = apiExec;
        api.query = apiQuery;
        api.exec_params = apiExecParams;
        api.query_params = apiQueryParams;
        api.begin = apiBegin;
        api.commit = apiCommit;
        api.rollback = apiRollback;
        api.exec_params_affected = apiExecParamsAffected;
        api.last_error = apiLastError;
        api.impl = state;
        return &api;
    } catch (...) {
        return 0;
    }
}
