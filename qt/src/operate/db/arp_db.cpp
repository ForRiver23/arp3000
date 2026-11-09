#include "arp_db.h"

#include <QByteArray>
#include <QFile>
#include <QHash>
#include <QStringList>

#include <cstdlib>

namespace arp {

namespace {

bool setError(QString *errorMessage, const QString &message) {
    if (errorMessage != 0) {
        *errorMessage = message;
    }
    return false;
}

bool isEnvName(const QString &name) {
    if (name.isEmpty()) {
        return false;
    }
    QChar first = name.at(0);
    if (!first.isLetter() && first != QLatin1Char('_')) {
        return false;
    }
    for (int i = 1; i < name.size(); ++i) {
        QChar ch = name.at(i);
        if (!ch.isLetterOrNumber() && ch != QLatin1Char('_')) {
            return false;
        }
    }
    return true;
}

bool parseIni(const QString &iniPath, QHash<QString, QString> *values, QString *errorMessage) {
    QFile file(iniPath);
    if (!file.open(QIODevice::ReadOnly)) {
        return setError(errorMessage, QString("找不到数据库配置：%1").arg(iniPath));
    }
    while (!file.atEnd()) {
        QString line = QString::fromUtf8(file.readLine()).trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char(';')) || line.startsWith(QLatin1Char('#'))) {
            continue;
        }
        if (line.startsWith(QLatin1Char('['))) {
            continue;
        }
        int split = line.indexOf(QLatin1Char('='));
        if (split <= 0) {
            return setError(errorMessage, "数据库配置有无法识别的行");
        }
        QString key = line.left(split).trimmed();
        QString value = line.mid(split + 1).trimmed();
        if (values->contains(key)) {
            return setError(errorMessage, QString("数据库配置重复项 %1").arg(key));
        }
        values->insert(key, value);
    }
    return true;
}

