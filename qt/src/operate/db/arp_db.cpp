#include "arp_db.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QStringList>
#include <QTextStream>

#include <cstdlib>
#include <exception>

namespace arp {

namespace {

const qint64 kMaxIniBytes = 64 * 1024;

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

bool setError(QString *errorMessage, const QString &text) {
    if (errorMessage != 0) {
        *errorMessage = text;
    }
    return false;
}

bool isKnownKey(const QString &key) {
    for (int i = 0; i < kIniKeyCount; ++i) {
        if (key == QLatin1String(kIniKeys[i])) {
            return true;
        }
    }
    return false;
}

bool isEnvName(const QString &name) {
    if (name.isEmpty()) {
        return false;
    }
    const ushort first = name.at(0).unicode();
    if (!((first >= 'A' && first <= 'Z') || (first >= 'a' && first <= 'z') || first == '_')) {
        return false;
    }
    for (int i = 1; i < name.size(); ++i) {
        const ushort ch = name.at(i).unicode();
        const bool ok = (ch >= 'A' && ch <= 'Z')
            || (ch >= 'a' && ch <= 'z')
            || (ch >= '0' && ch <= '9')
            || ch == '_';
        if (!ok) {
            return false;
        }
    }
    return true;
}

QString scrubPassword(QString text, const QString &password) {
    if (!password.isEmpty()) {
        text.replace(password, QLatin1String("***"));
    }
    return text;
}

bool parseIniFile(const QString &path, ArpDbConfig *config, QString *errorMessage) {
    if (path.isEmpty()) {
        return setError(errorMessage, QString::fromUtf8("配置文件路径为空"));
    }
    if (config == 0) {
        return setError(errorMessage, QString::fromUtf8("配置输出指针为空"));
    }

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return setError(errorMessage,
                        QString::fromUtf8("无法读取配置文件: %1 (%2)").arg(path, file.errorString()));
    }
    if (file.size() > kMaxIniBytes) {
        return setError(errorMessage, QString::fromUtf8("配置文件过大"));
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
        if (trimmed.isEmpty()
            || trimmed.startsWith(QLatin1Char('#'))
            || trimmed.startsWith(QLatin1Char(';'))) {
            continue;
        }
        if (trimmed.startsWith(QLatin1Char('['))) {
            return setError(errorMessage, QString::fromUtf8("配置文件不支持分段: 第 %1 行").arg(lineNo));
        }
        const int eq = trimmed.indexOf(QLatin1Char('='));
        if (eq <= 0) {
            return setError(errorMessage, QString::fromUtf8("配置行无效: 第 %1 行").arg(lineNo));
        }
        const QString key = trimmed.left(eq).trimmed();
        const QString value = trimmed.mid(eq + 1).trimmed();
        if (key.compare(QLatin1String("password"), Qt::CaseInsensitive) == 0) {
            return setError(errorMessage,
                            QString::fromUtf8("配置里不能写口令，只能通过 password_env 指定环境变量"));
        }
        if (!isKnownKey(key)) {
            return setError(errorMessage, QString::fromUtf8("无法识别的配置项: %1").arg(key));
        }
        if (values.contains(key)) {
            return setError(errorMessage, QString::fromUtf8("配置项重复: %1").arg(key));
        }
        values.insert(key, value);
    }

    for (int i = 0; i < kIniKeyCount; ++i) {
        const QString key = QLatin1String(kIniKeys[i]);
        /* password_env 可以不写。不用口令的库（如 SQLite）不需要它。 */
        if (key == QLatin1String("password_env")) {
            continue;
        }
        if (!values.contains(key)) {
            return setError(errorMessage, QString::fromUtf8("缺少配置项: %1").arg(key));
        }
    }

    ArpDbConfig parsed;
    parsed.driver = values.value(QLatin1String("driver"));
    parsed.library = values.value(QLatin1String("library"));
    parsed.host = values.value(QLatin1String("host"));
    parsed.database = values.value(QLatin1String("database"));
    parsed.user = values.value(QLatin1String("user"));
    parsed.passwordEnv = values.value(QLatin1String("password_env"));
    if (parsed.driver.isEmpty()) {
        return setError(errorMessage, QString::fromUtf8("配置项 driver 为空"));
    }
    if (parsed.library.isEmpty()) {
        return setError(errorMessage, QString::fromUtf8("配置项 library 为空"));
    }
    if (!parsed.passwordEnv.isEmpty() && !isEnvName(parsed.passwordEnv)) {
        return setError(errorMessage, QString::fromUtf8("password_env 不是合法的环境变量名"));
    }

