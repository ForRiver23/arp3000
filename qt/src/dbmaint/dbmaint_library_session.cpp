#include "dbmaint_session.h"

#include "dbmaint_text.h"

#include <QFile>
#include <QHash>
#include <QLibrary>
#include <QTextStream>

#include <cstdlib>
#include <exception>

namespace arp {
namespace dbmaint {

namespace {

/* 与 operate/db 的 arp_db_api.h 版本 1 对齐。不包含那个目录，也不链接驱动。 */

#define ARP_DB_API_VERSION 1
#define ARP_DB_CREATE_SYMBOL "arp_db_create"
#define ARP_DB_OK 0

typedef struct ArpDbConnection ArpDbConnection;

typedef struct ArpDbOpenParams {
    const char *host;
    int port;
    const char *database;
    const char *user;
    const char *password;
} ArpDbOpenParams;

typedef int (*ArpDbRowCallback)(
    void *user_data,
    int column_count,
    const char *const *column_names,
    const char *const *values);

typedef struct ArpDbApi {
    void (*destroy)(struct ArpDbApi *api);
    int (*open)(struct ArpDbApi *api,
                const ArpDbOpenParams *params,
                ArpDbConnection **out_connection);
    void (*close)(struct ArpDbApi *api, ArpDbConnection *connection);
    int (*exec)(struct ArpDbApi *api, ArpDbConnection *connection, const char *sql);
    int (*query)(struct ArpDbApi *api,
                 ArpDbConnection *connection,
                 const char *sql,
                 ArpDbRowCallback callback,
                 void *user_data);
    const char *(*last_error)(struct ArpDbApi *api);
    void *impl;
} ArpDbApi;

typedef ArpDbApi *(*ArpDbCreateFn)(int api_version);

const char *const kPasswordEnv = "ARP_DB_PASSWORD";

const char *const kIniKeys[] = {
    "driver",
    "library",
    "host",
    "port",
    "database",
    "user",
    "password_env"
};

const int kIniKeyCount = 7;

bool setError(QString *errorMessage, const QString &text)
{
    if (errorMessage != 0) {
        *errorMessage = text;
    }
    return false;
}

QString scrub(const QString &text, const QString &password)
{
    if (password.isEmpty()) {
        return text;
    }
    QString copy = text;
    copy.replace(password, QString::fromLatin1("***"));
    return copy;
}

bool knownKey(const QString &key)
{
    for (int i = 0; i < kIniKeyCount; ++i) {
        if (key == QLatin1String(kIniKeys[i])) {
            return true;
        }
    }
    return false;
}

bool apiComplete(const ArpDbApi *api)
{
    return api != 0 && api->destroy != 0 && api->open != 0 && api->close != 0 && api->exec != 0
        && api->query != 0 && api->last_error != 0;
}

} // namespace

struct LibrarySession::Data {
    QLibrary *library;
    ArpDbApi *api;
    ArpDbConnection *connection;
    QString driver;
    QString libraryPath;
    QString host;
    QString databaseName;
    QString userName;
    int port;
    bool configured;