bool hasInlinePassword(const QHash<QString, QString> &values) {
    QStringList keys = values.keys();
    for (int i = 0; i < keys.size(); ++i) {
        if (keys.at(i).compare(QLatin1String("password"), Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

QString missingText(const char *errorText, const QString &fallback) {
    QString message = QString::fromUtf8(errorText);
    if (message.isEmpty()) {
        return fallback;
    }
    return message;
}

} // namespace

const char ArpDb::kExampleIniPath[] = "qt/src/operate/db/database.ini.example";

ArpDb::ArpDb() : m_api(0), m_open(false) {}

ArpDb::~ArpDb() {
    close();
}

void ArpDb::unloadQuietly() {
    if (m_library.isLoaded()) {
        m_library.unload();
    }
    m_library.setFileName(QString());
    m_api = 0;
    m_open = false;
}

bool ArpDb::loadConfig(const QString &iniPath, ArpDbConfig *config, QString *errorMessage) {
    if (config == 0) {
        return setError(errorMessage, "配置输出指针为空");
    }
    QHash<QString, QString> values;
    if (!parseIni(iniPath, &values, errorMessage)) {
        return false;
    }
    if (hasInlinePassword(values)) {
        return setError(errorMessage, "配置里不能写口令，只能通过 password_env 指定环境变量");
    }

    const char *required[] = {"driver", "library", "host", "port", "database", "user", "password_env"};
    for (int i = 0; i < 7; ++i) {
        if (!values.contains(QLatin1String(required[i]))) {
            return setError(errorMessage, QString("数据库配置缺少 %1").arg(QLatin1String(required[i])));
        }
    }

    ArpDbConfig parsed;
    parsed.driver = values.value(QLatin1String("driver"));
    parsed.library = values.value(QLatin1String("library"));
    parsed.host = values.value(QLatin1String("host"));
    parsed.database = values.value(QLatin1String("database"));
    parsed.user = values.value(QLatin1String("user"));
    parsed.passwordEnv = values.value(QLatin1String("password_env"));
    if (parsed.driver.isEmpty() || parsed.library.isEmpty()) {
        return setError(errorMessage, "driver 和 library 不能为空");
    }
    if (!isEnvName(parsed.passwordEnv)) {
        return setError(errorMessage, "password_env 必须是环境变量名");
    }

    bool portOk = false;
    int port = values.value(QLatin1String("port")).toInt(&portOk);
    if (!portOk || port < 0 || port > 65535) {
        return setError(errorMessage, "port 不是 0 到 65535 的整数");
    }
    parsed.port = port;
    *config = parsed;
    return true;
}

bool ArpDb::open(const ArpDbConfig &config, QString *errorMessage) {
    if (m_open || m_api != 0) {
        return setError(errorMessage, "连接已经打开");
    }
    if (config.driver.isEmpty() || config.library.isEmpty() || config.passwordEnv.isEmpty()) {
        return setError(errorMessage, "driver、library 和 password_env 不能为空");
    }
    if (config.port < 0 || config.port > 65535) {
        return setError(errorMessage, "port 不是 0 到 65535 的整数");
    }

    m_library.setFileName(config.library);
    if (!m_library.load()) {
        QString detail = m_library.errorString();
        QString libraryName = config.library;
        unloadQuietly();
        return setError(errorMessage, QString("找不到驱动库 %1：%2").arg(libraryName, detail));
    }

    ArpDbCreateFn createFn = reinterpret_cast<ArpDbCreateFn>(m_library.resolve("arp_db_create"));
    if (createFn == 0) {
        QString libraryName = config.library;
        unloadQuietly();
        return setError(errorMessage, QString("驱动库 %1 没有导出 arp_db_create").arg(libraryName));
    }

    ArpDbApi *api = createFn(ARP_DB_API_VERSION);
    if (api == 0) {
        unloadQuietly();
        return setError(errorMessage, QString("驱动库拒绝接口版本 %1").arg(ARP_DB_API_VERSION));
    }
    if (api->version != ARP_DB_API_VERSION) {
        int actual = api->version;
        unloadQuietly();
        return setError(errorMessage,
                        QString("驱动库接口版本不符：需要 %1，实际 %2").arg(ARP_DB_API_VERSION).arg(actual));
    }
    if (api->destroy == 0 || api->open == 0 || api->close == 0 || api->exec == 0 || api->query == 0) {
        if (api->destroy != 0) {
            api->destroy(api);
        }
        unloadQuietly();
        return setError(errorMessage, "驱动库接口不完整");
    }

    QByteArray envKey = config.passwordEnv.toUtf8();
    const char *password = std::getenv(envKey.constData());
    if (password == 0) {
        api->destroy(api);
        unloadQuietly();
        return setError(errorMessage, QString("未设置口令环境变量 %1").arg(config.passwordEnv));
    }
    if (config.host.isEmpty() || config.database.isEmpty() || config.user.isEmpty()) {
        api->destroy(api);
        unloadQuietly();
        return setError(errorMessage, "主机、库名和用户不能为空");
    }

    QByteArray driver = config.driver.toUtf8();
    QByteArray host = config.host.toUtf8();
    QByteArray database = config.database.toUtf8();
    QByteArray user = config.user.toUtf8();
    ArpDbConnParams params;
    params.driver = driver.constData();
    params.host = host.constData();
    params.port = config.port;
    params.database = database.constData();
    params.user = user.constData();
    params.password = password;

    char errorText[ARP_DB_ERROR_SIZE];
    errorText[0] = '\0';
    int rc = api->open(api, &params, errorText, ARP_DB_ERROR_SIZE);
    if (rc != ARP_DB_OK) {
        api->destroy(api);
        unloadQuietly();
        return setError(errorMessage, missingText(errorText, QString("打开连接失败")));
    }

    m_api = api;
    m_open = true;
    return true;
}

void ArpDb::close() {
    if (m_api != 0 && m_open && m_api->close != 0) {
        m_api->close(m_api);
        m_open = false;
    }
    if (m_api != 0 && m_api->destroy != 0) {
        ArpDbApi *api = m_api;
        m_api = 0;
        api->destroy(api);
    }
    unloadQuietly();
}

bool ArpDb::isOpen() const {
    return m_open;
}

bool ArpDb::exec(const QString &sql, QString *errorMessage) {
    if (!m_open || m_api == 0) {
        return setError(errorMessage, "连接未打开");
    }
    if (sql.isEmpty()) {
        return setError(errorMessage, "SQL 为空");
    }
    QByteArray bytes = sql.toUtf8();
    char errorText[ARP_DB_ERROR_SIZE];
    errorText[0] = '\0';
    int rc = m_api->exec(m_api, bytes.constData(), errorText, ARP_DB_ERROR_SIZE);
    if (rc != ARP_DB_OK) {
        return setError(errorMessage, missingText(errorText, QString("执行失败")));
    }
    return true;
}

bool ArpDb::query(const QString &sql, ArpDbRowCallback callback, void *userData, QString *errorMessage) {
    if (!m_open || m_api == 0) {
        return setError(errorMessage, "连接未打开");
    }
    if (sql.isEmpty()) {
        return setError(errorMessage, "SQL 为空");
    }
    if (callback == 0) {
        return setError(errorMessage, "查询回调为空");
    }
    QByteArray bytes = sql.toUtf8();
    char errorText[ARP_DB_ERROR_SIZE];
    errorText[0] = '\0';
    int rc = m_api->query(m_api, bytes.constData(), callback, userData, errorText, ARP_DB_ERROR_SIZE);
    if (rc != ARP_DB_OK) {
        return setError(errorMessage, missingText(errorText, QString("查询失败")));
    }
    return true;
}

} // namespace arp