    bool portOk = false;
    const int port = values.value(QLatin1String("port")).toInt(&portOk, 10);
    if (!portOk || port < 0 || port > 65535) {
        return setError(errorMessage, QString::fromUtf8("端口无效"));
    }
    parsed.port = port;
    *config = parsed;
    return true;
}

QString resolvedLibrary(const QString &libraryDir, const QString &library) {
    if (libraryDir.isEmpty() || QDir::isAbsolutePath(library)) {
        return library;
    }
    return QDir(libraryDir).filePath(library);
}

QString driverDetail(ArpDbApi *api, const QString &password) {
    if (api == 0 || api->last_error == 0) {
        return QString();
    }
    const char *text = api->last_error(api);
    if (text == 0) {
        return QString();
    }
    return scrubPassword(QString::fromUtf8(text), password);
}

bool apiComplete(const ArpDbApi *api) {
    return api != 0
        && api->destroy != 0
        && api->open != 0
        && api->close != 0
        && api->exec != 0
        && api->query != 0
        && api->last_error != 0;
}

/* 按行切脚本：跳过空行和 -- 注释，语句以行末分号结束。一行不允许放两条语句。 */
bool splitScript(const QString &path, QStringList *statements, QString *errorMessage) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return setError(errorMessage, QString::fromUtf8("无法读取脚本: %1").arg(path));
    }
    const QString text = QString::fromUtf8(file.readAll());
    const QStringList lines = text.split(QLatin1Char('\n'));
    QString current;
    for (int i = 0; i < lines.size(); ++i) {
        const QString line = lines.at(i).trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1String("--"))) {
            continue;
        }
        const bool ends = line.endsWith(QLatin1Char(';'));
        const QString body = ends ? line.left(line.size() - 1) : line;
        if (body.contains(QLatin1Char(';'))) {
            return setError(errorMessage, QString::fromUtf8("脚本第 %1 行有多条语句").arg(i + 1));
        }
        if (ends) {
            current += body;
            statements->append(current.trimmed());
            current.clear();
        } else {
            current += body + QLatin1Char(' ');
        }
    }
    if (!current.trimmed().isEmpty()) {
        return setError(errorMessage, QString::fromUtf8("脚本末尾语句缺少分号"));
    }
    return true;
}

} // namespace

const char ArpDb::kExampleIniPath[] = "qt/src/operate/db/database.ini.example";

ArpDb::ArpDb()
    : m_library(0)
    , m_api(0)
    , m_connection(0)
    , m_port(0)
    , m_loaded(false) {
}

ArpDb::~ArpDb() {
    releaseSession();
}

void ArpDb::releaseSession() {
    close();
    if (m_api != 0 && m_api->destroy != 0) {
        ArpDbApi *api = m_api;
        m_api = 0;
        api->destroy(api);
    }
    m_api = 0;
    delete m_library;
    m_library = 0;
    m_loaded = false;
}

void ArpDb::close() {
    if (m_api != 0 && m_connection != 0 && m_api->close != 0) {
        m_api->close(m_api, m_connection);
    }
    m_connection = 0;
}

bool ArpDb::loadConfig(const QString &iniPath, ArpDbConfig *config, QString *errorMessage) {
    return parseIniFile(iniPath, config, errorMessage);
}

bool ArpDb::loadFromIni(const QString &iniPath, QString *errorMessage) {
    return loadFromIni(iniPath, QString(), errorMessage);
}

