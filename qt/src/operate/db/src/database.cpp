#include "arp/db/database.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QStringList>
#include <QTextStream>
#include <QVector>

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <exception>

namespace arp {

namespace {

const qint64 kMaxIniBytes = 64 * 1024;
const double kMinInt64AsDouble = -9223372036854775808.0;
const double kMaxInt64ExclusiveAsDouble = 9223372036854775808.0;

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

bool parseIniFile(const QString &path, db::DatabaseConfig *config, QString *errorMessage) {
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

    db::DatabaseConfig parsed;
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

/* 装载后的驱动文件：带目录的相对路径按当前目录转成绝对路径，换线程、换工作目录后还找得到；
 * 只有库名的（靠系统搜索）保持原样。 */
QString loadedLibraryPath(const QLibrary &library) {
    const QString name = library.fileName();
    if (QDir::isAbsolutePath(name)
        || (!name.contains(QLatin1Char('/')) && !name.contains(QLatin1Char('\\')))) {
        return name;
    }
    return QFileInfo(name).absoluteFilePath();
}

/* 配置对象的检查，与配置文件的规则一致（文件另外还查格式和重复项）。 */
bool validConfig(const db::DatabaseConfig &config, QString *errorMessage) {
    if (config.driver.isEmpty()) {
        return setError(errorMessage, QString::fromUtf8("配置项 driver 为空"));
    }
    if (config.library.isEmpty()) {
        return setError(errorMessage, QString::fromUtf8("配置项 library 为空"));
    }
    if (!config.passwordEnv.isEmpty() && !isEnvName(config.passwordEnv)) {
        return setError(errorMessage, QString::fromUtf8("password_env 不是合法的环境变量名"));
    }
    if (config.port < 0 || config.port > 65535) {
        return setError(errorMessage, QString::fromUtf8("端口无效"));
    }
    return true;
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
        && api->exec_params != 0
        && api->query_params != 0
        && api->begin != 0
        && api->commit != 0
        && api->rollback != 0
        && api->exec_params_affected != 0
        && api->last_error != 0;
}

/*
 * 切脚本：语句以不在单引号里的分号结束。单引号内的分号原样保留，'' 是引号转义。
 * 行首的 -- 是注释（不在引号里时）。一行可以有多条语句。引号没闭合或末尾缺分号都报错。
 * 文件开头的 UTF-8 BOM 去掉（有的编辑器存盘会加）；连续分号之间的空语句跳过，不当成语句执行。
 */
bool splitScript(const QString &path, QStringList *statements, QString *errorMessage) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return setError(errorMessage, QString::fromUtf8("无法读取脚本: %1").arg(path));
    }
    QString text = QString::fromUtf8(file.readAll());
    if (!text.isEmpty() && text.at(0).unicode() == 0xFEFF) {
        text.remove(0, 1);
    }
    const int size = text.size();
    QString current;
    bool inQuote = false;
    bool lineHead = true;
    for (int i = 0; i < size; ++i) {
        const QChar c = text.at(i);
        if (!inQuote && lineHead && c == QLatin1Char('-') && i + 1 < size
            && text.at(i + 1) == QLatin1Char('-')) {
            while (i + 1 < size && text.at(i + 1) != QLatin1Char('\n')) {
                ++i;
            }
            continue;
        }
        if (c == QLatin1Char('\n')) {
            current += inQuote ? c : QLatin1Char(' ');
            lineHead = true;
            continue;
        }
        if (c == QLatin1Char('\'')) {
            if (inQuote && i + 1 < size && text.at(i + 1) == QLatin1Char('\'')) {
                current += QLatin1String("''");
                ++i;
                lineHead = false;
                continue;
            }
            inQuote = !inQuote;
        } else if (!inQuote && c == QLatin1Char(';')) {
            const QString statement = current.trimmed();
            if (!statement.isEmpty()) {
                statements->append(statement);
            }
            current.clear();
            lineHead = true;
            continue;
        }
        if (!c.isSpace()) {
            lineHead = false;
        }
        current += c;
    }
    if (inQuote) {
        return setError(errorMessage, QString::fromUtf8("脚本里有没闭合的单引号"));
    }
    if (!current.trimmed().isEmpty()) {
        return setError(errorMessage, QString::fromUtf8("脚本末尾语句缺少分号"));
    }
    return true;
}

typedef int (*TransactionFn)(ArpDbApi *api, ArpDbConnection *connection);

/* 调一次事务函数，失败时按「动作: 驱动的错误」报错。 */
bool runTransactionFn(ArpDbApi *api,
                      ArpDbConnection *connection,
                      TransactionFn fn,
                      const QString &what,
                      QString *errorMessage) {
    int rc = ARP_DB_ERR_TRANSACTION;
    try {
        rc = fn(api, connection);
    } catch (const std::exception &ex) {
        return setError(errorMessage,
                        QString::fromUtf8("%1失败: %2").arg(what, QString::fromUtf8(ex.what())));
    } catch (...) {
        return setError(errorMessage, QString::fromUtf8("%1失败").arg(what));
    }
    if (rc != ARP_DB_OK) {
        QString detail = driverDetail(api, QString());
        if (detail.isEmpty()) {
            detail = QString::fromUtf8("错误码 %1").arg(rc);
        }
        return setError(errorMessage, QString::fromUtf8("%1失败: %2").arg(what, detail));
    }
    if (errorMessage != 0) {
        errorMessage->clear();
    }
    return true;
}

/* 参数打包：指针指向 params 里的字节，调用期间 params 必须存活。 */
QVector<ArpDbParam> rawParams(const QList<DbParam> &params) {
    QVector<ArpDbParam> raw(params.size());
    for (int i = 0; i < params.size(); ++i) {
        const DbParam &param = params.at(i);
        ArpDbParam &out = raw[i];
        out.type = ARP_DB_PARAM_NULL;
        out.reserved = 0;
        out.length = 0;
        out.data = 0;
        out.integer = 0;
        out.real = 0.0;
        switch (param.kind) {
        case DbParam::Text:
            out.type = ARP_DB_PARAM_TEXT;
            out.length = static_cast<size_t>(param.data.size());
            out.data = param.data.constData();
            break;
        case DbParam::Bytes:
            out.type = ARP_DB_PARAM_BYTES;
            out.length = static_cast<size_t>(param.data.size());
            out.data = param.data.constData();
            break;
        case DbParam::Integer:
            out.type = ARP_DB_PARAM_INTEGER;
            out.integer = static_cast<int64_t>(param.integer);
            break;
        case DbParam::Real:
            out.type = ARP_DB_PARAM_REAL;
            out.real = param.real;
            break;
        case DbParam::Null:
        default:
            break;
        }
    }
    return raw;
}

/* 把一行类型化结果写入 row，复用已分配的单元格与字节缓冲以消除每行堆分配。 */
void fillRowFromValues(int32_t columnCount, const ArpDbValue *values, DbRow *row) {
    if (columnCount <= 0 || values == 0) {
        row->clear();
        return;
    }
    if (!row->isDetached()) {
        *row = DbRow(columnCount);
    } else if (row->size() != columnCount) {
        row->resize(columnCount);
    }
    DbValue *cells = row->data();
    for (int i = 0; i < columnCount; ++i) {
        const ArpDbValue &value = values[i];
        DbValue &cell = cells[i];
        switch (value.type) {
        case ARP_DB_VALUE_INTEGER:
            cell.kind = DbValue::Integer;
            cell.integer = static_cast<qint64>(value.integer);
            cell.real = 0.0;
            if (!cell.data.isEmpty()) {
                cell.data.resize(0);
            }
            break;
        case ARP_DB_VALUE_REAL:
            cell.kind = DbValue::Real;
            cell.integer = 0;
            cell.real = value.real;
            if (!cell.data.isEmpty()) {
                cell.data.resize(0);
            }
            break;
        case ARP_DB_VALUE_BYTES:
        case ARP_DB_VALUE_TEXT: {
            cell.kind = value.type == ARP_DB_VALUE_BYTES ? DbValue::Bytes : DbValue::Text;
            cell.integer = 0;
            cell.real = 0.0;
            const int len = static_cast<int>(value.length);
            if (len <= 0) {
                cell.data.resize(0);
            } else {
                cell.data.resize(len);
                std::memcpy(cell.data.data(), value.data, static_cast<size_t>(len));
            }
            break;
        }
        case ARP_DB_VALUE_NULL:
        default:
            cell.kind = DbValue::Null;
            cell.integer = 0;
            cell.real = 0.0;
            if (!cell.data.isEmpty()) {
                cell.data.resize(0);
            }
            break;
        }
    }
}

int collectRowsTyped(void *userData,
                     int32_t columnCount,
                     const char *const *columnNames,
                     const ArpDbValue *values) {
    (void)columnNames;
    DbRow row;
    fillRowFromValues(columnCount, values, &row);
    static_cast<QList<DbRow> *>(userData)->append(row);
    return 0;
}

/* 逐行查询共享同一块 DbRow 缓冲；若接收方未拷贝整行，全表扫描期间不产生每行容器分配。 */
struct ForwardRowState {
    db::DbRowSink *sink;
    DbRow row;
};

int forwardRowTyped(void *userData,
                    int32_t columnCount,
                    const char *const *columnNames,
                    const ArpDbValue *values) {
    (void)columnNames;
    ForwardRowState *state = static_cast<ForwardRowState *>(userData);
    fillRowFromValues(columnCount, values, &state->row);
    return state->sink->onRow(state->row) ? 0 : 1;
}

} // namespace

