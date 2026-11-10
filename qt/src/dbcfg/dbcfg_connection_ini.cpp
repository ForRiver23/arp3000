#include "dbcfg_connection_ini.h"
#include "dbcfg_i18n.h"

#include <QFile>
#include <QHash>
#include <QTextStream>

namespace arp {
namespace dbcfg {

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

bool setError(QString *errorMessage, const QString &text)
{
    if (errorMessage != 0) {
        *errorMessage = text;
    }
    return false;
}

bool isKnownKey(const QString &key)
{
    for (int i = 0; i < kIniKeyCount; ++i) {
        if (key == QLatin1String(kIniKeys[i])) {
            return true;
        }
    }
    return false;
}

bool containsBreak(const QString &text)
{
    return text.contains(QLatin1Char('\n')) || text.contains(QLatin1Char('\r'));
}

} // namespace

const char *passwordEnvName()
{
    return "ARP_DB_PASSWORD";
}

bool isKnownDriver(const QString &driver)
{
    return driver == QLatin1String("mysql")
        || driver == QLatin1String("oracle")
        || driver == QLatin1String("dameng");
}

QString defaultLibraryForDriver(const QString &driver)
{
    if (driver == QLatin1String("oracle")) {
        return QStringLiteral("arp_db_oracle");
    }
    if (driver == QLatin1String("dameng")) {
        return QStringLiteral("arp_db_dameng");
    }
    return QStringLiteral("arp_db_mysql");
}

DbConnectionFields defaultConnectionFields()
{
    DbConnectionFields fields;
    fields.driver = QStringLiteral("mysql");
    fields.library = defaultLibraryForDriver(fields.driver);
    fields.host.clear();
    fields.port = 0;
    fields.database.clear();
    fields.user.clear();
    return fields;
}

bool validateConnectionFields(const DbConnectionFields &fields, QString *errorMessage)
{
    if (!isKnownDriver(fields.driver)) {
        return setError(errorMessage, dbcfgTr("驱动无效。"));
    }
    if (fields.library.trimmed().isEmpty()) {
        return setError(errorMessage, dbcfgTr("驱动库不能为空。"));
    }
    if (fields.port < 0 || fields.port > 65535) {
        return setError(errorMessage, dbcfgTr("端口无效。"));
    }
    if (containsBreak(fields.driver) || containsBreak(fields.library)
        || containsBreak(fields.host) || containsBreak(fields.database)
        || containsBreak(fields.user)) {
        return setError(errorMessage, dbcfgTr("连接项不能包含换行。"));
    }
    if (errorMessage != 0) {
        errorMessage->clear();
    }
    return true;
}

ConnectionIniStatus readConnectionIni(const QString &path,
                                      DbConnectionFields *fields,
                                      QString *errorMessage)
{
    if (fields == 0) {
        setError(errorMessage, dbcfgTr("内部错误。"));
        return ConnectionIniInvalid;
    }
    if (path.isEmpty()) {
        setError(errorMessage, dbcfgTr("未指定配置文件。"));
        return ConnectionIniMissing;
    }

    QFile file(path);
    if (!file.exists()) {
        setError(errorMessage, dbcfgTr("配置文件不存在。"));
        return ConnectionIniMissing;
    }
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        setError(errorMessage, dbcfgTr("无法读取配置文件。"));
        return ConnectionIniInvalid;
    }
    if (file.size() > kMaxIniBytes) {
        setError(errorMessage, dbcfgTr("配置文件过大。"));
        return ConnectionIniInvalid;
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
            setError(errorMessage, dbcfgTr("配置文件不支持分段。"));
            return ConnectionIniInvalid;
        }
        const int eq = trimmed.indexOf(QLatin1Char('='));
        if (eq <= 0) {
            setError(errorMessage, dbcfgTr("配置行无效。"));
            return ConnectionIniInvalid;
        }
        const QString key = trimmed.left(eq).trimmed();
        const QString value = trimmed.mid(eq + 1).trimmed();
        if (key.compare(QLatin1String("password"), Qt::CaseInsensitive) == 0) {
            setError(errorMessage, dbcfgTr("口令不能写入配置，只能使用环境变量 %1。")
                                       .arg(QLatin1String(passwordEnvName())));
            return ConnectionIniInvalid;
        }
        if (!isKnownKey(key)) {
            setError(errorMessage, dbcfgTr("无法识别的配置项。"));
            return ConnectionIniInvalid;
        }
        if (values.contains(key)) {
            setError(errorMessage, dbcfgTr("配置项重复。"));
            return ConnectionIniInvalid;
        }
        values.insert(key, value);
    }

    for (int i = 0; i < kIniKeyCount; ++i) {
        if (!values.contains(QLatin1String(kIniKeys[i]))) {
            setError(errorMessage, dbcfgTr("配置文件缺少连接项。"));
            return ConnectionIniInvalid;
        }
    }

    DbConnectionFields parsed;
    parsed.driver = values.value(QLatin1String("driver"));
    parsed.library = values.value(QLatin1String("library"));
    parsed.host = values.value(QLatin1String("host"));
    parsed.database = values.value(QLatin1String("database"));
    parsed.user = values.value(QLatin1String("user"));
    const QString passwordEnv = values.value(QLatin1String("password_env"));
    if (passwordEnv != QLatin1String(passwordEnvName())) {
        setError(errorMessage, dbcfgTr("口令只能使用环境变量 %1。").arg(QLatin1String(passwordEnvName())));
        return ConnectionIniInvalid;
    }
    if (!isKnownDriver(parsed.driver)) {
        setError(errorMessage, dbcfgTr("驱动无效，不改试其他驱动库。"));
        return ConnectionIniInvalid;
    }
    if (parsed.library.isEmpty()) {
        setError(errorMessage, dbcfgTr("驱动库不能为空。"));
        return ConnectionIniInvalid;
    }

    bool portOk = false;
    const int port = values.value(QLatin1String("port")).toInt(&portOk, 10);
    if (!portOk || port < 0 || port > 65535) {
        setError(errorMessage, dbcfgTr("端口无效。"));
        return ConnectionIniInvalid;
    }
    parsed.port = port;
    if (!validateConnectionFields(parsed, errorMessage)) {
        return ConnectionIniInvalid;
    }
    *fields = parsed;
    if (errorMessage != 0) {
        errorMessage->clear();
    }
    return ConnectionIniOk;
}