bool ArpDb::loadFromIni(const QString &iniPath, const QString &libraryDir, QString *errorMessage) {
    ArpDbConfig config;
    if (!parseIniFile(iniPath, &config, errorMessage)) {
        return false;
    }
    if (!libraryDir.isEmpty() && !QDir::isAbsolutePath(config.library)) {
        if (!QDir(libraryDir).exists()) {
            return setError(errorMessage, QString::fromUtf8("库目录不存在: %1").arg(libraryDir));
        }
    }

    const QString fullName = resolvedLibrary(libraryDir, config.library);
    /* 驱动留在进程里。卸掉 Qt SQL 的最后一个用户后，QCoreApplication 析构还会进已经卸载的收尾函数。 */
    /* 新库先加载成功再替换旧会话，失败时原来的连接还在。 */
    QLibrary *library = new QLibrary(fullName);
    library->setLoadHints(QLibrary::PreventUnloadHint);
    if (!library->load()) {
        const QString detail = library->errorString();
        delete library;
        return setError(errorMessage, QString::fromUtf8("加载库失败: %1 (%2)").arg(fullName, detail));
    }

    const QFunctionPointer symbol = library->resolve(ARP_DB_CREATE_SYMBOL);
    if (symbol == 0) {
        delete library;
        return setError(errorMessage,
                        QString::fromUtf8("库中缺少导出符号 %1: %2")
                            .arg(QLatin1String(ARP_DB_CREATE_SYMBOL), fullName));
    }

    ArpDbCreateFn createFn = reinterpret_cast<ArpDbCreateFn>(symbol);
    ArpDbApi *api = 0;
    try {
        api = createFn(ARP_DB_API_VERSION);
    } catch (const std::exception &ex) {
        delete library;
        return setError(errorMessage, QString::fromUtf8("驱动创建异常: %1").arg(QString::fromUtf8(ex.what())));
    } catch (...) {
        delete library;
        return setError(errorMessage, QString::fromUtf8("驱动创建异常"));
    }

    if (api == 0) {
        delete library;
        return setError(errorMessage, QString::fromUtf8("驱动拒绝接口版本 %1").arg(ARP_DB_API_VERSION));
    }
    if (!apiComplete(api)) {
        if (api->destroy != 0) {
            api->destroy(api);
        }
        delete library;
        return setError(errorMessage, QString::fromUtf8("驱动接口不完整"));
    }

    releaseSession();
    m_library = library;
    m_api = api;
    m_driver = config.driver;
    m_libraryName = config.library;
    m_host = config.host;
    m_port = config.port;
    m_database = config.database;
    m_user = config.user;
    m_passwordEnv = config.passwordEnv;
    m_loaded = true;
    if (errorMessage != 0) {
        errorMessage->clear();
    }
    return true;
}

bool ArpDb::open(QString *errorMessage) {
    if (!m_loaded || m_api == 0 || m_api->open == 0) {
        return setError(errorMessage, QString::fromUtf8("数据库模块尚未加载"));
    }
    if (QCoreApplication::instance() == 0) {
        return setError(errorMessage, QString::fromUtf8("需要先创建 QCoreApplication"));
    }

    /* password_env 为空时口令是空串。写了名字时，该变量必须已设置。 */
    static const char kNoPassword[] = "";
    const char *password = kNoPassword;
    if (!m_passwordEnv.isEmpty()) {
        const QByteArray envName = m_passwordEnv.toUtf8();
        password = std::getenv(envName.constData());
        if (password == 0) {
            return setError(errorMessage, QString::fromUtf8("未设置环境变量: %1").arg(m_passwordEnv));
        }
    }

    if (m_connection != 0) {
        close();
    }

    const QByteArray host = m_host.toUtf8();
    const QByteArray database = m_database.toUtf8();
    const QByteArray user = m_user.toUtf8();
    const QString passwordText = QString::fromUtf8(password);

    ArpDbOpenParams params;
    params.host = host.constData();
    params.port = m_port;
    params.database = database.constData();
    params.user = user.constData();
    params.password = password;

    ArpDbConnection *connection = 0;
    int rc = ARP_DB_ERR_OPEN;
    try {
        rc = m_api->open(m_api, &params, &connection);
    } catch (const std::exception &ex) {
        const QString detail = scrubPassword(QString::fromUtf8(ex.what()), passwordText);
        if (connection != 0 && m_api->close != 0) {
            m_api->close(m_api, connection);
        }
        return setError(errorMessage, QString::fromUtf8("打开连接失败: %1").arg(detail));
    } catch (...) {
        if (connection != 0 && m_api->close != 0) {
            m_api->close(m_api, connection);
        }
        return setError(errorMessage, QString::fromUtf8("打开连接失败"));
    }

    if (rc != ARP_DB_OK || connection == 0) {
        QString detail = driverDetail(m_api, passwordText);
        if (connection != 0 && m_api->close != 0) {
            m_api->close(m_api, connection);
        }
        if (detail.isEmpty()) {
            detail = QString::fromUtf8("错误码 %1").arg(rc);
        }
        return setError(errorMessage, QString::fromUtf8("打开连接失败: %1").arg(detail));
    }

    m_connection = connection;
    if (errorMessage != 0) {
        errorMessage->clear();
    }
    return true;
}

