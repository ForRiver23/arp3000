// arp_rtdbmng：实时库宿主进程。
// 按实例名建共享段并常驻。收到退出信号、Windows 控制台关闭事件，
// 或 --run-for-ms 到时，就释放段并退出。段名由实例名派生为 arp3000.<实例名>.rtdb，
// 本程序不写死站名。
//
// 段是定长的，容量在建段时定（规则见 arp/rtdb/capacity_plan.h）：给了 --db-config 就数配置库
// RTANALOG、RTDIGITAL、RTPOWER 的行数，留 1.5 倍余量；没给或连不上时用够一般厂站的缺省值。
// 命令行显式给的容量项最后覆盖。用了多大容量、从哪来，在就绪行之前打出来。
//
// 给了 --db-config 时还每 --config-poll-ms（缺省 2 秒）查一次配置库的改库版本，变了就写进段头
// （arp/operate/config_watch.h）：各进程只看段头，段头变了才去库里查改了哪些表、重装用到的。

#include "arp/rtdb/capacity_plan.h"
#include "arp/rtdb/rtdb_mng.h"

#include "arp/core/build_info.h"
#include "arp/core/service_plugin_api.h"
#include "arp/core/stop_signal.h"
#include "arp/core/text.h"
#include "arp/db/database.h"
#include "arp/operate/config_watch.h"

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QStringList>
#include <QThread>

#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>

namespace {

const char kProgramName[] = "arp_rtdbmng";
const qlonglong kMaxCount = std::numeric_limits<int>::max();

// QCommandLineParser::showHelp 按本地编码写出，中文会乱码。这里自己按 UTF-8 写。
void printUtf8(FILE *stream, const QString &text)
{
    const QByteArray bytes = text.toUtf8();
    std::fwrite(bytes.constData(), 1, static_cast<std::size_t>(bytes.size()), stream);
}

// 停止标志。信号处理函数只能写 sig_atomic_t，所以只置位，释放由主循环做。
volatile std::sig_atomic_t g_stop = 0;

// 退出请求（arp/core/stop_signal.h）：信号、控制台关闭、注销、系统关机都走这里。
void requestStop()
{
    g_stop = 1;
}

// 运行参数。capacitySource 说明容量从哪来，打在启动输出里。
struct HostOptions {
    std::string instanceName;
    arp::rtdb::Capacity capacity;
    std::string capacitySource;
    QString dbConfig;
    QString fepBundle;
    qint64 bundleInitialVersion;
    bool dbAvailable;
    bool redundant;
    qlonglong configPollMs;
    qlonglong runForMs;

