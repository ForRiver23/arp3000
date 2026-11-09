#include "sql_driver_impl.h"

#include <QAtomicInt>
#include <QByteArray>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QString>
#include <QVariant>
#include <QVector>

#include <cstring>

namespace {

/* api 必须是第一个成员，才能从 C 接口指针回到这块状态。状态不出本动态库。 */
struct SqlDriverState {
    ArpDbApi api;
    QSqlDatabase database;
    QString connectionName;
    QString logicalDriver;
    QString qtDriver;
    bool opened;
};

SqlDriverState *stateOf(ArpDbApi *api) {
    return reinterpret_cast<SqlDriverState *>(api);
}

void writeError(char *error, int errorSize, const QString &message) {
    if (error == 0 || errorSize <= 0) {
        return;
    }
    QString text = message;
    if (text.isEmpty()) {
        text = QString("未知错误");
    }
    QByteArray bytes = text.toUtf8();
    int count = bytes.size();
    if (count >= errorSize) {
        count = errorSize - 1;
    }
    if (count > 0) {
        std::memcpy(error, bytes.constData(), static_cast<size_t>(count));
    }
    error[count] = '\0';
}

QString scrubSecret(const QString &text, const char *secret) {
    if (secret == 0 || secret[0] == '\0') {
        return text;
    }
    QString hidden = text;
    hidden.replace(QString::fromUtf8(secret), QString("***"));
    return hidden;
}

void removeConnection(SqlDriverState *state) {
    if (!state->opened && state->connectionName.isEmpty()) {
        return;
    }
    QString name = state->connectionName;
    state->database.close();
    state->database = QSqlDatabase();
    state->connectionName.clear();
    state->opened = false;
    if (!name.isEmpty()) {
        QSqlDatabase::removeDatabase(name);
    }
}

extern "C" void arp_sql_destroy(ArpDbApi *api) {
    if (api == 0) {
        return;
    }
    SqlDriverState *state = stateOf(api);
    removeConnection(state);
    delete state;
}

extern "C" void arp_sql_close(ArpDbApi *api) {
    if (api == 0) {
        return;
    }
    removeConnection(stateOf(api));
}

extern "C" int arp_sql_open(ArpDbApi *api, const ArpDbConnParams *params, char *error, int errorSize) {
    if (api == 0) {
        writeError(error, errorSize, "接口指针为空");
        return ARP_DB_ERR;
    }
    SqlDriverState *state = stateOf(api);
    if (params == 0 || params->driver == 0) {
        writeError(error, errorSize, "连接参数不完整");
        return ARP_DB_ERR;
    }
    if (QString::fromUtf8(params->driver) != state->logicalDriver) {
        writeError(error, errorSize, QString("本驱动只接受 driver=%1").arg(state->logicalDriver));
        return ARP_DB_ERR;
    }
    if (state->opened) {
        writeError(error, errorSize, "连接已经打开");
        return ARP_DB_ERR;
    }
    if (params->host == 0 || params->database == 0 || params->user == 0 || params->password == 0) {
        writeError(error, errorSize, "连接参数不完整");
        return ARP_DB_ERR;
    }
    if (params->host[0] == '\0' || params->database[0] == '\0' || params->user[0] == '\0') {
        writeError(error, errorSize, "主机、库名和用户不能为空");
        return ARP_DB_ERR;
    }
    if (!QSqlDatabase::isDriverAvailable(state->qtDriver)) {
        writeError(error, errorSize, QString("Qt SQL 插件 %1 不可用").arg(state->qtDriver));
        return ARP_DB_ERR;
    }

    static QAtomicInt serial;
    int id = serial.fetchAndAddRelaxed(1);
    QString connectionName = QString("arp_db_%1_%2").arg(state->logicalDriver).arg(id);
    QSqlDatabase database = QSqlDatabase::addDatabase(state->qtDriver, connectionName);
    if (!database.isValid()) {
        QString detail = scrubSecret(database.lastError().text(), params->password);
        database = QSqlDatabase();
        QSqlDatabase::removeDatabase(connectionName);
        writeError(error, errorSize, detail.isEmpty() ? QString("创建连接失败") : detail);
        return ARP_DB_ERR;
    }
    database.setHostName(QString::fromUtf8(params->host));
    if (params->port > 0) {
        database.setPort(params->port);
    }
    database.setDatabaseName(QString::fromUtf8(params->database));
    database.setUserName(QString::fromUtf8(params->user));
    database.setPassword(QString::fromUtf8(params->password));
    if (!database.open()) {
        QString detail = scrubSecret(database.lastError().text(), params->password);
        database = QSqlDatabase();
        QSqlDatabase::removeDatabase(connectionName);
        writeError(error, errorSize, detail.isEmpty() ? QString("打开连接失败") : detail);
        return ARP_DB_ERR;
    }

    state->database = database;
    state->connectionName = connectionName;
    state->opened = true;
    return ARP_DB_OK;
}

extern "C" int arp_sql_exec(ArpDbApi *api, const char *sql, char *error, int errorSize) {
    if (api == 0) {
        writeError(error, errorSize, "接口指针为空");
        return ARP_DB_ERR;
    }
    SqlDriverState *state = stateOf(api);
    if (!state->opened) {
        writeError(error, errorSize, "连接未打开");
        return ARP_DB_ERR;
    }
    if (sql == 0 || sql[0] == '\0') {
        writeError(error, errorSize, "SQL 为空");
        return ARP_DB_ERR;
    }
    QSqlQuery query(state->database);
    if (!query.exec(QString::fromUtf8(sql))) {
        QString detail = query.lastError().text();
        writeError(error, errorSize, detail.isEmpty() ? QString("执行失败") : detail);
        return ARP_DB_ERR;
    }
    return ARP_DB_OK;
}

extern "C" int arp_sql_query(ArpDbApi *api,
                             const char *sql,
                             ArpDbRowCallback callback,
                             void *userData,
                             char *error,
                             int errorSize) {
    if (api == 0) {
        writeError(error, errorSize, "接口指针为空");
        return ARP_DB_ERR;
    }
    SqlDriverState *state = stateOf(api);
    if (!state->opened) {
        writeError(error, errorSize, "连接未打开");
        return ARP_DB_ERR;
    }
    if (sql == 0 || sql[0] == '\0') {
        writeError(error, errorSize, "SQL 为空");
        return ARP_DB_ERR;
    }
    if (callback == 0) {
        writeError(error, errorSize, "查询回调为空");
        return ARP_DB_ERR;
    }

    QSqlQuery query(state->database);
    if (!query.exec(QString::fromUtf8(sql))) {
        QString detail = query.lastError().text();
        writeError(error, errorSize, detail.isEmpty() ? QString("查询失败") : detail);
        return ARP_DB_ERR;
    }

    QSqlRecord record = query.record();
    int columnCount = record.count();
    QVector<QByteArray> nameBytes;
    QVector<const char *> namePtrs;
    nameBytes.resize(columnCount);
    namePtrs.resize(columnCount);
    for (int i = 0; i < columnCount; ++i) {
        nameBytes[i] = record.fieldName(i).toUtf8();
        namePtrs[i] = nameBytes[i].constData();
    }

    while (query.next()) {
        QVector<QByteArray> valueBytes;
        QVector<const char *> valuePtrs;
        valueBytes.resize(columnCount);
        valuePtrs.resize(columnCount);
        for (int i = 0; i < columnCount; ++i) {
            QVariant cell = query.value(i);
            if (cell.isNull()) {
                valuePtrs[i] = 0;
                continue;
            }
            if (cell.type() == QVariant::ByteArray) {
                valueBytes[i] = cell.toByteArray();
            } else if (cell.type() == QVariant::Double) {
                valueBytes[i] = QByteArray::number(cell.toDouble(), 'g', 15);
            } else {
                valueBytes[i] = cell.toString().toUtf8();
            }
            valuePtrs[i] = valueBytes[i].constData();
        }
        const char *const *names = columnCount > 0 ? namePtrs.constData() : 0;
        const char *const *values = columnCount > 0 ? valuePtrs.constData() : 0;
        callback(userData, columnCount, names, values);
    }
    return ARP_DB_OK;
}

} // namespace

ArpDbApi *arp_sql_driver_create(int requestedVersion, const char *logicalDriver, const char *qtDriver) {
    if (requestedVersion != ARP_DB_API_VERSION || logicalDriver == 0 || qtDriver == 0) {
        return 0;
    }
    if (logicalDriver[0] == '\0' || qtDriver[0] == '\0') {
        return 0;
    }

    SqlDriverState *state = new SqlDriverState();
    state->api.version = ARP_DB_API_VERSION;
    state->api.destroy = arp_sql_destroy;
    state->api.open = arp_sql_open;
    state->api.close = arp_sql_close;
    state->api.exec = arp_sql_exec;
    state->api.query = arp_sql_query;
    state->opened = false;
    state->logicalDriver = QString::fromLatin1(logicalDriver);
    state->qtDriver = QString::fromLatin1(qtDriver);
    return &state->api;
}