const char arp::db::Database::kExampleIniPath[] = "qt/src/operate/db/database.ini.example";

arp::db::Database::Database()
    : m_library(0)
    , m_api(0)
    , m_apiVersion(0)
    , m_inTransaction(false)
    , m_connection(0)
    , m_port(0)
    , m_loaded(false) {
}

arp::db::Database::~Database() {
    releaseSession();
}

void arp::db::Database::releaseSession() {
    close();
    if (m_api != 0 && m_api->destroy != 0) {
        ArpDbApi *api = m_api;
        m_api = 0;
        api->destroy(api);
    }
    m_api = 0;
    m_apiVersion = 0;
    delete m_library;
    m_library = 0;
    m_loaded = false;
}

/* 还在事务里时由驱动的 close 回滚（见 arp_db_api.h 说明）。 */
void arp::db::Database::close() {
    if (m_api != 0 && m_connection != 0 && m_api->close != 0) {
        m_api->close(m_api, m_connection);
    }
    m_connection = 0;
    m_inTransaction = false;
}

bool arp::db::Database::loadConfig(const QString &iniPath, db::DatabaseConfig *config, QString *errorMessage) {
    return parseIniFile(iniPath, config, errorMessage);
}

bool arp::db::Database::loadFromIni(const QString &iniPath, QString *errorMessage) {
    return loadFromIni(iniPath, QString(), errorMessage);
}