bool writeConnectionIni(const QString &path,
                        const DbConnectionFields &fields,
                        QString *errorMessage)
{
    if (path.isEmpty()) {
        return setError(errorMessage, dbcfgTr("未指定配置文件。"));
    }
    DbConnectionFields normalized = fields;
    normalized.driver = normalized.driver.trimmed();
    normalized.library = normalized.library.trimmed();
    normalized.host = normalized.host.trimmed();
    normalized.database = normalized.database.trimmed();
    normalized.user = normalized.user.trimmed();
    if (!validateConnectionFields(normalized, errorMessage)) {
        return false;
    }

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        return setError(errorMessage, dbcfgTr("无法写入配置文件。"));
    }
    QTextStream out(&file);
    out.setCodec("UTF-8");
    out << "; "
        << dbcfgTr("口令不写在本文件中，只从环境变量 %1 读取。").arg(QLatin1String(passwordEnvName()))
        << '\n';
    out << "driver=" << normalized.driver << '\n';
    out << "library=" << normalized.library << '\n';
    out << "host=" << normalized.host << '\n';
    out << "port=" << normalized.port << '\n';
    out << "database=" << normalized.database << '\n';
    out << "user=" << normalized.user << '\n';
    out << "password_env=" << QLatin1String(passwordEnvName()) << '\n';
    if (out.status() != QTextStream::Ok) {
        return setError(errorMessage, dbcfgTr("无法写入配置文件。"));
    }
    if (errorMessage != 0) {
        errorMessage->clear();
    }
    return true;
}

} // namespace dbcfg
} // namespace arp