    HostOptions()
        : bundleInitialVersion(0)
        , dbAvailable(true)
        , redundant(false)
        , configPollMs(0)
        , runForMs(0)
    {
    }
};

// 点数上限的选项与队列深度的选项。点数上限先定，队列深度按最终的点数上限算，再被显式的覆盖。
struct CountOption {
    const char *name;
    int arp::rtdb::Capacity::*field;
};

const CountOption kPointOptions[] = {
    {"analog", &arp::rtdb::Capacity::analogPoints},
    {"digital", &arp::rtdb::Capacity::digitalPoints},
    {"power", &arp::rtdb::Capacity::powerPoints},
    {"auto-setpoint-slots", &arp::rtdb::Capacity::autoSetpointSlots},
};

const CountOption kQueueOptions[] = {
    {"yc-queue", &arp::rtdb::Capacity::ycQueue},
    {"yx-queue", &arp::rtdb::Capacity::yxQueue},
    {"soe-queue", &arp::rtdb::Capacity::soeQueue},
    {"command-queue", &arp::rtdb::Capacity::commandQueue},
    {"control-result-queue", &arp::rtdb::Capacity::controlResultQueue},
    {"control-down-queue", &arp::rtdb::Capacity::controlDownQueue},
    {"virtual-down-queue", &arp::rtdb::Capacity::virtualDownQueue},
    {"ack-queue", &arp::rtdb::Capacity::ackQueue},
    {"ym-queue", &arp::rtdb::Capacity::ymQueue},
    {"manual-queue", &arp::rtdb::Capacity::manualQueue},
};

void addHostOptions(QCommandLineParser *parser)
{
    parser->addOption(QCommandLineOption(
        QStringLiteral("instance"),
        QCoreApplication::translate("main", "实例名，只允许字母、数字、下划线和连字符，1 到 64 个字符"),
        QStringLiteral("name")));
    parser->addOption(QCommandLineOption(
        QStringLiteral("db-config"),
        QCoreApplication::translate("main",
                                    "配置库连接配置（ini），按库里的点数定容量；口令只从环境变量读"),
        QStringLiteral("ini")));
    parser->addOption(QCommandLineOption(
        QStringLiteral("fep-bundle"),
        QCoreApplication::translate("main",
                                    "前置压缩配置包（.arpfep），无数据库模式按包内容量定段并发布初始版本戳"),
        QStringLiteral("file")));
    const struct {
        const char *name;
        const char *help;
    } counts[] = {
        {"analog", QT_TRANSLATE_NOOP("main", "遥测点数上限，缺省按配置库点数的 1.5 倍，没有配置库时 20000")},
        {"digital", QT_TRANSLATE_NOOP("main", "遥信点数上限，缺省按配置库点数的 1.5 倍，没有配置库时 40000")},
        {"power", QT_TRANSLATE_NOOP("main", "遥脉点数上限，缺省按配置库点数的 1.5 倍，没有配置库时 5000")},
        {"auto-setpoint-slots", QT_TRANSLATE_NOOP("main", "自动遥调邮箱目标上限，缺省按设点类点数的 1.5 倍（下限 256），没有配置库时 1024")},
        {"yc-queue", QT_TRANSLATE_NOOP("main", "遥测队列深度，缺省等于遥测点数上限")},
        {"yx-queue", QT_TRANSLATE_NOOP("main", "遥信队列深度，缺省等于遥信点数上限")},
        {"soe-queue", QT_TRANSLATE_NOOP("main", "SOE 队列深度，缺省等于遥信点数上限")},
        {"ack-queue", QT_TRANSLATE_NOOP("main", "变位确认队列深度，缺省等于遥信点数上限")},
        {"ym-queue", QT_TRANSLATE_NOOP("main", "遥脉（累计量）队列深度，缺省等于遥脉点数上限")},
        {"command-queue", QT_TRANSLATE_NOOP("main", "命令队列深度，缺省 256")},
        {"control-result-queue", QT_TRANSLATE_NOOP("main", "遥控结果队列深度，缺省 256")},
        {"control-down-queue", QT_TRANSLATE_NOOP("main", "遥控下行队列深度，缺省 256")},
        {"virtual-down-queue", QT_TRANSLATE_NOOP("main", "虚装置下行队列深度，缺省 256")},
        {"manual-queue", QT_TRANSLATE_NOOP("main", "人工操作（置数、封锁）队列深度，缺省 64")},
    };
    for (const auto &count : counts) {
        parser->addOption(QCommandLineOption(QString::fromLatin1(count.name),
                                             QCoreApplication::translate("main", count.help),
                                             QStringLiteral("n")));
    }
    parser->addOption(QCommandLineOption(
        QStringLiteral("config-poll-ms"),
        QCoreApplication::translate("main", "查配置库改库版本的周期（毫秒），缺省 2000，0 不查"),
        QStringLiteral("ms"),
        QStringLiteral("2000")));
    parser->addOption(QCommandLineOption(
        QStringLiteral("run-for-ms"),
        QCoreApplication::translate("main", "运行指定毫秒后退出，0 表示直到收到退出信号"),
        QStringLiteral("ms"),
        QStringLiteral("0")));
    parser->addOption(QCommandLineOption(
        QStringLiteral("instance-auto"),
        QCoreApplication::translate("main", "自动生成唯一实例名（进程号加随机后缀），与 --instance 二选一")));
    parser->addOption(QCommandLineOption(
        QStringLiteral("redundant"),
        QCoreApplication::translate("main",
                                    "双机冗余模式：建段时立即在段头置双机保护标志，角色未定或租约过期按备机待命")));
}

// 进程号加随机后缀。同一台机器上多个 worktree 同时跑自检时不会撞名。
std::string makeAutoInstanceName()
{
    const quint32 suffix = QRandomGenerator::global()->generate();
    return QStringLiteral("rtdb_%1_%2")
        .arg(QCoreApplication::applicationPid())
        .arg(suffix, 8, 16, QLatin1Char('0'))
        .toStdString();
}

// 命令行给了这一项才读，没给时 out 不动。
bool readCount(const QCommandLineParser &parser, const char *name, int *out)
{
    if (!parser.isSet(QString::fromLatin1(name))) {
        return true;
    }
    bool ok = false;
    const qlonglong value = parser.value(QString::fromLatin1(name)).toLongLong(&ok);
    if (!ok || value < 0 || value > kMaxCount) {
        std::fprintf(stderr, "%s: --%s needs an integer in [0, %lld]\n",
                     kProgramName, name, kMaxCount);
        return false;
    }
    *out = static_cast<int>(value);
    return true;
}

bool parseHostOptions(const QCommandLineParser &parser, HostOptions *options)
{
    // QString::toStdString 按 UTF-8 转换。实例名只允许 ASCII，所以段名也是 ASCII。
    const bool autoName = parser.isSet(QStringLiteral("instance-auto"));
    const bool namedInstance = parser.isSet(QStringLiteral("instance"));
    if (autoName && namedInstance) {
        std::fprintf(stderr, "%s: --instance and --instance-auto are exclusive\n", kProgramName);
        return false;
    }
    options->instanceName = autoName
        ? makeAutoInstanceName()
        : parser.value(QStringLiteral("instance")).toStdString();
    if (!arp::rtdb::RtdbMng::validInstanceName(options->instanceName)) {
        std::fprintf(stderr,
                     "%s: --instance is required (or --instance-auto), 1 to 64 of [A-Za-z0-9_-]\n",
                     kProgramName);
        return false;
    }
    bool runOk = false;
    options->runForMs = parser.value(QStringLiteral("run-for-ms")).toLongLong(&runOk);
    if (!runOk || options->runForMs < 0) {
        std::fprintf(stderr, "%s: --run-for-ms needs an integer >= 0\n", kProgramName);
        return false;
    }
    bool pollOk = false;
    options->configPollMs = parser.value(QStringLiteral("config-poll-ms")).toLongLong(&pollOk);
    if (!pollOk || options->configPollMs < 0) {
        std::fprintf(stderr, "%s: --config-poll-ms needs an integer >= 0\n", kProgramName);
        return false;
    }
    options->dbConfig = parser.value(QStringLiteral("db-config"));
    options->fepBundle = parser.value(QStringLiteral("fep-bundle"));
    options->redundant = parser.isSet(QStringLiteral("redundant"));
    return true;
}

// 前置分离部署模式：直接从 .arpfep（8 字节魔数 ARPFEP1\0 + 32 字节 SHA-256 + zlib JSON）读取容量与初始版本，零数据库依赖。
bool readBundleCapacity(const QString &bundlePath, arp::rtdb::Capacity *capacityOut,
                        qint64 *dbVersionOut, QString *error)
{
    QFile file(bundlePath);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("cannot open fep bundle %1: %2").arg(bundlePath, file.errorString());
        return false;
    }
    const QByteArray raw = file.readAll();
    QByteArray jsonBytes;
    const char kMagic[8] = {'A', 'R', 'P', 'F', 'E', 'P', '1', '\0'};
    if (raw.size() >= 40 && std::memcmp(raw.constData(), kMagic, 8) == 0) {
        const QByteArray expectedSha = raw.mid(8, 32);
        jsonBytes = qUncompress(raw.mid(40));
        if (jsonBytes.isEmpty()) {
            *error = QStringLiteral("fep bundle decompression failed");
            return false;
        }
        if (QCryptographicHash::hash(jsonBytes, QCryptographicHash::Sha256) != expectedSha) {
            *error = QStringLiteral("fep bundle SHA-256 mismatch");
            return false;
        }
    } else if (raw.trimmed().startsWith('{')) {
        jsonBytes = raw;
    } else {
        *error = QStringLiteral("invalid fep bundle magic");
        return false;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(jsonBytes);
    if (!doc.isObject()) {
        *error = QStringLiteral("invalid fep bundle JSON");
        return false;
    }
    const QJsonObject root = doc.object();
    const QJsonObject cap = root.value(QStringLiteral("capacity")).toObject();
    if (cap.isEmpty()) {
        *error = QStringLiteral("fep bundle missing capacity section");
        return false;
    }
    arp::rtdb::Capacity c = arp::rtdb::defaultPointLimits();
    c.analogPoints = cap.value(QStringLiteral("analogPoints")).toInt(c.analogPoints);
    c.digitalPoints = cap.value(QStringLiteral("digitalPoints")).toInt(c.digitalPoints);
    c.powerPoints = cap.value(QStringLiteral("powerPoints")).toInt(c.powerPoints);
    c.autoSetpointSlots = cap.value(QStringLiteral("autoSetpointSlots")).toInt(c.autoSetpointSlots);
    arp::rtdb::setQueueDepths(&c);
    c.ycQueue = cap.value(QStringLiteral("ycQueue")).toInt(c.ycQueue);
    c.yxQueue = cap.value(QStringLiteral("yxQueue")).toInt(c.yxQueue);
    c.soeQueue = cap.value(QStringLiteral("soeQueue")).toInt(c.soeQueue);
    c.commandQueue = cap.value(QStringLiteral("commandQueue")).toInt(c.commandQueue);
    c.controlResultQueue = cap.value(QStringLiteral("controlResultQueue")).toInt(c.controlResultQueue);
    c.controlDownQueue = cap.value(QStringLiteral("controlDownQueue")).toInt(c.controlDownQueue);
    c.ackQueue = cap.value(QStringLiteral("ackQueue")).toInt(c.ackQueue);
    c.ymQueue = cap.value(QStringLiteral("ymQueue")).toInt(c.ymQueue);
    c.manualQueue = cap.value(QStringLiteral("manualQueue")).toInt(c.manualQueue);
    c.virtualDownQueue = cap.value(QStringLiteral("virtualDownQueue")).toInt(c.virtualDownQueue);
    *capacityOut = c;
    const QJsonObject meta = root.value(QStringLiteral("meta")).toObject();
    const QJsonValue verVal = meta.value(QStringLiteral("dbConfigVersion"));
    if (dbVersionOut != nullptr) {
        *dbVersionOut = verVal.isString() ? verVal.toString().toLongLong()
                                          : static_cast<qint64>(verVal.toDouble(0.0));
    }
    return true;
}

// 数配置库三张实时点表的行数。连库只走 arp_db，口令只从 ini 的 password_env 指向的环境变量读。
bool countConfiguredPoints(const QString &iniPath, arp::rtdb::PointCounts *counts, QString *error)
{
    arp::db::Database db;
    if (!db.loadFromIni(iniPath, error) || !db.open(error)) {
        return false;
    }
    const char *tables[] = {"RTANALOG", "RTDIGITAL", "RTPOWER"};
    std::int64_t *targets[] = {&counts->analog, &counts->digital, &counts->power};
    for (int i = 0; i < 3; ++i) {
        const QString table = QString::fromLatin1(tables[i]);
        QList<arp::DbRow> rows;
        if (!db.queryRows(QStringLiteral("SELECT COUNT(*) FROM %1")
                              .arg(arp::db::SqlDialect::quote(table)),
                          QList<arp::DbParam>(), &rows, error)) {
            return false;
        }
        qint64 count = 0;
        const bool ok =
            rows.size() == 1 && !rows.at(0).isEmpty() && rows.at(0).at(0).readInteger(&count);
        if (!ok || count < 0) {
            *error = QStringLiteral("unexpected row count from %1").arg(table);
            return false;
        }
        *targets[i] = count;
    }
    // 布局 18：估算自动遥调邮箱目标数（RTCONTROL 设点类 + ARPSET）；老库或空库查不到时不阻断启动。
    std::int64_t autoCount = 0;
    {
        QList<arp::DbRow> rows;
        QString ignored;
        if (db.queryRows(
                QStringLiteral("SELECT COUNT(*) FROM %1 WHERE %2 IN (3, 4, 5, 6)")
                    .arg(arp::db::SqlDialect::quote(QStringLiteral("RTCONTROL")),
                         arp::db::SqlDialect::quote(QStringLiteral("CONTROLTYPE"))),
                QList<arp::DbParam>(), &rows, &ignored)
            && rows.size() == 1 && !rows.at(0).isEmpty()) {
            qint64 n = 0;
            if (rows.at(0).at(0).readInteger(&n) && n > 0) {
                autoCount += n;
            }
        }
        rows.clear();
        if (db.queryRows(QStringLiteral("SELECT COUNT(*) FROM %1")
                             .arg(arp::db::SqlDialect::quote(QStringLiteral("ARPSET"))),
                         QList<arp::DbParam>(), &rows, &ignored)
            && rows.size() == 1 && !rows.at(0).isEmpty()) {
            qint64 n = 0;
            if (rows.at(0).at(0).readInteger(&n) && n > 0) {
                autoCount += n;
            }
        }
    }
    counts->autoSetpoints = autoCount;
    return true;
}

// 定段的容量：点数上限按配置库（或缺省）定，显式的点数选项覆盖；队列深度按最终的点数上限算，
// 显式的队列选项覆盖。配置库连不上不算错，用缺省值并在标准错误说明原因。
bool planHostCapacity(const QCommandLineParser &parser, HostOptions *options)
{
    arp::rtdb::Capacity capacity = arp::rtdb::defaultPointLimits();
    const QString dbConfig = parser.value(QStringLiteral("db-config"));
    const QString fepBundle = parser.value(QStringLiteral("fep-bundle"));
    bool fromBundle = false;
    options->dbAvailable = !dbConfig.isEmpty();
    if (!fepBundle.isEmpty()) {
        options->dbAvailable = false;
        QString error;
        if (readBundleCapacity(fepBundle, &capacity, &options->bundleInitialVersion, &error)) {
            fromBundle = true;
            options->capacitySource = "source=fep-bundle";
        } else {
            const QByteArray text = error.toUtf8();
            std::fprintf(stderr,
                         "%s: cannot read capacity from fep bundle, using default capacity: %s\n",
                         kProgramName, text.constData());
            options->capacitySource = "source=default reason=fep-bundle-unavailable";
        }
    } else if (dbConfig.isEmpty()) {
        options->capacitySource = "source=default reason=no-db-config";
    } else {
        arp::rtdb::PointCounts counts;
        QString error;
        if (countConfiguredPoints(dbConfig, &counts, &error)) {
            capacity = arp::rtdb::pointLimitsFor(counts);
            options->capacitySource = "source=configuration RTANALOG="
                + std::to_string(static_cast<long long>(counts.analog)) + " RTDIGITAL="
                + std::to_string(static_cast<long long>(counts.digital)) + " RTPOWER="
                + std::to_string(static_cast<long long>(counts.power));
        } else {
            options->dbAvailable = false;
            const QByteArray text = error.toUtf8();
            std::fprintf(stderr,
                         "%s: cannot count points in the configuration database, "
                         "using the default capacity: %s\n",
                         kProgramName, text.constData());
            options->capacitySource = "source=default reason=db-unavailable";
        }
    }
    std::string overrides;
    bool pointOverridden = false;
    for (const CountOption &option : kPointOptions) {
        if (!readCount(parser, option.name, &(capacity.*option.field))) {
            return false;
        }
        if (parser.isSet(QString::fromLatin1(option.name))) {
            pointOverridden = true;
            overrides += overrides.empty() ? option.name : std::string(",") + option.name;
        }
    }
    if (!fromBundle || pointOverridden) {
        arp::rtdb::setQueueDepths(&capacity);
    }
    for (const CountOption &option : kQueueOptions) {
        if (!readCount(parser, option.name, &(capacity.*option.field))) {
            return false;
        }
        if (parser.isSet(QString::fromLatin1(option.name))) {
            overrides += overrides.empty() ? option.name : std::string(",") + option.name;
        }
    }
    if (!overrides.empty()) {
        options->capacitySource += " command-line=" + overrides;
    }
    options->capacity = capacity;
    return true;
}

// 建段失败的原因，给运维看得懂的一句。
const char *createFailureText(arp::rtdb::WriteStatus status)
{
    switch (status) {
    case arp::rtdb::kBadArgument:
        return "capacity too large for one shared segment (2 GB at most) or bad instance name";
    case arp::rtdb::kNoMemory:
        return "not enough memory for the shared segment";
    case arp::rtdb::kSystemError:
        return "shared memory system call failed";
    case arp::rtdb::kBadLayout:
        return "a segment of another layout version is still in use by running processes: "
               "stop all arp processes before starting this version";
    case arp::rtdb::kAlreadyOpen:
        return "a segment of the same name is in use and cannot be taken over";
    default:
        return "shared segment not created";
    }
}

// 定时查配置库的改库版本，写进段头。库连不上、查不出时下一轮再试，不影响实时库；
// 出错只在开始和恢复时各打一行，免得库长时间不通时刷屏。
class ConfigVersionPoller {
public:
    explicit ConfigVersionPoller(const QString &iniPath)
        : m_iniPath(iniPath)
        , m_loaded(false)
        , m_failing(false)
        , m_hasPublished(false)
        , m_published(0)
    {
    }