bool arp::db::Database::loadFromIni(const QString &iniPath, const QString &libraryDir, QString *errorMessage) {
    db::DatabaseConfig config;
    if (!parseIniFile(iniPath, &config, errorMessage)) {
        return false;
    }
    return loadFromConfig(config, libraryDir, errorMessage);
}

bool arp::db::Database::loadFromConfig(const db::DatabaseConfig &config, const QString &libraryDir,
                                       QString *errorMessage) {
    if (!validConfig(config, errorMessage)) {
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
        return setError(errorMessage,
                        QString::fromUtf8("驱动拒绝接口版本 %1").arg(ARP_DB_API_VERSION));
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
    m_apiVersion = ARP_DB_API_VERSION;
    m_driver = config.driver;
    m_libraryName = config.library;
    m_libraryPath = loadedLibraryPath(*library);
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

bool arp::db::Database::open(QString *errorMessage) {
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
    m_inTransaction = false;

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

bool arp::db::Database::isOpen() const {
    return m_connection != 0;
}

bool arp::db::Database::exec(const QString &sql, QString *errorMessage) {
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

bool arp::db::Database::execScript(const QString &path, int *statementCount, QString *errorMessage) {
    QStringList statements;
    if (!splitScript(path, &statements, errorMessage)) {
        return false;
    }
    for (int i = 0; i < statements.size(); ++i) {
        QString execError;
        if (!exec(statements.at(i), &execError)) {
            setError(errorMessage,
                     QString::fromUtf8("第 %1 条语句失败: %2 (%3)")
                         .arg(QString::number(i + 1), statements.at(i).left(60), execError));
            return false;
        }
    }
    if (statementCount != 0) {
        *statementCount = statements.size();
    }
    return true;
}

int arp::db::Database::apiVersion() const {
    return m_loaded ? m_apiVersion : 0;
}

bool arp::db::Database::execParams(const QString &sql, const QList<DbParam> &params, QString *errorMessage) {
    if (!m_loaded || m_api == 0 || m_connection == 0) {
        return setError(errorMessage, QString::fromUtf8("连接未打开"));
    }
    const QByteArray sqlUtf8 = sql.toUtf8();
    const QVector<ArpDbParam> raw = rawParams(params);
    int rc = ARP_DB_ERR_EXEC;
    try {
        rc = m_api->exec_params(m_api, m_connection, sqlUtf8.constData(), raw.constData(),
                                raw.size());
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

bool arp::db::Database::queryEach(const QString &sql, const QList<DbParam> &params, DbRowSink *sink,
                                  QString *errorMessage) {
    if (sink == 0) {
        return setError(errorMessage, QString::fromUtf8("结果接收方为空"));
    }
    if (!m_loaded || m_api == 0 || m_connection == 0) {
        return setError(errorMessage, QString::fromUtf8("连接未打开"));
    }
    const QByteArray sqlUtf8 = sql.toUtf8();
    const QVector<ArpDbParam> raw = rawParams(params);
    ForwardRowState state;
    state.sink = sink;
    int rc = ARP_DB_ERR_QUERY;
    try {
        rc = m_api->query_params(m_api, m_connection, sqlUtf8.constData(), raw.constData(),
                                 raw.size(), forwardRowTyped, &state);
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

bool arp::db::Database::supportsTransactions() const {
    return m_loaded && m_api != 0;
}

bool arp::db::Database::inTransaction() const {
    return m_inTransaction;
}

bool arp::db::Database::transactionReady(QString *errorMessage) const {
    if (!m_loaded || m_api == 0 || m_connection == 0) {
        return setError(errorMessage, QString::fromUtf8("连接未打开"));
    }
    return true;
}

bool arp::db::Database::beginTransaction(QString *errorMessage) {
    if (!transactionReady(errorMessage)) {
        return false;
    }
    if (m_inTransaction) {
        return setError(errorMessage, QString::fromUtf8("开始事务失败: 事务已经开始，不支持嵌套"));
    }
    if (!runTransactionFn(m_api, m_connection, m_api->begin, QString::fromUtf8("开始事务"),
                          errorMessage)) {
        return false;
    }
    m_inTransaction = true;
    return true;
}

/* 驱动在提交失败时已回滚，所以无论成败，返回后都不在事务里。 */
bool arp::db::Database::commitTransaction(QString *errorMessage) {
    if (!transactionReady(errorMessage)) {
        return false;
    }
    if (!m_inTransaction) {
        return setError(errorMessage, QString::fromUtf8("提交事务失败: 没有进行中的事务"));
    }
    m_inTransaction = false;
    return runTransactionFn(m_api, m_connection, m_api->commit, QString::fromUtf8("提交事务"),
                            errorMessage);
}

bool arp::db::Database::rollbackTransaction(QString *errorMessage) {
    if (!transactionReady(errorMessage)) {
        return false;
    }
    if (!m_inTransaction) {
        return setError(errorMessage, QString::fromUtf8("回滚事务失败: 没有进行中的事务"));
    }
    m_inTransaction = false;
    return runTransactionFn(m_api, m_connection, m_api->rollback, QString::fromUtf8("回滚事务"),
                            errorMessage);
}

bool arp::db::Database::execParams(const QString &sql, const QList<DbParam> &params,
                                   qint64 *affectedRows, QString *errorMessage) {
    if (affectedRows != 0) {
        *affectedRows = -1;
    }
    if (!transactionReady(errorMessage)) {
        return false;
    }
    const QByteArray sqlUtf8 = sql.toUtf8();
    const QVector<ArpDbParam> raw = rawParams(params);
    int64_t affected = -1;
    int rc = ARP_DB_ERR_EXEC;
    try {
        rc = m_api->exec_params_affected(m_api, m_connection, sqlUtf8.constData(),
                                         raw.constData(), raw.size(), &affected);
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
    if (affectedRows != 0) {
        *affectedRows = static_cast<qint64>(affected);
    }
    if (errorMessage != 0) {
        errorMessage->clear();
    }
    return true;
}

bool arp::db::Database::queryRows(const QString &sql, const QList<DbParam> &params, QList<DbRow> *rows,
                      QString *errorMessage) {
    if (rows == 0) {
        return setError(errorMessage, QString::fromUtf8("结果为空指针"));
    }
    rows->clear();
    if (!m_loaded || m_api == 0 || m_connection == 0) {
        return setError(errorMessage, QString::fromUtf8("连接未打开"));
    }
    const QByteArray sqlUtf8 = sql.toUtf8();
    const QVector<ArpDbParam> raw = rawParams(params);
    int rc = ARP_DB_ERR_QUERY;
    try {
        rc = m_api->query_params(m_api, m_connection, sqlUtf8.constData(), raw.constData(),
                                 raw.size(), collectRowsTyped, rows);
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
        rows->clear();
        return setError(errorMessage, QString::fromUtf8("查询失败: %1").arg(detail));
    }
    if (errorMessage != 0) {
        errorMessage->clear();
    }
    return true;
}

DbValue::DbValue()
    : kind(Null)
    , integer(0)
    , real(0.0) {
}

bool DbValue::isNull() const {
    return kind == Null;
}

bool DbValue::isText() const {
    return kind == Text;
}

bool DbValue::isBytes() const {
    return kind == Bytes;
}

bool DbValue::isInteger() const {
    return kind == Integer;
}

bool DbValue::isReal() const {
    return kind == Real;
}

bool DbValue::isNumber() const {
    return kind == Integer || kind == Real;
}

QString DbValue::text() const {
    switch (kind) {
    case Text:
        return QString::fromUtf8(data);
    case Integer:
        return QString::number(integer);
    case Real:
        return QString::number(real, 'g', 15);
    case Null:
    case Bytes:
    default:
        return QString();
    }
}

QByteArray DbValue::bytes() const {
    return kind == Bytes ? data : QByteArray();
}

bool DbValue::readInteger(qint64 *out) const {
    if (out == 0) {
        return false;
    }
    if (kind == Integer) {
        *out = integer;
        return true;
    }
    if (kind == Real) {
        if (!std::isfinite(real) || std::floor(real) != real || real < kMinInt64AsDouble
            || real >= kMaxInt64ExclusiveAsDouble) {
            return false;
        }
        *out = static_cast<qint64>(real);
        return true;
    }
    if (kind != Text) {
        return false;
    }
    const QByteArray trimmed = data.trimmed();
    bool ok = false;
    const qint64 number = trimmed.toLongLong(&ok);
    if (ok) {
        *out = number;
        return true;
    }
    /*
     * MySQL 把 NUMBER 映射成 DECIMAL(38,10)，整数读回来带全零小数（"1234567890123456789.0000000000"）。
     * 小数部分全是 0 时去掉小数按 64 位整数读，不经 double，超过 2^53 也不丢精度；含非零小数一律拒绝。
     */
    const int dot = trimmed.indexOf('.');
    if (dot > 0 && dot + 1 < trimmed.size()) {
        bool zeroFraction = true;
        for (int i = dot + 1; i < trimmed.size(); ++i) {
            if (trimmed.at(i) != '0') {
                zeroFraction = false;
                break;
            }
        }
        if (!zeroFraction) {
            return false;
        }
        const qint64 whole = trimmed.left(dot).toLongLong(&ok);
        if (ok) {
            *out = whole;
            return true;
        }
        return false;
    }
    const double kMaxExactIntInDouble = 9007199254740992.0; // 2^53
    const double parsed = trimmed.toDouble(&ok);
    if (ok && std::isfinite(parsed) && std::floor(parsed) == parsed
        && std::fabs(parsed) <= kMaxExactIntInDouble) {
        *out = static_cast<qint64>(parsed);
        return true;
    }
    return false;
}

qint64 DbValue::toInteger(qint64 fallback) const {
    qint64 number = fallback;
    return readInteger(&number) ? number : fallback;
}

bool DbValue::readReal(double *out) const {
    if (out == 0) {
        return false;
    }
    if (kind == Real) {
        if (!std::isfinite(real)) {
            return false;
        }
        *out = real;
        return true;
    }
    if (kind == Integer) {
        *out = static_cast<double>(integer);
        return true;
    }
    if (kind != Text) {
        return false;
    }
    bool ok = false;
    const double parsed = data.trimmed().toDouble(&ok);
    if (!ok || !std::isfinite(parsed)) {
        return false;
    }
    *out = parsed;
    return true;
}

double DbValue::toReal(double fallback) const {
    double number = fallback;
    return readReal(&number) ? number : fallback;
}

DbValue DbValue::nullValue() {
    return DbValue();
}

DbValue DbValue::textValue(const QString &value) {
    DbValue out;
    out.kind = Text;
    out.data = value.toUtf8();
    return out;
}

DbValue DbValue::bytesValue(const QByteArray &value) {
    DbValue out;
    out.kind = Bytes;
    out.data = value;
    return out;
}

DbValue DbValue::integerValue(qint64 value) {
    DbValue out;
    out.kind = Integer;
    out.integer = value;
    return out;
}

DbValue DbValue::realValue(double value) {
    DbValue out;
    out.kind = Real;
    out.real = value;
    return out;
}

DbParam::DbParam()
    : kind(Null)
    , integer(0)
    , real(0.0) {
}

DbParam DbParam::nullParam() {
    return DbParam();
}

DbParam DbParam::text(const QString &value) {
    DbParam out;
    out.kind = Text;
    out.data = value.toUtf8();
    return out;
}

DbParam DbParam::bytes(const QByteArray &value) {
    DbParam out;
    out.kind = Bytes;
    out.data = value;
    return out;
}

DbParam DbParam::integerParam(qint64 value) {
    DbParam out;
    out.kind = Integer;
    out.integer = value;
    return out;
}

DbParam DbParam::realParam(double value) {
    DbParam out;
    out.kind = Real;
    out.real = value;
    return out;
}

bool arp::db::Database::query(const QString &sql, ArpDbRowCallback callback, void *userData, QString *errorMessage) {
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

QString arp::db::Database::driver() const {
    return m_driver;
}

arp::db::SqlDialect arp::db::Database::dialect() const {
    return SqlDialect(m_driver);
}

QString arp::db::Database::libraryName() const {
    return m_libraryName;
}

QString arp::db::Database::libraryPath() const {
    return m_libraryPath;
}

QString arp::db::Database::host() const {
    return m_host;
}

int arp::db::Database::port() const {
    return m_port;
}

QString arp::db::Database::databaseName() const {
    return m_database;
}

QString arp::db::Database::user() const {
    return m_user;
}

QString arp::db::Database::passwordEnv() const {
    return m_passwordEnv;
}

} // namespace arp

static_assert(ARP_DB_API_VERSION == 4, "arp_db ABI version is 4");