    Data()
        : library(0)
        , api(0)
        , connection(0)
        , port(0)
        , configured(false) {
    }
};

LibrarySession::LibrarySession()
    : d(new Data) {
}

LibrarySession::~LibrarySession()
{
    close();
    if (d->api != 0 && d->api->destroy != 0) {
        ArpDbApi *api = d->api;
        d->api = 0;
        api->destroy(api);
    }
    delete d->library;
    d->library = 0;
    delete d;
    d = 0;
}

bool LibrarySession::loadIni(const QString &iniPath, QString *errorMessage)
{
    if (iniPath.trimmed().isEmpty()) {
        return setError(errorMessage, trLine("配置文件路径为空"));
    }
    QFile file(iniPath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return setError(errorMessage, trLine("无法读取配置文件"));
    }
    if (file.size() > 64 * 1024) {
        return setError(errorMessage, trLine("配置文件过大"));
    }
    QHash<QString, QString> values;
    QTextStream in(&file);
    in.setCodec("UTF-8");
    int lineNo = 0;
    while (!in.atEnd()) {
        QString line = in.readLine();
        ++lineNo;
        if (lineNo == 1 && !line.isEmpty() && line.at(0).unicode() == 0xFEFF) {
            line = line.mid(1);
        }
        const QString trimmed = line.trimmed();
        if (trimmed.isEmpty() || trimmed.startsWith(QLatin1Char('#')) || trimmed.startsWith(QLatin1Char(';'))) {
            continue;
        }
        if (trimmed.startsWith(QLatin1Char('['))) {
            return setError(errorMessage, trLine("配置文件不支持分段"));
        }
        const int eq = trimmed.indexOf(QLatin1Char('='));
        if (eq <= 0) {
            return setError(errorMessage, trLine("配置行无效"));
        }
        const QString key = trimmed.left(eq).trimmed();
        const QString value = trimmed.mid(eq + 1).trimmed();
        if (key.compare(QLatin1String("password"), Qt::CaseInsensitive) == 0) {
            return setError(errorMessage, trLine("配置里不能写口令，只认环境变量 ARP_DB_PASSWORD"));
        }
        if (!knownKey(key)) {
            return setError(errorMessage, trLine("无法识别的配置项"));
        }
        if (values.contains(key)) {
            return setError(errorMessage, trLine("配置项重复"));
        }
        values.insert(key, value);
    }
    for (int i = 0; i < kIniKeyCount; ++i) {
        if (!values.contains(QLatin1String(kIniKeys[i]))) {
            return setError(errorMessage, trLine("配置文件缺少连接项"));
        }
    }
    if (values.value(QLatin1String("password_env")) != QLatin1String(kPasswordEnv)) {
        return setError(errorMessage, trLine("口令只认环境变量 ARP_DB_PASSWORD"));
    }
    if (values.value(QLatin1String("driver")).isEmpty() || values.value(QLatin1String("library")).isEmpty()) {
        return setError(errorMessage, trLine("驱动名或库名为空"));
    }
    bool portOk = false;
    const int port = values.value(QLatin1String("port")).toInt(&portOk, 10);
    if (!portOk || port < 0 || port > 65535) {
        return setError(errorMessage, trLine("端口无效"));
    }
    d->driver = values.value(QLatin1String("driver"));
    d->libraryPath = values.value(QLatin1String("library"));
    d->host = values.value(QLatin1String("host"));
    d->databaseName = values.value(QLatin1String("database"));
    d->userName = values.value(QLatin1String("user"));
    d->port = port;
    d->configured = true;
    return true;
}

void LibrarySession::close()
{
    if (d != 0 && d->api != 0 && d->connection != 0 && d->api->close != 0) {
        d->api->close(d->api, d->connection);
    }
    if (d != 0) {
        d->connection = 0;
    }
}

bool LibrarySession::open(QString *errorMessage)
{
    if (!d->configured) {
        return setError(errorMessage, trLine("尚未读取连接配置"));
    }
    const char *password = std::getenv(kPasswordEnv);
    if (password == 0) {
        return setError(errorMessage, trLine("未设置环境变量 ARP_DB_PASSWORD"));
    }
    close();
    if (d->library == 0) {
        QLibrary *library = new QLibrary(d->libraryPath);
        library->setLoadHints(QLibrary::PreventUnloadHint);
        if (!library->load()) {
            delete library;
            return setError(errorMessage, trLine("无法加载驱动库"));
        }
        ArpDbCreateFn createFn = reinterpret_cast<ArpDbCreateFn>(library->resolve(ARP_DB_CREATE_SYMBOL));
        if (createFn == 0) {
            delete library;
            return setError(errorMessage, trLine("驱动库没有 arp_db_create"));
        }
        ArpDbApi *api = 0;
        try {
            api = createFn(ARP_DB_API_VERSION);
        } catch (const std::exception &) {
            delete library;
            return setError(errorMessage, trLine("创建驱动接口失败"));
        } catch (...) {
            delete library;
            return setError(errorMessage, trLine("创建驱动接口失败"));
        }
        if (!apiComplete(api)) {
            if (api != 0 && api->destroy != 0) {
                api->destroy(api);
            }
            delete library;
            return setError(errorMessage, trLine("驱动接口版本不符"));
        }
        d->library = library;
        d->api = api;
    }

    const QString passwordText = QString::fromUtf8(password);
    const QByteArray host = d->host.toUtf8();
    const QByteArray database = d->databaseName.toUtf8();
    const QByteArray user = d->userName.toUtf8();
    const QByteArray passwordBytes = passwordText.toUtf8();
    ArpDbOpenParams params;
    params.host = host.constData();
    params.port = d->port;
    params.database = database.constData();
    params.user = user.constData();
    params.password = passwordBytes.constData();
    ArpDbConnection *connection = 0;
    int rc = ARP_DB_OK;
    try {
        rc = d->api->open(d->api, &params, &connection);
    } catch (const std::exception &ex) {
        return setError(errorMessage, scrub(QString::fromUtf8(ex.what()), passwordText));
    } catch (...) {
        return setError(errorMessage, trLine("打开数据库失败"));
    }
    if (rc != ARP_DB_OK || connection == 0) {
        const char *detail = d->api->last_error(d->api);
        QString message = trLine("打开数据库失败");
        if (detail != 0 && detail[0] != '\0') {
            message = scrub(QString::fromUtf8(detail), passwordText);
        }
        return setError(errorMessage, message);
    }
    d->connection = connection;
    return true;
}

bool LibrarySession::isOpen() const
{
    return d != 0 && d->connection != 0;
}

bool LibrarySession::exec(const QString &sql, QString *errorMessage)
{
    if (!isOpen()) {
        return setError(errorMessage, trLine("会话未打开"));
    }
    const QByteArray bytes = sql.toUtf8();
    int rc = ARP_DB_OK;
    try {
        rc = d->api->exec(d->api, d->connection, bytes.constData());
    } catch (const std::exception &) {
        return setError(errorMessage, trLine("执行语句失败"));
    } catch (...) {
        return setError(errorMessage, trLine("执行语句失败"));
    }
    if (rc != ARP_DB_OK) {
        const char *detail = d->api->last_error(d->api);
        if (detail != 0 && detail[0] != '\0') {
            return setError(errorMessage, QString::fromUtf8(detail));
        }
        return setError(errorMessage, trLine("执行语句失败"));
    }
    return true;
}

bool LibrarySession::query(const QString &sql,
                           RowCallback callback,
                           void *userData,
                           QString *errorMessage)
{
    if (!isOpen()) {
        return setError(errorMessage, trLine("会话未打开"));
    }
    if (callback == 0) {
        return setError(errorMessage, trLine("查询回调为空"));
    }
    const QByteArray bytes = sql.toUtf8();
    int rc = ARP_DB_OK;
    try {
        rc = d->api->query(d->api,
                           d->connection,
                           bytes.constData(),
                           reinterpret_cast<ArpDbRowCallback>(callback),
                           userData);
    } catch (const std::exception &) {
        return setError(errorMessage, trLine("查询失败"));
    } catch (...) {
        return setError(errorMessage, trLine("查询失败"));
    }
    if (rc != ARP_DB_OK) {
        const char *detail = d->api->last_error(d->api);
        if (detail != 0 && detail[0] != '\0') {
            return setError(errorMessage, QString::fromUtf8(detail));
        }
        return setError(errorMessage, trLine("查询失败"));
    }
    return true;
}

QString LibrarySession::driverName() const
{
    return d == 0 ? QString() : d->driver;
}

QString LibrarySession::host() const
{
    return d == 0 ? QString() : d->host;
}

QString LibrarySession::databaseName() const
{
    return d == 0 ? QString() : d->databaseName;
}

QString LibrarySession::userName() const
{
    return d == 0 ? QString() : d->userName;
}

QString LibrarySession::libraryPath() const
{
    return d == 0 ? QString() : d->libraryPath;
}

} // namespace dbmaint
} // namespace arp