bool ArpDb::isOpen() const {
    return m_connection != 0;
}

bool ArpDb::exec(const QString &sql, QString *errorMessage) {
    if (!m_loaded || m_api == 0 || m_connection == 0 || m_api->exec == 0) {
        return setError(errorMessage, QString::fromUtf8("连接未打开"));
    }
    const QByteArray sqlUtf8 = sql.toUtf8();
    int rc = ARP_DB_ERR_EXEC;
    try {
        rc = m_api->exec(m_api, m_connection, sqlUtf8.constData());
    } catch (const std::exception &ex) {
        return setError(errorMessage, QString::fromUtf8("执行失败: %1").arg(QString::fromUtf8(ex.what())));
    } catch (...) {
        return setError(errorMessage, QString::fromUtf8("执行失败"));
    }
    if (rc != ARP_DB_OK) {
        QString detail = driverDetail(m_api, QString());
        if (detail.isEmpty()) {
            detail = QString::fromUtf8("错误码 %1").arg(rc);
        }
        return setError(errorMessage, QString::fromUtf8("执行失败: %1").arg(detail));
    }
    if (errorMessage != 0) {
        errorMessage->clear();
    }
    return true;
}

bool ArpDb::execScript(const QString &path, int *statementCount, QString *errorMessage) {
    QStringList statements;
    if (!splitScript(path, &statements, errorMessage)) {
        return false;
    }
    for (int i = 0; i < statements.size(); ++i) {
        if (!exec(statements.at(i), errorMessage)) {
            *errorMessage = QString::fromUtf8("第 %1 条语句失败: %2 (%3)")
                                .arg(QString::number(i + 1), statements.at(i).left(60), *errorMessage);
            return false;
        }
    }
    if (statementCount != 0) {
        *statementCount = statements.size();
    }
    return true;
}

bool ArpDb::query(const QString &sql, ArpDbRowCallback callback, void *userData, QString *errorMessage) {
    if (!m_loaded || m_api == 0 || m_connection == 0 || m_api->query == 0) {
        return setError(errorMessage, QString::fromUtf8("连接未打开"));
    }
    if (callback == 0) {
        return setError(errorMessage, QString::fromUtf8("query 回调为空"));
    }
    const QByteArray sqlUtf8 = sql.toUtf8();
    int rc = ARP_DB_ERR_QUERY;
    try {
        rc = m_api->query(m_api, m_connection, sqlUtf8.constData(), callback, userData);
    } catch (const std::exception &ex) {
        return setError(errorMessage, QString::fromUtf8("查询失败: %1").arg(QString::fromUtf8(ex.what())));
    } catch (...) {
        return setError(errorMessage, QString::fromUtf8("查询失败"));
    }
    if (rc != ARP_DB_OK) {
        QString detail = driverDetail(m_api, QString());
        if (detail.isEmpty()) {
            detail = QString::fromUtf8("错误码 %1").arg(rc);
        }
        return setError(errorMessage, QString::fromUtf8("查询失败: %1").arg(detail));
    }
    if (errorMessage != 0) {
        errorMessage->clear();
    }
    return true;
}

QString ArpDb::driver() const {
    return m_driver;
}

QString ArpDb::libraryName() const {
    return m_libraryName;
}

QString ArpDb::host() const {
    return m_host;
}

int ArpDb::port() const {
    return m_port;
}

QString ArpDb::databaseName() const {
    return m_database;
}

QString ArpDb::user() const {
    return m_user;
}

QString ArpDb::passwordEnv() const {
    return m_passwordEnv;
}

} // namespace arp

static_assert(ARP_DB_API_VERSION == 1, "arp_db ABI version is 1");