    void poll(arp::rtdb::RtdbMng *realtime)
    {
        QString error;
        if (!m_loaded) {
            if (!m_db.loadFromIni(m_iniPath, &error)) {
                fail(error);
                return;
            }
            m_loaded = true;
        }
        if (!m_db.isOpen() && !m_db.open(&error)) {
            fail(error);
            return;
        }
        qint64 version = 0;
        if (!arp::operate::readConfigVersion(&m_db, &version, &error)) {
            m_db.close();
            fail(error);
            return;
        }
        if (m_failing) {
            m_failing = false;
            std::printf("%s: configuration version readable again\n", kProgramName);
        }
        if (realtime->publishConfigVersion(version) == arp::rtdb::kOk
            && (!m_hasPublished || version != m_published)) {
            m_hasPublished = true;
            m_published = version;
            const arp::rtdb::ConfigStamp stamp = realtime->configStamp();
            std::printf("%s config version=%lld generation=%u\n", kProgramName,
                        static_cast<long long>(stamp.version),
                        static_cast<unsigned int>(stamp.generation));
        }
        std::fflush(stdout);
    }

private:
    void fail(const QString &error)
    {
        if (!m_failing) {
            m_failing = true;
            const QByteArray text = error.toUtf8();
            std::fprintf(stderr, "%s: cannot read the configuration version, will retry: %s\n",
                         kProgramName, text.constData());
        }
    }

