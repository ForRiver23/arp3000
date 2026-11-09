#include "arp_db.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QLibrary>
#include <QMap>
#include <QTextStream>

#include <cstdlib>
#include <exception>

namespace {

static const qint64 kMaxIniBytes = 64 * 1024;

static const char *const kIniKeys[] = {
    "driver",
    "library",
    "host",
    "port",
    "database",
    "user",
    "password_env"
};

static const int kIniKeyCount = 7;

struct IniConfig {
    QString driver;
    QString library;
    QString host;
    int port;
    QString database;
    QString user;
    QString passwordEnv;

    IniConfig()
        : port(0)
    {
    }
};

static bool fail(QString *errorMessage, const QString &text)
{
    if (errorMessage)
        *errorMessage = text;
    return false;
}

static QString scrubPassword(QString text, const QString &password)
{
    if (!password.isEmpty())
        text.replace(password, QLatin1String("***"));
    return text;
}

static bool isKnownKey(const QString &key)
{
    for (int i = 0; i < kIniKeyCount; ++i) {
        if (key == QLatin1String(kIniKeys[i]))
            return true;
    }
    return false;
}

static bool isEnvName(const QString &name)
{
    if (name.isEmpty())
        return false;
    const ushort first = name.at(0).unicode();
    if (!((first >= 'A' && first <= 'Z') || (first >= 'a' && first <= 'z') || first == '_'))
        return false;
    for (int i = 1; i < name.size(); ++i) {
        const ushort c = name.at(i).unicode();
        const bool ok = (c >= 'A' && c <= 'Z')
            || (c >= 'a' && c <= 'z')
            || (c >= '0' && c <= '9')
            || c == '_';
        if (!ok)
            return false;
    }
    return true;
}

static bool parseIniFile(const QString &path, IniConfig *config, QString *errorMessage)
{
    if (path.isEmpty())
        return fail(errorMessage, QString::fromUtf8(u8"配置文件路径为空"));

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return fail(errorMessage,
                    QString::fromUtf8(u8"无法读取配置文件: %1 (%2)")
                        .arg(path, file.errorString()));
    }
    if (file.size() > kMaxIniBytes)
        return fail(errorMessage, QString::fromUtf8(u8"配置文件过大"));

    QMap<QString, QString> values;
    QTextStream in(&file);
    in.setCodec("UTF-8");
    int lineNo = 0;
    while (!in.atEnd()) {
        QString line = in.readLine();
        ++lineNo;
        if (lineNo == 1 && !line.isEmpty() && line.at(0).unicode() == 0xFEFF)
            line = line.mid(1);
        const QString trimmed = line.trimmed();
        if (trimmed.isEmpty()
            || trimmed.startsWith(QLatin1Char('#'))
            || trimmed.startsWith(QLatin1Char(';'))) {
            continue;
        }
        if (trimmed.startsWith(QLatin1Char('['))) {
            return fail(errorMessage,
                        QString::fromUtf8(u8"配置文件不支持分段: 第 %1 行").arg(lineNo));
        }
        const int eq = trimmed.indexOf(QLatin1Char('='));
        if (eq <= 0) {
            return fail(errorMessage,
                        QString::fromUtf8(u8"配置行无效: 第 %1 行").arg(lineNo));
        }
        const QString key = trimmed.left(eq).trimmed();
        const QString value = trimmed.mid(eq + 1).trimmed();
        if (!isKnownKey(key)) {
            return fail(errorMessage,
                        QString::fromUtf8(u8"无法识别的配置项: %1").arg(key));
        }
        if (values.contains(key)) {
            return fail(errorMessage,
                        QString::fromUtf8(u8"配置项重复: %1").arg(key));
        }
        values.insert(key, value);
    }

    for (int i = 0; i < kIniKeyCount; ++i) {
        const QString key = QLatin1String(kIniKeys[i]);
        if (!values.contains(key)) {
            return fail(errorMessage,
                        QString::fromUtf8(u8"缺少配置项: %1").arg(key));
        }
    }

    const QString driver = values.value(QLatin1String("driver"));
    const QString library = values.value(QLatin1String("library"));
    const QString passwordEnv = values.value(QLatin1String("password_env"));
    if (driver.isEmpty())
        return fail(errorMessage, QString::fromUtf8(u8"配置项 driver 为空"));
    if (library.isEmpty())
        return fail(errorMessage, QString::fromUtf8(u8"配置项 library 为空"));
    if (!isEnvName(passwordEnv)) {
        return fail(errorMessage,
                    QString::fromUtf8(u8"password_env 不是合法的环境变量名"));
    }

    bool portOk = false;
    const int port = values.value(QLatin1String("port")).toInt(&portOk, 10);
    if (!portOk || port < 0 || port > 65535)
        return fail(errorMessage, QString::fromUtf8(u8"端口无效"));