    QString m_iniPath;
    arp::db::Database m_db;
    bool m_loaded;
    bool m_failing;
    bool m_hasPublished;
    qint64 m_published;
};

// 建段、常驻、释放。返回进程退出码。
int runHost(const HostOptions &options)
{
    // 容量先打出来：建段失败时也看得到要的是多大。
    std::printf("%s capacity %s\n%s capacity %s\n", kProgramName, options.capacitySource.c_str(),
                kProgramName, arp::rtdb::capacityText(options.capacity).c_str());
    std::fflush(stdout);
    arp::rtdb::RtdbMng &db = arp::rtdb::RtdbMng::instance();
    const arp::rtdb::WriteStatus status =
        db.createShared(options.instanceName, options.capacity);
    if (status != arp::rtdb::kOk) {
        std::fprintf(stderr, "%s: create failed instance=%s status=%d: %s\n", kProgramName,
                     options.instanceName.c_str(), static_cast<int>(status),
                     createFailureText(status));
        return 1;
    }

    if (options.redundant) {
        db.setRedundantMode(true);
    }
    if (db.adoptedSegment()) {
        // 宿主重启而前置、scada 等还附着着：接着用原来的段，断面和队列不动；容量是原来的。
        const arp::rtdb::Capacity actual = db.capacity();
        std::printf("%s adopted the existing segment still in use, capacity %s\n", kProgramName,
                    arp::rtdb::capacityText(actual).c_str());
        std::fflush(stdout);
        const bool smaller = actual.analogPoints < options.capacity.analogPoints
            || actual.digitalPoints < options.capacity.digitalPoints
            || actual.powerPoints < options.capacity.powerPoints
            || actual.autoSetpointSlots < options.capacity.autoSetpointSlots
            || actual.ycQueue < options.capacity.ycQueue
            || actual.yxQueue < options.capacity.yxQueue
            || actual.soeQueue < options.capacity.soeQueue
            || actual.ymQueue < options.capacity.ymQueue
            || actual.commandQueue < options.capacity.commandQueue
            || actual.virtualDownQueue < options.capacity.virtualDownQueue;
        if (smaller) {
            std::fprintf(stderr,
                         "%s: warning: adopted existing segment capacity (%s) is smaller than "
                         "requested (%s); stop all attached processes to rebuild with larger "
                         "capacity\n",
                         kProgramName, arp::rtdb::capacityText(actual).c_str(),
                         arp::rtdb::capacityText(options.capacity).c_str());
        }
    }
    arp::core::installStopHandler(&requestStop);
    // 就绪之前先发布一次配置版本：随后启动的进程装配置时段头里已经有版本。
    // 启动定容量阶段若已确认库连不上，跳过这次同步重试，免得在 ARP_READY 之前重复等一次连库超时。
    const bool watchConfig = !options.dbConfig.isEmpty() && options.configPollMs > 0;
    ConfigVersionPoller poller(options.dbConfig);
    if (watchConfig && options.dbAvailable) {
        poller.poll(&db);
    } else if (!options.fepBundle.isEmpty()) {
        db.publishConfigVersion(options.bundleInitialVersion);
    }
    // 实际实例名打在就绪行之前，自检和脚本据此找到段。ARP_READY 是启动器约定的就绪行。
    std::printf("%s instance=%s bytes=%u\nARP_READY\n", kProgramName,
                options.instanceName.c_str(), static_cast<unsigned int>(db.sharedBytes()));
    std::fflush(stdout);

    QElapsedTimer clock;
    clock.start();
    qint64 nextPollMs = options.configPollMs;
    while (!g_stop) {
        if (options.runForMs > 0 && clock.elapsed() >= options.runForMs) {
            break;
        }
        if (watchConfig && clock.elapsed() >= nextPollMs) {
            poller.poll(&db);
            nextPollMs = clock.elapsed() + options.configPollMs;
        }
        QCoreApplication::processEvents();
        QThread::msleep(20);
    }

    db.close();
    std::printf("%s released instance=%s\n", kProgramName, options.instanceName.c_str());
    std::fflush(stdout);
    return 0;
}

} // namespace

extern "C" ARP_SERVICE_PLUGIN_EXPORT int arp_service_run(int argc, char *argv[])
{
    arp::core::setupConsoleUtf8();
    QStringList rawArgs;
    for (int i = 0; i < argc; ++i) {
        rawArgs.append(QString::fromUtf8(argv[i] != nullptr ? argv[i] : ""));
    }
    int qtArgc = argc;
    QCoreApplication app(qtArgc, argv);
    QCoreApplication::setApplicationName(QString::fromLatin1(kProgramName));

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QCoreApplication::translate("main", "arp3000 实时库宿主进程：建共享段并常驻。"));
    parser.addHelpOption();
    // -v、--version：版本、提交号和编译时间（arp/core/build_info.h），不用 Qt 自带的版本输出。
    parser.addOption(QCommandLineOption(
        QStringList() << QStringLiteral("v") << QStringLiteral("version"),
        QCoreApplication::translate("main", "显示版本、提交号和编译时间并退出")));
    addHostOptions(&parser);
    if (!parser.parse(rawArgs)) {
        const QByteArray text = parser.errorText().toUtf8();
        std::fprintf(stderr, "%s: %s\n", kProgramName, text.constData());
        return 2;
    }
    if (parser.isSet(QStringLiteral("help"))) {
        printUtf8(stdout, parser.helpText());
        return 0;
    }
    if (parser.isSet(QStringLiteral("version"))) {
        printUtf8(stdout, QString::fromStdString(arp::core::versionText(kProgramName)));
        return 0;
    }

    HostOptions options;
    if (!parseHostOptions(parser, &options) || !planHostCapacity(parser, &options)) {
        return 2;
    }
    return runHost(options);
}