    config->driver = driver;
    config->library = library;
    config->host = values.value(QLatin1String("host"));
    config->port = port;
    config->database = values.value(QLatin1String("database"));
    config->user = values.value(QLatin1String("user"));
    config->passwordEnv = passwordEnv;
    return true;
}

static QString resolvedLibrary(const QString &libraryDir, const QString &library)
{
    if (libraryDir.isEmpty() || QDir::isAbsolutePath(library))
        return library;
    return QDir(libraryDir).filePath(library);
}

static QString driverDetail(ArpDbApi *api, const QString &password)
{
    if (!api || !api->last_error)
        return QString();
    const char *text = api->last_error(api);
    if (!text)
        return QString();
    return scrubPassword(QString::fromUtf8(text), password);
}

static bool apiComplete(const ArpDbApi *api)
{
    return api
        && api->destroy
        && api->open
        && api->close
        && api->exec
        && api->query;
}

}

namespace arp {

struct Db::Data {
    QLibrary *library;
    ArpDbApi *api;
    ArpDbConnection *connection;
    QString driver;
    QString libraryName;
    QString host;
    int port;
    QString database;
    QString user;
    QString passwordEnv;
    bool loaded;

    Data()
        : library(nullptr)
        , api(nullptr)
        , connection(nullptr)
        , port(0)
        , loaded(false)
    {
    }
};

Db::Db()
    : d(new Data)
{
}

Db::~Db()
{
    close();
    if (d->api && d->api->destroy)
        d->api->destroy(d->api);
    d->api = nullptr;
    delete d->library;
    d->library = nullptr;
    delete d;
    d = nullptr;
}

void Db::close()
{
    if (d->api && d->connection && d->api->close)
        d->api->close(d->api, d->connection);
    d->connection = nullptr;
}

bool Db::loadFromIni(const QString &iniPath, QString *errorMessage)
{
    return loadFromIni(iniPath, QString(), errorMessage);
}

bool Db::loadFromIni(const QString &iniPath,
                     const QString &libraryDir,
                     QString *errorMessage)
{
    IniConfig config;
    if (!parseIniFile(iniPath, &config, errorMessage))
        return false;

    if (!libraryDir.isEmpty() && !QDir::isAbsolutePath(config.library)) {
        if (!QDir(libraryDir).exists()) {
            return fail(errorMessage,
                        QString::fromUtf8(u8"库目录不存在: %1").arg(libraryDir));
        }
    }

    const QString fullName = resolvedLibrary(libraryDir, config.library);
    // RTLD_NODELETE：驱动一旦进进程就留到进程结束。卸掉最后一个 Qt SQL 用户后，
    // QCoreApplication 析构还会调用已经卸载的收尾函数。
    // 新库先加载成功再替换旧会话，失败时原来的连接还在。
    QLibrary *library = new QLibrary(fullName);
    library->setLoadHints(QLibrary::PreventUnloadHint);
    if (!library->load()) {
        const QString detail = library->errorString();
        delete library;
        return fail(errorMessage,
                    QString::fromUtf8(u8"加载库失败: %1 (%2)").arg(fullName, detail));
    }

    const QFunctionPointer symbol = library->resolve(ARP_DB_CREATE_SYMBOL);
    if (!symbol) {
        delete library;
        return fail(errorMessage,
                    QString::fromUtf8(u8"库中缺少导出符号 %1: %2")
                        .arg(QLatin1String(ARP_DB_CREATE_SYMBOL), fullName));
    }

    ArpDbCreateFn createFn = reinterpret_cast<ArpDbCreateFn>(symbol);
    ArpDbApi *api = nullptr;
    try {
        api = createFn(ARP_DB_API_VERSION);
    } catch (const std::exception &ex) {
        delete library;
        return fail(errorMessage,
                    QString::fromUtf8(u8"驱动创建异常: %1")
                        .arg(QString::fromUtf8(ex.what())));
    } catch (...) {
        delete library;
        return fail(errorMessage, QString::fromUtf8(u8"驱动创建异常"));
    }

    if (!api) {
        delete library;
        return fail(errorMessage,
                    QString::fromUtf8(u8"驱动拒绝接口版本 %1").arg(ARP_DB_API_VERSION));
    }
    if (!apiComplete(api)) {
        if (api->destroy)
            api->destroy(api);
        delete library;
        return fail(errorMessage, QString::fromUtf8(u8"驱动接口不完整"));
    }

    close();
    if (d->api && d->api->destroy)
        d->api->destroy(d->api);
    delete d->library;
    d->library = library;
    d->api = api;
    d->driver = config.driver;
    d->libraryName = config.library;
    d->host = config.host;
    d->port = config.port;
    d->database = config.database;
    d->user = config.user;
    d->passwordEnv = config.passwordEnv;
    d->loaded = true;
    if (errorMessage)
        errorMessage->clear();
    return true;
}

bool Db::open(QString *errorMessage)
{
    if (!d->loaded || !d->api || !d->api->open)
        return fail(errorMessage, QString::fromUtf8(u8"数据库模块尚未加载"));
    if (!QCoreApplication::instance())
        return fail(errorMessage, QString::fromUtf8(u8"需要先创建 QCoreApplication"));

    const QByteArray envName = d->passwordEnv.toUtf8();
    const char *password = std::getenv(envName.constData());
    if (!password) {
        return fail(errorMessage,
                    QString::fromUtf8(u8"未设置环境变量: %1").arg(d->passwordEnv));
    }

    if (d->connection)
        close();

    const QByteArray host = d->host.toUtf8();
    const QByteArray database = d->database.toUtf8();
    const QByteArray user = d->user.toUtf8();
    const QString passwordText = QString::fromUtf8(password);

    ArpDbOpenParams params;
    params.host = host.constData();
    params.port = d->port;
    params.database = database.constData();
    params.user = user.constData();
    params.password = password;

    ArpDbConnection *connection = nullptr;
    int rc = ARP_DB_ERR_OPEN;
    try {
        rc = d->api->open(d->api, &params, &connection);
    } catch (const std::exception &ex) {
        const QString detail = scrubPassword(QString::fromUtf8(ex.what()), passwordText);
        if (connection && d->api->close)
            d->api->close(d->api, connection);
        return fail(errorMessage,
                    QString::fromUtf8(u8"打开连接失败: %1").arg(detail));
    } catch (...) {
        if (connection && d->api->close)
            d->api->close(d->api, connection);
        return fail(errorMessage, QString::fromUtf8(u8"打开连接失败"));
    }

    if (rc != ARP_DB_OK || !connection) {
        QString detail = driverDetail(d->api, passwordText);
        if (connection && d->api->close)
            d->api->close(d->api, connection);
        if (detail.isEmpty())
            detail = QString::fromUtf8(u8"错误码 %1").arg(rc);
        return fail(errorMessage,
                    QString::fromUtf8(u8"打开连接失败: %1").arg(detail));
    }

    d->connection = connection;
    if (errorMessage)
        errorMessage->clear();
    return true;
}

bool Db::isOpen() const
{
    return d->connection != nullptr;
}

bool Db::exec(const QString &sql, QString *errorMessage)
{
    if (!d->loaded || !d->api || !d->connection || !d->api->exec)
        return fail(errorMessage, QString::fromUtf8(u8"连接未打开"));

    const QByteArray sqlUtf8 = sql.toUtf8();
    int rc = ARP_DB_ERR_EXEC;
    try {
        rc = d->api->exec(d->api, d->connection, sqlUtf8.constData());
    } catch (const std::exception &ex) {
        return fail(errorMessage,
                    QString::fromUtf8(u8"执行失败: %1")
                        .arg(QString::fromUtf8(ex.what())));
    } catch (...) {
        return fail(errorMessage, QString::fromUtf8(u8"执行失败"));
    }
    if (rc != ARP_DB_OK) {
        QString detail = driverDetail(d->api, QString());
        if (detail.isEmpty())
            detail = QString::fromUtf8(u8"错误码 %1").arg(rc);
        return fail(errorMessage, QString::fromUtf8(u8"执行失败: %1").arg(detail));
    }
    if (errorMessage)
        errorMessage->clear();
    return true;
}

bool Db::query(const QString &sql,
               ArpDbRowCallback callback,
               void *userData,
               QString *errorMessage)
{
    if (!d->loaded || !d->api || !d->connection || !d->api->query)
        return fail(errorMessage, QString::fromUtf8(u8"连接未打开"));
    if (!callback)
        return fail(errorMessage, QString::fromUtf8(u8"query 回调为空"));

    const QByteArray sqlUtf8 = sql.toUtf8();
    int rc = ARP_DB_ERR_QUERY;
    try {
        rc = d->api->query(d->api, d->connection, sqlUtf8.constData(), callback, userData);
    } catch (const std::exception &ex) {
        return fail(errorMessage,
                    QString::fromUtf8(u8"查询失败: %1")
                        .arg(QString::fromUtf8(ex.what())));
    } catch (...) {
        return fail(errorMessage, QString::fromUtf8(u8"查询失败"));
    }
    if (rc != ARP_DB_OK) {
        QString detail = driverDetail(d->api, QString());
        if (detail.isEmpty())
            detail = QString::fromUtf8(u8"错误码 %1").arg(rc);
        return fail(errorMessage, QString::fromUtf8(u8"查询失败: %1").arg(detail));
    }
    if (errorMessage)
        errorMessage->clear();
    return true;
}

QString Db::driver() const
{
    return d->driver;
}

QString Db::libraryName() const
{
    return d->libraryName;
}

QString Db::host() const
{
    return d->host;
}

int Db::port() const
{
    return d->port;
}

QString Db::databaseName() const
{
    return d->database;
}

QString Db::user() const
{
    return d->user;
}

QString Db::passwordEnv() const
{
    return d->passwordEnv;
}

}

static_assert(ARP_DB_API_VERSION == 1, "arp_db ABI version is 1");
