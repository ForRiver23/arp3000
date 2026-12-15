#include "scada_process.h"

#include "scada_config_source.h"

#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/manual_overrides.h"
#include "arp/scada/quality.h"
#include "arp/scada/records.h"
#include "arp/scada/runtime.h"
#include "arp/wf/wf_convention.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>
#include <QSaveFile>
#include <QSet>
#include <QStringList>
#include <QThread>

#include <algorithm>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <string>
#include <vector>

namespace arp {
namespace scada {
namespace {

const int kStartupTimeoutMs = 30000;
const qint64 kReconnectIntervalMs = 1000;
// 遥测、遥信队列每批出队的条数。一批的回写在一次加锁里做完，持锁几十微秒，
// 不超过实时库抢锁时先重试的 50 微秒。
const int kPumpBatch = 256;

// 只有现场值变了时，人工点的本机记录最多隔这么久重写一次。
const qint64 kManualSaveMs = 5000;
// 持续风暴与断库期间落地文件的节流重写间隔（毫秒）：首次断库与退出时立即落盘，持续积压期间每 500ms 同步一次。
const qint64 kOutageSpoolIntervalMs = 500;
// 常规单 tick 最多提交的事件批次数（每批 256 条），防止大风暴时单 tick 同步写库拖死 20ms 主循环；退出收尾不限。
const int kMaxFlushBatchesPerTick = 4;
// 高频遥设在线挂牌缓存单调 TTL（毫秒）：避免遥设高频下发每拍两次全表 SQL；配置变更与开关遥控不受此限。
const qint64 kSignCacheTtlMs = 250;
// 调度同通道同目标同值遥设去重窗（毫秒）：60 秒内重复直控设点仍正常转发并回执，但不重复灌水 HTOPERATIONLOG。
const qint64 kDispatchDedupWindowMs = 60000;
const double kDispatchDedupEps = 1e-6;
const int kDispatchDedupPruneLimit = 4096;
const int kMaxOperMsgBytes = 300;

QString truncateOperUtf8(const QString &text, int maxBytes)
{
    if (maxBytes <= 0 || text.isEmpty()) {
        return QString();
    }
    const QByteArray utf8 = text.toUtf8();
    if (utf8.size() <= maxBytes) {
        return text;
    }
    int cut = maxBytes;
    while (cut > 0 && (static_cast<unsigned char>(utf8.at(cut)) & 0xC0u) == 0x80u) {
        --cut;
    }
    return QString::fromUtf8(utf8.constData(), cut);
}

QByteArray rawFrameOf(const std::uint8_t *buf, std::uint16_t len, std::size_t cap)
{
    const std::size_t n = std::min<std::size_t>(len, cap);
    if (buf == nullptr || n == 0) {
        return QByteArray();
    }
    return QByteArray(reinterpret_cast<const char *>(buf), static_cast<int>(n));
}

// 将前置随遥控回执带回的装置对端地址与收发原始帧摘要拼入 HTOPERATIONLOG.OPERATIONMSG（不超过 300 字节）。
void appendDeviceFrameTrace(HtOperationLog *log, const rtdb::ControlResult &result)
{
    if (log == nullptr) {
        return;
    }
    const QString devicePeer = QString::fromUtf8(
        rtdb::utf8Field(result.peerEndpoint, sizeof(result.peerEndpoint)).c_str());
    const QByteArray tx = rawFrameOf(result.txFrame, result.txFrameLen, sizeof(result.txFrame));
    const QByteArray rx = rawFrameOf(result.rxFrame, result.rxFrameLen, sizeof(result.rxFrame));
    log->txFrame = tx;
    log->rxFrame = rx;
    if (log->peerEndpoint.isEmpty() && !devicePeer.isEmpty()) {
        log->peerEndpoint = devicePeer;
    }
    if (devicePeer.isEmpty() && tx.isEmpty() && rx.isEmpty()) {
        return;
    }
    QStringList parts;
    if (!devicePeer.isEmpty()) {
        parts.append(QCoreApplication::translate("ScadaProcess", "设备=%1").arg(devicePeer));
    }
    if (log->requestId != 0) {
        parts.append(QStringLiteral("req=%1").arg(log->requestId));
    }
    if (!tx.isEmpty()) {
        parts.append(QStringLiteral("TX=%1").arg(QString::fromLatin1(tx.toHex().toUpper())));
    }
    if (!rx.isEmpty()) {
        parts.append(QStringLiteral("RX=%1").arg(QString::fromLatin1(rx.toHex().toUpper())));
    }
    const QString trace = parts.join(QLatin1Char(' '));
    if (!trace.isEmpty()) {
        if (log->OPERATIONMSG.isEmpty()) {
            log->OPERATIONMSG = trace;
        } else {
            log->OPERATIONMSG += QCoreApplication::translate("ScadaProcess", "；") + trace;
        }
        log->OPERATIONMSG = truncateOperUtf8(log->OPERATIONMSG, kMaxOperMsgBytes);
    }
}

// 实时库与运行库的人工取值各有一份定义（运行库不依赖实时库），这里核对一致。
static_assert(static_cast<int>(rtdb::ManualPointAnalog) == static_cast<int>(manual_point::Analog)
                  && static_cast<int>(rtdb::ManualPointDigital)
                         == static_cast<int>(manual_point::Digital)
                  && static_cast<int>(rtdb::ManualPointPower) == static_cast<int>(manual_point::Power),
              "manual point types differ between rtdb and scada");
static_assert(static_cast<int>(rtdb::ManualActionSet) == static_cast<int>(manual_action::Set)
                  && static_cast<int>(rtdb::ManualActionCancel)
                         == static_cast<int>(manual_action::Cancel)
                  && static_cast<int>(rtdb::ManualActionBlock) == static_cast<int>(manual_action::Block)
                  && static_cast<int>(rtdb::ManualActionUnblock)
                         == static_cast<int>(manual_action::Unblock),
              "manual actions differ between rtdb and scada");
static_assert(static_cast<int>(rtdb::ManualStateNone) == static_cast<int>(manual_state::None)
                  && static_cast<int>(rtdb::ManualStateSet) == static_cast<int>(manual_state::Set)
                  && static_cast<int>(rtdb::ManualStateBlocked)
                         == static_cast<int>(manual_state::Blocked),
              "manual states differ between rtdb and scada");

static_assert(static_cast<int>(rtdb::WfResultUnchecked) == static_cast<int>(wf_result::Unchecked)
                  && static_cast<int>(rtdb::WfResultPassed) == static_cast<int>(wf_result::Passed)
                  && static_cast<int>(rtdb::WfResultRejected) == static_cast<int>(wf_result::Rejected)
                  && static_cast<int>(rtdb::WfResultUnavailable)
                         == static_cast<int>(wf_result::Unavailable),
              "five-prevention results differ between rtdb and scada");

static_assert(static_cast<int>(rtdb::CommandSourceUnknown) == static_cast<int>(command_source::Unknown)
                  && static_cast<int>(rtdb::CommandSourceLocalHmi)
                         == static_cast<int>(command_source::LocalHmi)
                  && static_cast<int>(rtdb::CommandSourceTicket) == static_cast<int>(command_source::Ticket)
                  && static_cast<int>(rtdb::CommandSourceDispatch)
                         == static_cast<int>(command_source::Dispatch)
                  && static_cast<int>(rtdb::CommandSourceAuto)
                         == static_cast<int>(command_source::Auto)
                  && static_cast<int>(rtdb::CommandSourceMaintDebug)
                         == static_cast<int>(command_source::MaintDebug),
              "command sources differ between rtdb and scada");

static_assert(static_cast<int>(rtdb::SetpointTargetControl) == static_cast<int>(control_target::Control)
                  && static_cast<int>(rtdb::SetpointTargetArpSet)
                         == static_cast<int>(control_target::ArpSet),
              "control target kinds differ between rtdb and scada");

static_assert(static_cast<qint64>(sign_ban_type::None) == wf::kSignBanNone
                  && static_cast<qint64>(sign_ban_type::Close) == wf::kSignBanClose
                  && static_cast<qint64>(sign_ban_type::Open) == wf::kSignBanOpen
                  && static_cast<qint64>(sign_ban_type::All) == wf::kSignBanAll
                  && static_cast<qint64>(sign_ban_object::Equip) == wf::kSignBanObjectEquip
                  && static_cast<qint64>(sign_ban_object::Bay) == wf::kSignBanObjectBay
                  && static_cast<qint64>(sign_ban_object::Site) == wf::kSignBanObjectSite,
              "safety sign ban conventions differ between wf and scada");

// 写进库的文字（HTOPERATIONLOG、事件名）。
QString processText(const char *source)
{
    return QCoreApplication::translate("ScadaProcess", source);
}

// 置数产生的告警在事件名前加置数标记「【置数】」（全角方括号，与人机分道约定），人机据此区分。
void markManual(ScadaEvents *events)
{
    const QString mark = processText("【置数】");
    for (HtCosLog &row : events->cos) {
        row.YXNAME = mark + row.YXNAME;
    }
    for (HtSoeLog &row : events->soe) {
        row.YXNAME = mark + row.YXNAME;
    }
    for (HtBreakLimitLog &row : events->limits) {
        row.SIGNALNAME = mark + row.SIGNALNAME;
    }
}

ManualImage manualImage(double value, qint64 status, qint64 timeMs)
{
    ManualImage image;
    image.present = true;
    image.value = value;
    image.status = status;
    image.timeMs = timeMs;
    return image;
}

// 停止标志。信号处理函数只能写 sig_atomic_t，主循环看到后收尾退出。
volatile std::sig_atomic_t g_stopRequested = 0;

// HTLOCALID 的一行：COSID、SOEID、OVERLIMITID、OPERATIONID。
struct LocalIdRow {
    qint64 values[4];
    int rows;
};

int onLocalIdRow(void *user, int columns, const char *const *names, const char *const *values)
{
    (void)names;
    LocalIdRow *row = static_cast<LocalIdRow *>(user);
    if (columns < 4 || values == nullptr) {
        return 0;
    }
    for (int i = 0; i < 4; ++i) {
        row->values[i] = values[i] == nullptr
                             ? 0
                             : arp::DbValue::textValue(QString::fromUtf8(values[i])).toInteger();
    }
    row->rows += 1;
    return 0;
}

int onMaxLocalId(void *user, int columns, const char *const *names, const char *const *values)
{
    (void)names;
    qint64 *out = static_cast<qint64 *>(user);
    if (columns >= 1 && values != nullptr && values[0] != nullptr) {
        *out = arp::DbValue::textValue(QString::fromUtf8(values[0])).toInteger();
    }
    return 0;
}

// 标准错误输出用的 UTF-8 字节串。
std::string utf8(const QString &text)
{
    return std::string(text.toUtf8().constData());
}

bool maxSequence(arp::db::Database *db, const char *table, qint64 *out, QString *error)
{
    const QString sql = QStringLiteral("SELECT MAX(\"LOCALID\") FROM \"%1\"")
                            .arg(QString::fromLatin1(table));
    return db->query(sql, onMaxLocalId, out, error);
}

arp::db::DatabaseConfig databaseConfigOf(const arp::db::Database &db)
{
    arp::db::DatabaseConfig config;
    config.driver = db.driver();
    config.library = db.libraryPath();
    config.host = db.host();
    config.port = db.port();
    config.database = db.databaseName();
    config.user = db.user();
    config.passwordEnv = db.passwordEnv();
    return config;
}

// 后台全量重装工作线程：在独立数据库连接上读取全量配置快照与五防规则提示，主线程不阻塞。
class ScadaReloadThread : public QThread {
public:
    ScadaReloadThread(const arp::db::DatabaseConfig &config, const QString &why,
                      quint32 targetGeneration, qint64 targetVersion)
        : m_config(config)
        , m_why(why)
        , m_targetGeneration(targetGeneration)
        , m_targetVersion(targetVersion)
        , m_loadedVersion(targetVersion)
        , m_finished(false)
        , m_ok(false)
        , m_wfHintOk(false)
        , m_conditionOk(false)
    {
    }

    bool isDone() const
    {
        QMutexLocker locker(&m_mutex);
        return m_finished;
    }

    bool takeResult(ScadaConfigSnapshot *snapshot, std::unique_ptr<WfRuleHint> *wfHint,
                    bool *wfHintOk, QString *wfHintError,
                    std::unique_ptr<ControlConditionChecker> *conditionChecker,
                    bool *conditionOk, QString *conditionError, QString *why,
                    quint32 *loadedGeneration, qint64 *loadedVersion, QString *error)
    {
        QMutexLocker locker(&m_mutex);
        if (!m_finished) {
            return false;
        }
        *why = m_why;
        *wfHintOk = m_wfHintOk;
        *wfHintError = m_wfHintError;
        *conditionOk = m_conditionOk;
        *conditionError = m_conditionError;
        *loadedGeneration = m_targetGeneration;
        *loadedVersion = m_loadedVersion;
        *error = m_error;
        if (m_ok) {
            *snapshot = m_snapshot;
            *wfHint = std::move(m_wfHint);
            *conditionChecker = std::move(m_conditionChecker);
        }
        return m_ok;
    }

protected:
    void run() override
    {
        arp::db::Database workerDb;
        QString err;
        ScadaConfigSnapshot snap;
        std::unique_ptr<WfRuleHint> hint;
        bool hintOk = false;
        QString hintErr;
        std::unique_ptr<ControlConditionChecker> cond;
        bool condOk = false;
        QString condErr;
        qint64 loadedVer = m_targetVersion;
        bool ok = workerDb.loadFromConfig(m_config, QString(), &err) && workerDb.open(&err);
        if (ok) {
            qint64 dbVer = m_targetVersion;
            QString verErr;
            if (arp::operate::readConfigVersion(&workerDb, &dbVer, &verErr)
                && dbVer >= m_targetVersion) {
                loadedVer = dbVer;
            }
            ok = ScadaConfigSource::loadSnapshot(&workerDb, &snap, &err);
        }
        if (ok) {
            hint.reset(new WfRuleHint());
            hintOk = hint->load(&workerDb, &hintErr);
            if (!hintOk) {
                hint.reset();
            }
            cond.reset(new ControlConditionChecker());
            condOk = cond->load(&workerDb, &condErr);
            if (!condOk) {
                cond.reset();
            }
        }
        workerDb.close();

        QMutexLocker locker(&m_mutex);
        m_ok = ok;
        m_error = err;
        m_loadedVersion = loadedVer;
        m_wfHintOk = hintOk;
        m_wfHintError = hintErr;
        m_conditionOk = condOk;
        m_conditionError = condErr;
        if (ok) {
            m_snapshot = snap;
            m_wfHint = std::move(hint);
            m_conditionChecker = std::move(cond);
        }
        m_finished = true;
    }

private:
    arp::db::DatabaseConfig m_config;
    QString m_why;
    quint32 m_targetGeneration;
    qint64 m_targetVersion;
    qint64 m_loadedVersion;
    mutable QMutex m_mutex;
    bool m_finished;
    bool m_ok;
    QString m_error;
    ScadaConfigSnapshot m_snapshot;
    std::unique_ptr<WfRuleHint> m_wfHint;
    bool m_wfHintOk;
    QString m_wfHintError;
    std::unique_ptr<ControlConditionChecker> m_conditionChecker;
    bool m_conditionOk;
    QString m_conditionError;
};

const qint64 kReloadRetryMs = 1000;

}  // namespace

struct ScadaProcess::AsyncReloadState {
    std::unique_ptr<ScadaReloadThread> worker;
    QElapsedTimer retryBackoff;
};

struct DedupKey {
    qint64 sourceChannel;
    qint64 targetKind;
    qint64 signalId;

    bool operator==(const DedupKey &other) const
    {
        return sourceChannel == other.sourceChannel && targetKind == other.targetKind
               && signalId == other.signalId;
    }
};

inline uint qHash(const DedupKey &k, uint seed = 0)
{
    return ::qHash(k.signalId, seed) ^ (::qHash(k.targetKind, seed) * 2654435761u)
           ^ (::qHash(k.sourceChannel, seed) * 40503u);
}

struct ActiveTargetKey {
    qint64 targetKind;
    qint64 signalId;

    bool operator==(const ActiveTargetKey &other) const
    {
        return targetKind == other.targetKind && signalId == other.signalId;
    }
};

inline uint qHash(const ActiveTargetKey &k, uint seed = 0)
{
    return ::qHash(k.signalId, seed) ^ (::qHash(k.targetKind, seed) * 2654435761u);
}

struct ScadaProcess::DispatchDedup {
    struct Entry {
        double value = 0.0;
        qint64 lastLoggedMonoMs = 0;
    };

    QHash<DedupKey, Entry> recent;
    QSet<ActiveTargetKey> suppressedConfirm;

    bool shouldSuppressDirectLog(qint64 sourceChannel, qint64 targetKind, qint64 signalId,
                                 double value, qint64 monoNowMs)
    {
        const DedupKey key = {sourceChannel, targetKind, signalId};
        const ActiveTargetKey activeKey = {targetKind, signalId};
        const auto it = recent.find(key);
        if (it != recent.end() && std::fabs(it.value().value - value) <= kDispatchDedupEps
            && (monoNowMs - it.value().lastLoggedMonoMs) < kDispatchDedupWindowMs) {
            suppressedConfirm.insert(activeKey);
            return true;
        }
        if (recent.size() >= kDispatchDedupPruneLimit) {
            for (auto p = recent.begin(); p != recent.end();) {
                if ((monoNowMs - p.value().lastLoggedMonoMs) >= kDispatchDedupWindowMs) {
                    p = recent.erase(p);
                } else {
                    ++p;
                }
            }
        }
        Entry entry;
        entry.value = value;
        entry.lastLoggedMonoMs = monoNowMs;
        recent.insert(key, entry);
        suppressedConfirm.remove(activeKey);
        return false;
    }

    bool consumeSuppressConfirm(qint64 targetKind, qint64 signalId)
    {
        const ActiveTargetKey activeKey = {targetKind, signalId};
        return suppressedConfirm.remove(activeKey);
    }

    void clearPendingConfirm(qint64 targetKind, qint64 signalId)
    {
        const ActiveTargetKey activeKey = {targetKind, signalId};
        suppressedConfirm.remove(activeKey);
    }

    void clear()
    {
        recent.clear();
        suppressedConfirm.clear();
    }
};

void ScadaProcess::requestStop()
{
    g_stopRequested = 1;
}

ScadaProcess::ScadaProcess(const ScadaOptions &options)
    : m_options(options)
    , m_db()
    , m_runtime()
    , m_store()
    , m_seqCos(0)
    , m_seqSoe(0)
    , m_seqLimit(0)
    , m_seqOper(0)
    , m_seqSavedCos(0)
    , m_seqSavedSoe(0)
    , m_seqSavedLimit(0)
    , m_seqSavedOper(0)
    , m_dbMaxCos(0)
    , m_dbMaxSoe(0)
    , m_dbMaxLimit(0)
    , m_dbMaxOper(0)
    , m_lastRetryMs(0)
    , m_dbOk(true)
    , m_spoolDirty(false)
    , m_spoolFilePresent(false)
    , m_lastSpoolWriteMs(0)
    , m_manualDirty(false)
    , m_manualSavedMs(0)
    , m_nodeRole(-1)
    , m_lastOverflowGen(0)
    , m_capacityWarning(&rtdb::RtdbMng::instance())
    , m_configWatch(ScadaConfigSource::tables())
    , m_asyncReload(new AsyncReloadState())
    , m_monoClock()
    , m_signCacheMs(0)
    , m_signCacheValid(false)
    , m_signFingerprintValid(false)
    , m_signFingerprint(0)
    , m_dispatchDedup(new DispatchDedup())
{
    m_monoClock.start();
}

ScadaProcess::~ScadaProcess()
{
    stopAsyncReload();
}

int ScadaProcess::run()
{
    QString error;
    if (!attachRealtime(&error)) {
        std::fprintf(stderr, "arp_scada: %s\n", utf8(error).c_str());
        return 2;
    }

    QElapsedTimer startClock;
    startClock.start();
    while (!connectDb(&error)) {
        if (startClock.elapsed() > kStartupTimeoutMs) {
            std::fprintf(stderr, "arp_scada: cannot connect database: %s\n",
                         utf8(error).c_str());
            rtdb::RtdbMng::instance().close();
            return 3;
        }
        QThread::msleep(200);
    }

    markConfigLoaded();
    if (!ScadaConfigSource::load(&m_db, &m_runtime, &error, &m_signFingerprint)) {
        std::fprintf(stderr, "arp_scada: cannot load configuration: %s\n",
                     utf8(error).c_str());
        return 4;
    }
    m_signFingerprintValid = true;
    m_signCacheValid = true;
    m_signCacheMs = m_monoClock.elapsed();
    // SCADA-07：启动阶段先判清主备角色，备机态严禁执行 loadManual/releaseStaleHolds/restoreUnacked 改断面或写库，
    // 防止剥离主机已同步过来的人工置数/封锁或在备库写 HTOPERATIONLOG 与主机事件复制撞主键。
    followRole();
    // scada 重启时前置、断面都还在：运行库从断面接着走，不从库里的旧值起算。
    m_lastOverflowGen = rtdb::RtdbMng::instance().overflowGeneration();
    adoptImages(m_runtime.analogIds(), m_runtime.digitalIds());
    if (m_nodeRole != rtdb::NodeRoleStandby) {
        // 后台全部重启过（段是新建的）时断面上没有未确认标志：按库里还没确认的变位记录补回来。
        restoreUnacked();
    }
    if (!m_wfHint.load(&m_db, &error)) {
        // 五防配置装不上不挡启动：拒绝记录里只记规则号；若为 WFTYPE==1 一体化五防，复核回调按故障安全返回不可用。
        std::fprintf(stderr, "arp_scada: five-prevention rules not loaded, refusals record the rule "
                             "number only: %s\n",
                     utf8(error).c_str());
    }
    if (!m_conditionChecker.load(&m_db, &error)) {
        // 闭锁条件表达式装不上不挡启动；配置了 CONDITIONEXPID 的遥控将按故障安全拒绝。
        std::fprintf(stderr, "arp_scada: control condition expressions not loaded: %s\n",
                     utf8(error).c_str());
    }
    if (m_options.serverWfVerify) {
        m_runtime.setWfVerifier([this](const RtControl &row, const ControlCommand &cmd) {
            return m_wfHint.verify(m_runtime.sysInfo(), row, cmd, &rtdb::RtdbMng::instance());
        });
    }
    if (!seedSequences(&error)) {
        std::fprintf(stderr, "arp_scada: cannot read HTLOCALID: %s\n", utf8(error).c_str());
        return 5;
    }
    if (m_nodeRole != rtdb::NodeRoleStandby) {
        if (!loadSpool(&error)) {
            std::fprintf(stderr, "arp_scada: cannot replay spool: %s\n", utf8(error).c_str());
            return 6;
        }
        if (!loadManual(&error)) {
            // 记录坏了不挡启动：断面上残留的人工状态随后按「记录里没有」释放。
            std::fprintf(stderr, "arp_scada: manual override file ignored: %s\n",
                         utf8(error).c_str());
        }
        releaseStaleHolds();
    }

    std::printf("arp_scada instance=%s\nARP_READY\n", m_options.instance.toUtf8().constData());
    std::fflush(stdout);

    QElapsedTimer runClock;
    runClock.start();
    while (g_stopRequested == 0) {
        if (m_options.runForMs > 0 && runClock.elapsed() >= m_options.runForMs) {
            break;
        }
        tick();
        QCoreApplication::processEvents();
        QThread::msleep(20);
    }

    stopAsyncReload();
    flushEvents(true);
    rtdb::RtdbMng::instance().close();
    m_db.close();
    std::printf("arp_scada released pending=%d\n", m_store.pending());
    std::fflush(stdout);
    return 0;
}

bool ScadaProcess::attachRealtime(QString *error)
{
    const std::string name = m_options.instance.toStdString();
    QElapsedTimer clock;
    clock.start();
    for (;;) {
        if (g_stopRequested != 0) {
            if (error != nullptr) {
                *error = QStringLiteral("stop requested while attaching realtime segment");
            }
            return false;
        }
        const rtdb::WriteStatus status = rtdb::RtdbMng::instance().attachShared(name);
        if (status == rtdb::kOk) {
            return true;
        }
        if (status == rtdb::kBadLayout || clock.elapsed() > kStartupTimeoutMs) {
            if (error != nullptr) {
                *error = QStringLiteral("cannot attach realtime segment, status=%1")
                             .arg(static_cast<int>(status));
            }
            return false;
        }
        QThread::msleep(100);
    }
}

bool ScadaProcess::connectDb(QString *error)
{
    m_db.close();
    if (!m_db.loadFromIni(m_options.dbConfigPath, error)) {
        return false;
    }
    return m_db.open(error);
}

bool ScadaProcess::seedSequences(QString *error)
{
    LocalIdRow seed;
    seed.rows = 0;
    for (int i = 0; i < 4; ++i) {
        seed.values[i] = 0;
    }
    if (!m_db.query(QStringLiteral("SELECT \"COSID\", \"SOEID\", \"OVERLIMITID\", \"OPERATIONID\" "
                                   "FROM \"HTLOCALID\""),
                    onLocalIdRow, &seed, error)) {
        return false;
    }
    if (seed.rows == 0
        && !m_db.exec(QStringLiteral(
               "INSERT INTO \"HTLOCALID\" (\"FAULTCURVEID\", \"VQCID\", \"COSID\", \"SOEID\", "
               "\"OVERLIMITID\", \"OPERATIONID\") VALUES (0, 0, 0, 0, 0, 0)"),
               error)) {
        return false;
    }
    // HTLOCALID 可能落后于事件表（上次写库失败后进程退出），两边取大的。
    qint64 maxCos = 0;
    qint64 maxSoe = 0;
    qint64 maxLimit = 0;
    qint64 maxOper = 0;
    if (!maxSequence(&m_db, "HTCOSLOG", &maxCos, error)
        || !maxSequence(&m_db, "HTSOELOG", &maxSoe, error)
        || !maxSequence(&m_db, "HTBREAKLIMITLOG", &maxLimit, error)
        || !maxSequence(&m_db, "HTOPERATIONLOG", &maxOper, error)) {
        return false;
    }
    // 由备升主时再调一次：内存里的序号（还没写进库的事件）也不能倒退。
    m_dbMaxCos = maxCos;
    m_dbMaxSoe = maxSoe;
    m_dbMaxLimit = maxLimit;
    m_dbMaxOper = maxOper;
    m_seqCos = std::max(m_seqCos, std::max(seed.values[0], maxCos));
    m_seqSoe = std::max(m_seqSoe, std::max(seed.values[1], maxSoe));
    m_seqLimit = std::max(m_seqLimit, std::max(seed.values[2], maxLimit));
    m_seqOper = std::max(m_seqOper, std::max(seed.values[3], maxOper));
    // 保存值记为库里现在的值，序号推进了才会写回 HTLOCALID。
    m_seqSavedCos = seed.values[0];
    m_seqSavedSoe = seed.values[1];
    m_seqSavedLimit = seed.values[2];
    m_seqSavedOper = seed.values[3];
    m_runtime.setSequences(m_seqCos, m_seqSoe, m_seqLimit, m_seqOper);
    return true;
}

void ScadaProcess::tick()
{
    followRole();
    // 备机也跟着重装：升主时配置已经是新的。
    followConfig();
    if (m_nodeRole == rtdb::NodeRoleStandby) {
        drainAsStandby();
        flushEvents();
        return;
    }
    // 人工命令先执行：之后出队的现场值按新的人工状态处理。
    pumpManual();
    pumpDigital();
    pumpAnalog();
    pumpPower();
    const quint32 overflowGen = rtdb::RtdbMng::instance().overflowGeneration();
    if (overflowGen != m_lastOverflowGen) {
        m_lastOverflowGen = overflowGen;
        // 溢出对账已合并普通点与人工点的 BREAKLIMIT 对齐，无需再跑第二遍全量 syncLimitImages()。
        reconcileOverflowImages();
    }
    pumpAcks();
    pumpCommands();
    pumpResults();
    const ScadaEvents polled = m_runtime.poll();
    syncPolledImages(polled);
    recordEvents(polled);
    flushEvents();
}

void ScadaProcess::markConfigLoaded()
{
    const rtdb::ConfigStamp stamp = rtdb::RtdbMng::instance().configStamp();
    qint64 version = 0;
    QString error;
    if (!arp::operate::readConfigVersion(&m_db, &version, &error)) {
        version = stamp.generation != 0 ? stamp.version : -1;
    }
    m_configWatch.markLoaded(stamp.generation, version);
}

void ScadaProcess::stopAsyncReload()
{
    if (m_asyncReload && m_asyncReload->worker) {
        m_asyncReload->worker->wait();
        m_asyncReload->worker.reset();
    }
}

void ScadaProcess::consumeAsyncReload()
{
    if (!m_asyncReload || !m_asyncReload->worker || !m_asyncReload->worker->isDone()) {
        return;
    }
    m_asyncReload->worker->wait();
    ScadaConfigSnapshot snapshot;
    std::unique_ptr<WfRuleHint> wfHint;
    bool wfHintOk = false;
    QString wfHintError;
    std::unique_ptr<ControlConditionChecker> conditionChecker;
    bool conditionOk = false;
    QString conditionError;
    QString why;
    quint32 loadedGeneration = 0;
    qint64 loadedVersion = 0;
    QString error;
    const bool ok = m_asyncReload->worker->takeResult(&snapshot, &wfHint, &wfHintOk, &wfHintError,
                                                      &conditionChecker, &conditionOk,
                                                      &conditionError, &why, &loadedGeneration,
                                                      &loadedVersion, &error);
    m_asyncReload->worker.reset();
    if (!ok) {
        m_asyncReload->retryBackoff.start();
        std::fprintf(stderr,
                     "arp_scada: configuration reload failed, keeping the old one (will retry): %s\n",
                     utf8(error).c_str());
        return;
    }
    m_asyncReload->retryBackoff.invalidate();
    m_configWatch.reloaded(loadedGeneration, loadedVersion);
    ScadaReloadReport report;
    ScadaConfigSource::applySnapshot(snapshot, &m_runtime, &report);
    if (report.signsChanged) {
        m_signCacheValid = true;
        m_signCacheMs = m_monoClock.elapsed();
        if (!m_signFingerprintValid || snapshot.signFingerprint != m_signFingerprint) {
            m_signFingerprint = snapshot.signFingerprint;
            m_signFingerprintValid = true;
            rtdb::RtdbMng::instance().bumpSignGeneration();
        }
    }
    adoptImages(report.addedAnalogs, report.addedDigitals);
    syncLimitImages();
    if (wfHintOk && wfHint) {
        m_wfHint.swap(wfHint.get());
    } else if (!wfHintError.isEmpty()) {
        std::fprintf(stderr, "arp_scada: five-prevention rules not reloaded: %s\n",
                     utf8(wfHintError).c_str());
    }
    if (conditionOk && conditionChecker) {
        m_conditionChecker.swap(conditionChecker.get());
    } else if (!conditionError.isEmpty()) {
        std::fprintf(stderr, "arp_scada: control condition expressions not reloaded: %s\n",
                     utf8(conditionError).c_str());
    }
    std::printf("arp_scada configuration reloaded (%s): analog +%d -%d, digital +%d -%d, "
                "control -%d\n",
                utf8(why).c_str(), static_cast<int>(report.addedAnalogs.size()),
                report.removedAnalogs, static_cast<int>(report.addedDigitals.size()),
                report.removedDigitals, report.removedControls);
    std::fflush(stdout);
}

void ScadaProcess::followConfig()
{
    // 1. 先接收已完成的后台全量重装结果并在主线程原子切换。
    consumeAsyncReload();
    if (m_asyncReload && m_asyncReload->worker) {
        // 后台全量装载尚未完成：主循环继续正常处理实时数据，待完成后下一拍自动合并最新变更。
        return;
    }

    const rtdb::ConfigStamp stamp = rtdb::RtdbMng::instance().configStamp();
    if (!m_configWatch.changed(stamp.generation)) {
        return;
    }
    if (m_asyncReload && m_asyncReload->retryBackoff.isValid()
        && !m_asyncReload->retryBackoff.hasExpired(kReloadRetryMs)) {
        return;
    }
    QString why;
    QString error;
    if (!m_db.isOpen() && !connectDb(&error)) {
        if (m_asyncReload) {
            m_asyncReload->retryBackoff.start();
        }
        std::fprintf(stderr, "arp_scada: configuration changed but database is unreachable, "
                             "will retry: %s\n",
                     utf8(error).c_str());
        return;
    }
    if (!m_configWatch.needsReload(stamp.generation, stamp.version, &m_db, &why, &error)) {
        if (!error.isEmpty()) {
            if (m_asyncReload) {
                m_asyncReload->retryBackoff.start();
            }
            std::fprintf(stderr, "arp_scada: cannot tell what the configuration change touched, "
                                 "will retry: %s\n",
                         utf8(error).c_str());
        } else if (m_asyncReload) {
            m_asyncReload->retryBackoff.invalidate();
        }
        return;
    }

    // 2. 快路径：变更明细全部具备明确主键且未超阈值时，按主键做记录级增量重装（毫秒内完成）。
    // SCADA-06：必须在 applyIncremental 确认成功后才推进 m_configWatch 版本，避免瞬时库断永久丢重载。
    const QVector<arp::operate::ConfigChangeRecord> records = m_configWatch.lastChangedRecords();
    if (m_configWatch.canIncrementalReload() && ScadaConfigSource::canApplyIncremental(records)) {
        ScadaReloadReport report;
        bool wfHintsChanged = false;
        if (!ScadaConfigSource::applyIncremental(&m_db, records, &m_runtime, &report,
                                                 &wfHintsChanged, &error)) {
            if (m_asyncReload) {
                m_asyncReload->retryBackoff.start();
            }
            std::fprintf(stderr,
                         "arp_scada: incremental configuration reload failed, keeping the old one "
                         "(will retry): %s\n",
                         utf8(error).c_str());
            return;
        }
        if (m_asyncReload) {
            m_asyncReload->retryBackoff.invalidate();
        }
        m_configWatch.reloaded(stamp.generation, stamp.version);
        if (report.signsChanged) {
            m_signCacheValid = true;
            m_signCacheMs = m_monoClock.elapsed();
            m_signFingerprintValid = false;
            rtdb::RtdbMng::instance().bumpSignGeneration();
        }
        adoptImages(report.addedAnalogs, report.addedDigitals);
        if (!report.modifiedAnalogs.isEmpty()) {
            syncLimitImages(report.modifiedAnalogs);
        }
        if (wfHintsChanged) {
            QString hintError;
            if (!m_wfHint.load(&m_db, &hintError)) {
                std::fprintf(stderr, "arp_scada: five-prevention rules not reloaded: %s\n",
                             utf8(hintError).c_str());
            }
        }
        std::printf("arp_scada configuration reloaded incrementally (%s, records=%d): "
                    "analog +%d -%d, digital +%d -%d, control -%d\n",
                    utf8(why).c_str(), static_cast<int>(records.size()),
                    static_cast<int>(report.addedAnalogs.size()), report.removedAnalogs,
                    static_cast<int>(report.addedDigitals.size()), report.removedDigitals,
                    report.removedControls);
        std::fflush(stdout);
        return;
    }

    // 3. 慢路径：整表/批量/回退重装交由后台线程在独立连接上预装快照，待 consumeAsyncReload 确认成功后推进版本。
    m_asyncReload->worker.reset(
        new ScadaReloadThread(databaseConfigOf(m_db), why, stamp.generation, stamp.version));
    m_asyncReload->worker->start();
}

void ScadaProcess::syncLimitImages()
{
    syncLimitImages(m_runtime.analogIds());
}

void ScadaProcess::syncLimitImages(const QVector<qint64> &analogIds)
{
    if (analogIds.isEmpty()) {
        return;
    }
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    std::vector<std::int64_t> ids(analogIds.begin(), analogIds.end());
    std::vector<rtdb::AnalogValue> images;
    std::vector<bool> found;
    realtime.readYcBatch(ids, &images, &found);
    std::vector<rtdb::AnalogValue> changed;
    for (std::size_t i = 0; i < ids.size() && i < found.size(); ++i) {
        qint64 limit = 0;
        if (found[i] && m_runtime.analogRuntimeState(ids[i], nullptr, nullptr, nullptr, &limit)
            && images[i].BREAKLIMIT != limit) {
            images[i].BREAKLIMIT = limit;
            changed.push_back(images[i]);
        }
    }
    if (!changed.empty()) {
        realtime.updateYcImages(changed);
    }
}

void ScadaProcess::syncPolledImages(const ScadaEvents &events)
{
    for (int i = 0; i < events.cos.size(); ++i) {
        m_unacked.insert(events.cos.at(i).YXID, events.cos.at(i).LOCALID);
    }

    QSet<qint64> yxIds;
    for (int i = 0; i < events.updatedDigitals.size(); ++i) {
        yxIds.insert(events.updatedDigitals.at(i));
    }
    for (int i = 0; i < events.cos.size(); ++i) {
        yxIds.insert(events.cos.at(i).YXID);
    }
    if (!yxIds.isEmpty()) {
        std::vector<rtdb::DigitalValue> yxImages;
        yxImages.reserve(static_cast<std::size_t>(yxIds.size()));
        for (QSet<qint64>::const_iterator it = yxIds.constBegin(); it != yxIds.constEnd(); ++it) {
            const qint64 id = *it;
            if (m_manual.contains(manual_point::Digital, id)) {
                continue;
            }
            qint64 realVal = 0;
            qint64 status = 0;
            qint64 timeTag = 0;
            if (!m_runtime.digitalRuntimeState(id, &realVal, &status, &timeTag)) {
                continue;
            }
            rtdb::DigitalValue image = rtdb::DigitalValue::empty();
            image.YXSIGNALID = id;
            image.REALVALUE = static_cast<double>(realVal);
            image.STATUS = status;
            image.CURRENTTIMETAG = timeTag;
            image.unacked = m_unacked.contains(id) ? 1 : 0;
            yxImages.push_back(image);
        }
        if (!yxImages.empty()) {
            rtdb::RtdbMng::instance().updateYxImages(yxImages);
        }
    }

    QSet<qint64> ycSet;
    for (int i = 0; i < events.updatedAnalogs.size(); ++i) {
        ycSet.insert(events.updatedAnalogs.at(i));
    }
    for (int i = 0; i < events.limits.size(); ++i) {
        ycSet.insert(events.limits.at(i).SIGNALID);
    }
    if (!ycSet.isEmpty()) {
        QVector<qint64> ycIds;
        ycIds.reserve(ycSet.size());
        for (QSet<qint64>::const_iterator it = ycSet.constBegin(); it != ycSet.constEnd(); ++it) {
            ycIds.append(*it);
        }
        syncLimitImages(ycIds);
    }
}

void ScadaProcess::followRole()
{
    const rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    const int role = (m_options.redundant || realtime.redundantMode())
        ? (realtime.effectiveNodeRole() == rtdb::NodeRoleMaster ? rtdb::NodeRoleMaster
                                                                : rtdb::NodeRoleStandby)
        : realtime.nodeRole();
    if (role < 0 || role == m_nodeRole) {
        return;
    }
    const int previous = m_nodeRole;
    m_nodeRole = role;
    std::printf("arp_scada role=%d\n", role);
    std::fflush(stdout);
    if (role == rtdb::NodeRoleStandby) {
        // 由主降备时放弃未完结的遥控会话与本地旧人工缓存，避免备机期间会话超时写入本机事件或误干扰切换后的主机。
        m_runtime.clearControlSessions();
        m_manual = ManualOverrides();
        if (m_dispatchDedup) {
            m_dispatchDedup->clear();
        }
    } else if (previous == rtdb::NodeRoleStandby) {
        promote();
    }
}

void ScadaProcess::drainAsStandby()
{
    // 备机：现场值、遥控请求、遥控回执、人工命令、变位确认都由主机处理（主备节点用只读游标把本机人机的请求
    // 转给主机，主机写库后再经事件复制与确认对账同步回备机库），这里只取空队列，免得前置、人机写不进，
    // 也避免主备在复制窗口各自按点确认导致两端已确认行范围不一致。
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    std::vector<rtdb::AnalogValue> analog;
    while (realtime.popYcBatch(&analog, kPumpBatch) > 0) {
        analog.clear();
    }
    std::vector<rtdb::DigitalValue> digital;
    while (realtime.popYxBatch(&digital, kPumpBatch) > 0) {
        digital.clear();
    }
    std::vector<rtdb::PowerValue> power;
    while (realtime.popYmBatch(&power, kPumpBatch) > 0) {
        power.clear();
    }
    std::vector<rtdb::SoeValue> soes;
    while (realtime.popSoeBatch(&soes, kPumpBatch) > 0) {
        soes.clear();
    }
    rtdb::CommandValue command;
    while (realtime.popCommand(&command)) {
    }
    rtdb::ControlResult result;
    while (realtime.popControlResult(&result)) {
    }
    rtdb::ManualCommand manual;
    while (realtime.popManual(&manual)) {
    }
    rtdb::AckValue ack;
    while (realtime.popAck(&ack)) {
    }
}

namespace {

// 断面上的点按「见过」接入运行库时用的时标：品质有效才给（没有时标的给当前时刻），否则 0（还没见过）。
qint64 seenTime(qint64 status, qint64 timeTag)
{
    if (quality::blocksValue(status)) {
        return 0;
    }
    return timeTag != 0 ? timeTag : QDateTime::currentMSecsSinceEpoch();
}

}  // namespace

void ScadaProcess::adoptImages(const QVector<qint64> &analogIds,
                               const QVector<qint64> &digitalIds)
{
    // 运行库里的值、品质、越限状态与变位未确认标志取断面上的当前值，而不是库里 RTANALOG、RTDIGITAL
    // 存的值（那是导出或组态时的旧值）：否则 scada 重启、升主、新加的点头一个现场值进来时，越限状态从旧值
    // 起算，会重复出越限或恢复；未确认标志丢了，下一次刷新这个遥信就把断面上的未确认清掉。
    // 断面品质有效的点连时标一起取：运行库按「见过」处理，之后真实的变化照常出变位、越限（不取的话，
    // scada 重启后每个遥信头一次真实变位都被当成初值接收，变位记录丢了）。断面品质无效的（冷启动时前置
    // 在通讯建立前置的无效，值是 0 或上次的旧值）不取时标，头一个现场值只接收、不出变位，免得冷启动把每个
    // 合位开关都记成一次 0→1 变位。
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    std::vector<std::int64_t> ids(analogIds.begin(), analogIds.end());
    std::vector<rtdb::AnalogValue> analog;
    std::vector<bool> found;
    realtime.readYcBatch(ids, &analog, &found);
    for (std::size_t i = 0; i < ids.size() && i < found.size(); ++i) {
        if (!found[i]) {
            continue;
        }
        RtAnalog row = m_runtime.analog(ids[i]);
        row.REALVALUE = analog[i].REALVALUE;
        row.STATUS = analog[i].STATUS;
        row.BREAKLIMIT = analog[i].BREAKLIMIT;
        row.CURRENTTIMETAG = seenTime(analog[i].STATUS, analog[i].CURRENTTIMETAG);
        m_runtime.setAnalog(row);
    }
    ids.assign(digitalIds.begin(), digitalIds.end());
    std::vector<rtdb::DigitalValue> digital;
    realtime.readYxBatch(ids, &digital, &found);
    for (std::size_t i = 0; i < ids.size() && i < found.size(); ++i) {
        if (!found[i]) {
            continue;
        }
        RtDigital row = m_runtime.digital(ids[i]);
        row.REALVALUE = static_cast<qint64>(digital[i].REALVALUE);
        row.STATUS = digital[i].STATUS;
        row.CURRENTTIMETAG = seenTime(digital[i].STATUS, digital[i].CURRENTTIMETAG);
        m_runtime.setDigital(row);
        // 确认只按点号确认库里的未确认行（pumpAcks），不用这里记的 LOCALID，所以接过来的记 0。
        if (digital[i].unacked != 0 && !m_unacked.contains(ids[i])) {
            m_unacked.insert(ids[i], 0);
        }
    }
}

void ScadaProcess::reconcileOverflowImages()
{
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();

    // 1. 遥信溢出补对账：与运行库旧值逐点比对，差异点按断面时标补生 COS、置未确认标志并上送告警。
    const QVector<qint64> digitalIds = m_runtime.digitalIds();
    std::vector<std::int64_t> ids(digitalIds.begin(), digitalIds.end());
    std::vector<rtdb::DigitalValue> digital;
    std::vector<bool> found;
    realtime.readYxBatch(ids, &digital, &found);
    std::vector<rtdb::DigitalValue> updatedDigitals;
    for (std::size_t i = 0; i < ids.size() && i < found.size(); ++i) {
        if (!found[i]) {
            continue;
        }
        const qint64 id = ids[i];
        if (m_manual.recordField(manual_point::Digital, id,
                                 manualImage(digital[i].REALVALUE, digital[i].STATUS,
                                             digital[i].CURRENTTIMETAG))) {
            m_manualDirty = true;
            continue;
        }
        qint64 prevVal = 0;
        qint64 prevStatus = 0;
        qint64 prevTime = 0;
        if (!m_runtime.digitalRuntimeState(id, &prevVal, &prevStatus, &prevTime)) {
            continue;
        }
        const qint64 nextVal = static_cast<qint64>(digital[i].REALVALUE);
        if (prevTime != 0 && prevVal == nextVal && prevStatus == digital[i].STATUS) {
            continue;
        }
        DigitalSample sample;
        sample.hasValue = true;
        sample.REALVALUE = nextVal;
        sample.hasStatus = true;
        sample.STATUS = digital[i].STATUS;
        sample.timeMs = digital[i].CURRENTTIMETAG > 0 ? digital[i].CURRENTTIMETAG : now;
        sample.soe = false;
        const DigitalUpdateResult result = m_runtime.applyDigital(id, sample);
        if (!result.found) {
            continue;
        }
        ScadaEvents events;
        events.cos = result.cos;
        events.soe = result.soe;
        const QString suffix = processText("（队列溢出补录）");
        for (int c = 0; c < events.cos.size(); ++c) {
            if (!events.cos[c].YXNAME.endsWith(suffix)) {
                events.cos[c].YXNAME += suffix;
            }
            m_unacked.insert(id, events.cos[c].LOCALID);
        }
        rtdb::DigitalValue image = digital[i];
        image.REALVALUE = static_cast<double>(result.row.REALVALUE);
        image.STATUS = result.row.STATUS;
        image.CURRENTTIMETAG = sample.timeMs;
        image.unacked = m_unacked.contains(id) ? 1 : 0;
        updatedDigitals.push_back(image);
        if (!events.cos.isEmpty() || !events.soe.isEmpty()) {
            recordEvents(events);
        }
    }
    if (!updatedDigitals.empty()) {
        realtime.updateYxImages(updatedDigitals, nullptr, true);
    }

    // 2. 遥测溢出补对账：对变化点重新判越限与恢复，补写 BREAKLIMIT 与越限记录。
    const QVector<qint64> analogIds = m_runtime.analogIds();
    ids.assign(analogIds.begin(), analogIds.end());
    std::vector<rtdb::AnalogValue> analog;
    found.clear();
    realtime.readYcBatch(ids, &analog, &found);
    std::vector<rtdb::AnalogValue> updatedAnalogs;
    for (std::size_t i = 0; i < ids.size() && i < found.size(); ++i) {
        if (!found[i]) {
            continue;
        }
        const qint64 id = ids[i];
        double prevVal = 0.0;
        qint64 prevStatus = 0;
        qint64 prevTime = 0;
        qint64 prevBreakLimit = 0;
        const bool hasAnalog = m_runtime.analogRuntimeState(id, &prevVal, &prevStatus, &prevTime,
                                                            &prevBreakLimit);
        if (m_manual.recordField(manual_point::Analog, id,
                                 manualImage(analog[i].REALVALUE, analog[i].STATUS,
                                             analog[i].CURRENTTIMETAG))) {
            m_manualDirty = true;
            // 人工点跳过现场值重判，但仍须对齐断面 BREAKLIMIT 与运行库当前越限态（合并原 syncLimitImages）。
            if (hasAnalog && analog[i].BREAKLIMIT != prevBreakLimit) {
                rtdb::AnalogValue image = analog[i];
                image.BREAKLIMIT = prevBreakLimit;
                updatedAnalogs.push_back(image);
            }
            continue;
        }
        if (!hasAnalog) {
            continue;
        }
        if (prevTime != 0 && prevVal == analog[i].REALVALUE && prevStatus == analog[i].STATUS
            && prevBreakLimit == analog[i].BREAKLIMIT) {
            continue;
        }
        AnalogSample sample;
        sample.hasValue = true;
        sample.REALVALUE = analog[i].REALVALUE;
        sample.hasStatus = true;
        sample.STATUS = analog[i].STATUS;
        sample.timeMs = analog[i].CURRENTTIMETAG > 0 ? analog[i].CURRENTTIMETAG : now;
        const AnalogUpdateResult result = m_runtime.applyAnalog(id, sample);
        if (!result.found) {
            continue;
        }
        rtdb::AnalogValue image = analog[i];
        image.REALVALUE = result.row.REALVALUE;
        image.STATUS = result.row.STATUS;
        image.CURRENTTIMETAG = sample.timeMs;
        image.BREAKLIMIT = result.row.BREAKLIMIT;
        updatedAnalogs.push_back(image);
        if (!result.limits.isEmpty()) {
            ScadaEvents events;
            events.limits = result.limits;
            recordEvents(events);
        }
    }
    if (!updatedAnalogs.empty()) {
        realtime.updateYcImages(updatedAnalogs, nullptr, true);
    }
}

void ScadaProcess::restoreUnacked()
{
    QList<DbRow> rows;
    QString error;
    // 与确认（ScadaEventStore 按点确认）同一个口径：本机的行，FLAGACK 为 0 或空。
    if (!m_db.queryRows(QStringLiteral("SELECT DISTINCT \"YXID\" FROM \"HTCOSLOG\" "
                                       "WHERE \"REMOTEID\" = 0 AND (\"FLAGACK\" = 0 "
                                       "OR \"FLAGACK\" IS NULL)"),
                        QList<DbParam>(), &rows, &error)) {
        std::fprintf(stderr, "arp_scada: unacknowledged changes not restored: %s\n",
                     utf8(error).c_str());
        return;
    }
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    std::vector<rtdb::DigitalValue> images;
    for (const DbRow &row : rows) {
        if (row.isEmpty() || row.first().isNull()) {
            continue;
        }
        const qint64 id = row.first().toInteger(0);
        if (!m_runtime.hasDigital(id) || m_unacked.contains(id)) {
            continue;
        }
        // 确认只按点号确认库里的未确认行（pumpAcks），记 0 即可。断面上已有这个点就当场置标志；
        // 还没有的，前置的头一个值进来时 pumpDigital 按 m_unacked 写上。
        m_unacked.insert(id, 0);
        rtdb::DigitalValue image;
        if (realtime.readYx(id, &image) && image.unacked == 0) {
            image.unacked = 1;
            images.push_back(image);
        }
    }
    if (!images.empty()) {
        realtime.updateYxImages(images);
    }
}

void ScadaProcess::promote()
{
    // 由备升主：备机期间运行库没收过现场值，按断面（主机同步过来的值）重置，之后的现场值才按
    // 真实的变化出事件；事件序号从库里（主机同步过来的行）重新装，接着编号，不与已有行冲突。
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    m_lastOverflowGen = realtime.overflowGeneration();
    adoptImages(m_runtime.analogIds(), m_runtime.digitalIds());
    restoreUnacked();
    m_manual = ManualOverrides();
    // 断面上处于人工状态、本机没有记录的点（主机置数、封锁的，经主备节点同步过来）补记录，
    // 升主后照样能取消、解除。
    const qint64 types[] = {manual_point::Analog, manual_point::Digital, manual_point::Power};
    for (const qint64 type : types) {
        std::vector<std::int64_t> heldIds;
        std::vector<int> states;
        realtime.readManualPoints(static_cast<int>(type), &heldIds, &states);
        for (std::size_t i = 0; i < heldIds.size(); ++i) {
            qint64 extra = 0;
            ManualPoint point;
            point.pointType = type;
            point.pointId = heldIds[i];
            point.state = states[i];
            point.image = readImage(type, heldIds[i], &extra);
            point.startMs = point.image.timeMs;
            m_manual.adopt(point);
        }
    }
    saveManual();
    QString error;
    if (!seedSequences(&error)) {
        std::fprintf(stderr, "arp_scada: cannot reload event sequences after promotion: %s\n",
                     utf8(error).c_str());
    }
}

void ScadaProcess::pumpDigital()
{
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    // 成批出队、成批回写：一批只加两次锁，不是每条两次。
    std::vector<rtdb::DigitalValue> values;
    std::vector<rtdb::DigitalValue> images;
    for (;;) {
        values.clear();
        if (realtime.popYxBatch(&values, kPumpBatch) == 0) {
            break;
        }
        images.clear();
        for (const rtdb::DigitalValue &value : values) {
            // 置数、封锁中的点：只记下现场值，不交给运行库，断面也不动（实时库不让前置改它）。
            if (m_manual.recordField(manual_point::Digital, value.YXSIGNALID,
                                     manualImage(value.REALVALUE, value.STATUS,
                                                 value.CURRENTTIMETAG))) {
                m_manualDirty = true;
                continue;
            }
            DigitalSample sample;
            sample.hasValue = true;
            sample.REALVALUE = static_cast<qint64>(value.REALVALUE);
            sample.hasStatus = true;
            sample.STATUS = value.STATUS;
            sample.timeMs = value.CURRENTTIMETAG;
            sample.soe = false;
            const DigitalUpdateResult result = m_runtime.applyDigital(value.YXSIGNALID, sample);
            if (!result.found) {
                continue;
            }
            // 断面只回写运行库算出的品质和值，不进队列，避免 scada 再消费自己写的数据。
            // 变位后置未确认标志，记下这条变位的 LOCALID，确认时据此标记 HTCOSLOG 行。
            for (const HtCosLog &row : result.cos) {
                m_unacked.insert(value.YXSIGNALID, row.LOCALID);
            }
            rtdb::DigitalValue image;
            image.YXSIGNALID = value.YXSIGNALID;
            image.REALVALUE = static_cast<double>(result.row.REALVALUE);
            image.STATUS = result.row.STATUS;
            image.CURRENTTIMETAG = result.row.CURRENTTIMETAG > 0 ? result.row.CURRENTTIMETAG
                                                                 : value.CURRENTTIMETAG;
            image.unacked = m_unacked.contains(value.YXSIGNALID) ? 1 : 0;
            images.push_back(image);
            ScadaEvents events;
            events.cos = result.cos;
            events.soe = result.soe;
            recordEvents(events);
        }
        realtime.updateYxImages(images);
    }

    std::vector<rtdb::SoeValue> soes;
    std::vector<rtdb::DigitalValue> soeImages;
    for (;;) {
        soes.clear();
        if (realtime.popSoeBatch(&soes, kPumpBatch) == 0) {
            break;
        }
        soeImages.clear();
        for (const rtdb::SoeValue &soe : soes) {
            if (m_manual.contains(manual_point::Digital, soe.YXSIGNALID)) {
                continue;
            }
            qint64 prevVal = 0;
            qint64 prevStatus = 0;
            qint64 prevTime = 0;
            const bool hasPrev = m_runtime.digitalRuntimeState(soe.YXSIGNALID, &prevVal,
                                                               &prevStatus, &prevTime);
            const bool lateHistorical = hasPrev && prevTime > 0 && soe.CURRENTTIMETAG > 0
                                        && soe.CURRENTTIMETAG < prevTime;
            DigitalSample sample;
            sample.hasValue = true;
            sample.REALVALUE = static_cast<qint64>(soe.REALVALUE);
            sample.hasStatus = true;
            sample.STATUS = soe.STATUS;
            sample.timeMs = soe.CURRENTTIMETAG;
            sample.soe = true;
            const DigitalUpdateResult result = m_runtime.applyDigital(soe.YXSIGNALID, sample);
            if (!result.found) {
                continue;
            }
            for (const HtCosLog &row : result.cos) {
                m_unacked.insert(soe.YXSIGNALID, row.LOCALID);
            }
            if (!lateHistorical) {
                rtdb::DigitalValue image = rtdb::DigitalValue::empty();
                image.YXSIGNALID = soe.YXSIGNALID;
                image.REALVALUE = static_cast<double>(result.row.REALVALUE);
                image.STATUS = result.row.STATUS;
                image.CURRENTTIMETAG = result.row.CURRENTTIMETAG > 0 ? result.row.CURRENTTIMETAG
                                                                     : soe.CURRENTTIMETAG;
                image.unacked = m_unacked.contains(soe.YXSIGNALID) ? 1 : 0;
                soeImages.push_back(image);
            }
            ScadaEvents events;
            events.cos = result.cos;
            events.soe = result.soe;
            recordEvents(events);
        }
        if (!soeImages.empty()) {
            realtime.updateYxImages(soeImages);
        }
    }
}

void ScadaProcess::pumpAnalog()
{
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    std::vector<rtdb::AnalogValue> values;
    std::vector<rtdb::AnalogValue> images;
    for (;;) {
        values.clear();
        if (realtime.popYcBatch(&values, kPumpBatch) == 0) {
            break;
        }
        images.clear();
        for (const rtdb::AnalogValue &value : values) {
            if (m_manual.recordField(manual_point::Analog, value.YCSIGNALID,
                                     manualImage(value.REALVALUE, value.STATUS,
                                                 value.CURRENTTIMETAG))) {
                m_manualDirty = true;
                continue;
            }
            AnalogSample sample;
            sample.hasValue = true;
            sample.REALVALUE = value.REALVALUE;
            sample.hasStatus = true;
            sample.STATUS = value.STATUS;
            sample.timeMs = value.CURRENTTIMETAG;
            const AnalogUpdateResult result = m_runtime.applyAnalog(value.YCSIGNALID, sample);
            if (!result.found) {
                continue;
            }
            rtdb::AnalogValue image;
            image.YCSIGNALID = value.YCSIGNALID;
            image.REALVALUE = result.row.REALVALUE;
            image.STATUS = result.row.STATUS;
            image.CURRENTTIMETAG = value.CURRENTTIMETAG;
            // 越限状态由运行库按死区维护在 row.BREAKLIMIT 上，断面照此回写。
            image.BREAKLIMIT = result.row.BREAKLIMIT;
            images.push_back(image);
            if (!result.limits.isEmpty()) {
                ScadaEvents events;
                events.limits = result.limits;
                recordEvents(events);
            }
        }
        realtime.updateYcImages(images);
    }
}

void ScadaProcess::pumpPower()
{
    // 遥脉（RTPOWER 累计量）还没有运行库规则：越限、变位都不适用，断面已经由前置的 writeYm 写好，
    // 历史存储按断面采样（SIGTYPE 3）。这里取空遥脉队列，免得队列满后前置写不进断面。
    // 以后要做电度越限、换表或倒走告警时在这里接运行库。
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    std::vector<rtdb::PowerValue> values;
    for (;;) {
        values.clear();
        if (realtime.popYmBatch(&values, kPumpBatch) == 0) {
            break;
        }
        for (const rtdb::PowerValue &value : values) {
            if (m_manual.recordField(manual_point::Power, value.YMSIGNALID,
                                     manualImage(value.REALVALUE, value.STATUS,
                                                 value.CURRENTTIMETAG))) {
                m_manualDirty = true;
            }
        }
    }
}

void ScadaProcess::pumpAcks()
{
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    rtdb::AckValue ack;
    std::vector<std::int64_t> ackIds;
    while (realtime.popAck(&ack)) {
        const qint64 yxId = ack.YXSIGNALID;
        const char *end = std::find(ack.ackPerson, ack.ackPerson + sizeof(ack.ackPerson), '\0');
        const QString person = QString::fromUtf8(ack.ackPerson,
                                                 static_cast<int>(end - ack.ackPerson));
        // 按点确认库里所有未确认的变位行（备机、刚升主的主机也按同一规则，不依赖内存里记的行）。
        m_store.addAck(yxId, person);
        m_spoolDirty = true;
        m_unacked.remove(yxId);
        ackIds.push_back(yxId);
    }
    if (ackIds.empty()) {
        return;
    }
    // 成批清未确认标志，避免「全部确认」时逐点抢实时库全局锁。
    std::vector<rtdb::DigitalValue> current;
    std::vector<bool> found;
    realtime.readYxBatch(ackIds, &current, &found);
    std::vector<rtdb::DigitalValue> updated;
    updated.reserve(ackIds.size());
    for (std::size_t i = 0; i < ackIds.size() && i < found.size(); ++i) {
        if (found[i] && current[i].unacked != 0) {
            current[i].unacked = 0;
            updated.push_back(current[i]);
        }
    }
    if (!updated.empty()) {
        realtime.updateYxImages(updated);
    }
}

void ScadaProcess::pumpManual()
{
    rtdb::ManualCommand command;
    bool changed = false;
    while (rtdb::RtdbMng::instance().popManual(&command)) {
        changed = handleManual(command) || changed;
    }
    if (changed
        || (m_manualDirty && QDateTime::currentMSecsSinceEpoch() - m_manualSavedMs >= kManualSaveMs)) {
        saveManual();
    }
}

bool ScadaProcess::handleManual(const rtdb::ManualCommand &command)
{
    const char *end = std::find(command.operatorName,
                                command.operatorName + sizeof(command.operatorName), '\0');
    const QString operatorName = QString::fromUtf8(command.operatorName,
                                                   static_cast<int>(end - command.operatorName));
    const qint64 when = command.CURRENTTIMETAG > 0 ? command.CURRENTTIMETAG
                                                   : QDateTime::currentMSecsSinceEpoch();
    qint64 extra = 0;
    const ManualImage current = readImage(command.pointType, command.pointId, &extra);
    ManualResult result;
    // 遥测、遥信只认点表里有的点；遥脉还没有进运行库，按实时库处理。
    if ((command.pointType == manual_point::Analog && !m_runtime.hasAnalog(command.pointId))
        || (command.pointType == manual_point::Digital
            && !m_runtime.hasDigital(command.pointId))) {
        result.before = current;
        result.message = processText("信号不存在");
    } else {
        result = m_manual.apply(command.action, command.pointType, command.pointId, command.value,
                                when, operatorName, current);
    }
    if (result.ok) {
        writeManualImage(command.pointType, command.pointId, result, m_options.manualAlarm);
    }
    recordManualOperation(command.action, command.pointType, command.pointId, command.value,
                          when, operatorName, result);
    return result.ok;
}

ManualImage ScadaProcess::readImage(qint64 pointType, qint64 pointId, qint64 *extra) const
{
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    *extra = 0;
    if (pointType == manual_point::Analog) {
        rtdb::AnalogValue value;
        if (realtime.readYc(pointId, &value)) {
            *extra = value.BREAKLIMIT;
            return manualImage(value.REALVALUE, value.STATUS, value.CURRENTTIMETAG);
        }
    } else if (pointType == manual_point::Digital) {
        rtdb::DigitalValue value;
        if (realtime.readYx(pointId, &value)) {
            *extra = value.unacked;
            return manualImage(value.REALVALUE, value.STATUS, value.CURRENTTIMETAG);
        }
    } else if (pointType == manual_point::Power) {
        rtdb::PowerValue value;
        if (realtime.readPower(pointId, &value)) {
            return manualImage(value.REALVALUE, value.STATUS, value.CURRENTTIMETAG);
        }
    }
    return ManualImage();
}

void ScadaProcess::writeManualImage(qint64 pointType, qint64 pointId, const ManualResult &result,
                                    bool alarm)
{
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    qint64 extra = 0;
    readImage(pointType, pointId, &extra);
    const ManualImage &after = result.after;
    const bool restore = result.state == manual_state::None;
    // 恢复时把恢复的值交给运行库，运行库的状态与断面一致，现场在人工期间真的变了就照常出告警；
    // 置数且开了告警时把置数值按好品质交给运行库（Substituted 会压住告警），事件加置数标记。
    const bool feed = restore || (alarm && result.state == manual_state::Set);
    const int state = static_cast<int>(result.state);
    if (pointType == manual_point::Analog) {
        rtdb::AnalogValue image;
        image.YCSIGNALID = pointId;
        image.REALVALUE = after.value;
        image.STATUS = after.status;
        image.CURRENTTIMETAG = after.timeMs;
        image.BREAKLIMIT = extra;
        if (feed) {
            AnalogSample sample;
            sample.hasValue = true;
            sample.REALVALUE = after.value;
            sample.hasStatus = true;
            sample.STATUS = restore ? after.status : 0;
            sample.timeMs = after.timeMs;
            const AnalogUpdateResult updated = m_runtime.applyAnalog(pointId, sample);
            if (updated.found) {
                image.BREAKLIMIT = updated.row.BREAKLIMIT;
                if (restore) {
                    image.REALVALUE = updated.row.REALVALUE;
                    image.STATUS = updated.row.STATUS;
                }
                ScadaEvents events;
                events.limits = updated.limits;
                if (!restore) {
                    markManual(&events);
                }
                recordEvents(events);
            }
        }
        noteCapacity(rtdb::CapacityWarning::Target::Analog, realtime.setManualYc(image, state),
                     pointId);
    } else if (pointType == manual_point::Digital) {
        rtdb::DigitalValue image;
        image.YXSIGNALID = pointId;
        image.REALVALUE = after.value;
        image.STATUS = after.status;
        image.CURRENTTIMETAG = after.timeMs;
        image.unacked = extra;
        if (feed) {
            DigitalSample sample;
            sample.hasValue = true;
            sample.REALVALUE = static_cast<qint64>(after.value);
            sample.hasStatus = true;
            sample.STATUS = restore ? after.status : 0;
            sample.timeMs = after.timeMs;
            sample.soe = false;
            const DigitalUpdateResult updated = m_runtime.applyDigital(pointId, sample);
            if (updated.found) {
                for (const HtCosLog &row : updated.cos) {
                    m_unacked.insert(pointId, row.LOCALID);
                }
                if (restore) {
                    image.REALVALUE = static_cast<double>(updated.row.REALVALUE);
                    image.STATUS = updated.row.STATUS;
                }
                image.unacked = m_unacked.contains(pointId) ? 1 : 0;
                ScadaEvents events;
                events.cos = updated.cos;
                events.soe = updated.soe;
                if (!restore) {
                    markManual(&events);
                }
                recordEvents(events);
            }
        }
        noteCapacity(rtdb::CapacityWarning::Target::Digital, realtime.setManualYx(image, state),
                     pointId);
    } else if (pointType == manual_point::Power) {
        rtdb::PowerValue image;
        image.YMSIGNALID = pointId;
        image.REALVALUE = after.value;
        image.STATUS = after.status;
        image.CURRENTTIMETAG = after.timeMs;
        noteCapacity(rtdb::CapacityWarning::Target::Power,
                     realtime.setManualPower(image, state), pointId);
    }
}

void ScadaProcess::noteCapacity(rtdb::CapacityWarning::Target target, rtdb::WriteStatus status,
                                qint64 pointId)
{
    QString text;
    if (m_capacityWarning.note(target, status, pointId, &text)) {
        std::fprintf(stderr, "arp_scada: %s\n", utf8(text).c_str());
    }
}

void ScadaProcess::recordManualOperation(qint64 action, qint64 pointType, qint64 pointId,
                                         double value, qint64 when, const QString &operatorName,
                                         const ManualResult &result)
{
    HtOperationLog log;
    log.ok = result.ok;
    log.LOCALID = m_runtime.nextOperationId();
    log.CTRLSIGID = pointId;
    if (pointType == manual_point::Analog && m_runtime.hasAnalog(pointId)) {
        log.CTRLSIGNAME = m_runtime.analog(pointId).YCSIGNALNAME;
    } else if (pointType == manual_point::Digital && m_runtime.hasDigital(pointId)) {
        log.CTRLSIGNAME = m_runtime.digital(pointId).YXSIGNALNAME;
    }
    log.CTRLTYPE = manual_log::CtrlTypeBase + pointType;
    log.OPERTYPE = action;
    log.OPERVALUE = result.ok ? result.after.value : value;
    log.STARTTIME = when;
    log.OPERATORNAME = operatorName;
    log.OPERATIONMSG = result.before.present
        ? processText("旧值 %1").arg(QString::number(result.before.value, 'g', 15))
        : processText("原来没有实时值");
    if (!result.ok) {
        log.OPERATIONRESULT = result.message;
    } else if (operatorName.isEmpty()) {
        // 重启后不保持时由 scada 自己取消，没有操作人。
        log.OPERATIONRESULT = processText("重启后取消");
    } else {
        log.OPERATIONRESULT = processText("成功");
    }
    recordOperation(log);
}

bool ScadaProcess::loadManual(QString *error)
{
    const QString path = m_options.manualPath;
    if (path.isEmpty() || !QFile::exists(path)) {
        return true;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("cannot open %1").arg(path);
        return false;
    }
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    file.close();
    if (!document.isObject()) {
        *error = QStringLiteral("%1 is not a JSON object").arg(path);
        return false;
    }
    if (!m_manual.fromJson(document.object(), error)) {
        return false;
    }
    const QList<ManualPoint> points = m_manual.points();
    for (const ManualPoint &point : points) {
        if (m_options.manualKeep) {
            // 保持：断面重新写成人工值并设人工状态（实时库可能重启过）。
            ManualResult kept;
            kept.ok = true;
            kept.state = point.state;
            kept.after = point.image;
            writeManualImage(point.pointType, point.pointId, kept, false);
            continue;
        }
        // 不保持：按取消、解除处理，恢复最近现场值或原值，写一条操作记录。
        qint64 extra = 0;
        const ManualImage current = readImage(point.pointType, point.pointId, &extra);
        const qint64 action = point.state == manual_state::Set ? manual_action::Cancel
                                                              : manual_action::Unblock;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const ManualResult result
            = m_manual.apply(action, point.pointType, point.pointId, 0.0, now, QString(), current);
        if (result.ok) {
            writeManualImage(point.pointType, point.pointId, result, false);
        }
        recordManualOperation(action, point.pointType, point.pointId, 0.0, now, QString(), result);
    }
    saveManual();
    return true;
}

void ScadaProcess::releaseStaleHolds()
{
    // 断面上有人工状态、记录里却没有的点（记录丢了、坏了，或上次没来得及写）：
    // 去掉人工品质位并释放，之后前置的写入照常改断面。
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    const qint64 types[] = {manual_point::Analog, manual_point::Digital, manual_point::Power};
    for (const qint64 type : types) {
        std::vector<std::int64_t> ids;
        std::vector<int> states;
        realtime.readManualPoints(static_cast<int>(type), &ids, &states);
        for (const std::int64_t id : ids) {
            if (m_manual.contains(type, id)) {
                continue;
            }
            qint64 extra = 0;
            ManualResult release;
            release.ok = true;
            release.state = manual_state::None;
            release.after = readImage(type, id, &extra);
            release.after.status &= ~(quality::Substituted | quality::Blocked);
            writeManualImage(type, id, release, false);
        }
    }
}

void ScadaProcess::saveManual()
{
    m_manualDirty = false;
    m_manualSavedMs = QDateTime::currentMSecsSinceEpoch();
    const QString path = m_options.manualPath;
    if (path.isEmpty()) {
        return;
    }
    if (m_manual.size() == 0) {
        if (QFile::exists(path)) {
            QFile::remove(path);
        }
        return;
    }
    // 人机与运维可以读这个文件（只读）：全部人工点、操作人、开始时刻、最近现场值。
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(m_manual.toJson()).toJson(QJsonDocument::Indented));
        file.commit();
    }
}

void ScadaProcess::pumpCommands()
{
    rtdb::CommandValue command;
    while (rtdb::RtdbMng::instance().popCommand(&command)) {
        handleCommand(command);
    }
}

void ScadaProcess::pumpResults()
{
    rtdb::ControlResult result;
    while (rtdb::RtdbMng::instance().popControlResult(&result)) {
        // 自己写的结论只给人机读，取到时跳过。
        if (result.source == rtdb::ControlResultSourceScada) {
            continue;
        }
        handleResult(result);
    }
}

void ScadaProcess::refreshSignsIfNeeded(bool forceSync)
{
    if (!m_dbOk || !m_db.isOpen()) {
        return;
    }
    const qint64 nowMono = m_monoClock.elapsed();
    if (!forceSync && m_signCacheValid && (nowMono - m_signCacheMs) < kSignCacheTtlMs) {
        return;
    }
    quint64 fp = 0;
    QString signError;
    QVector<CfgSignModel> models;
    QVector<ActiveSign> signs;
    if (!ScadaConfigSource::reloadActiveSigns(&m_db, &m_runtime, &signError, &fp, &models,
                                              &signs)) {
        std::fprintf(stderr,
                     "arp_scada: failed to refresh active safety signs before control, "
                     "keeping cached tags: %s\n",
                     utf8(signError).c_str());
        return;
    }
    m_wfHint.syncSigns(models, signs);
    m_signCacheValid = true;
    m_signCacheMs = nowMono;
    if (!m_signFingerprintValid) {
        m_signFingerprint = fp;
        m_signFingerprintValid = true;
    } else if (fp != m_signFingerprint) {
        m_signFingerprint = fp;
        rtdb::RtdbMng::instance().bumpSignGeneration();
    }
}

void ScadaProcess::handleCommand(const rtdb::CommandValue &command)
{
    // 服务端完整复核遥控前置条件：
    // 1) 按 RTDIGITAL.LINKCTRLID 反查关联位置遥信并从实时库回填 hasDigital / REALVALUE / digitalStatus，
    //    使 RTCONTROL.NEEDCHECKSTATE != 0 与品质有效性真实生效；
    // 2) 按 SYSINFOTABLE（YKOPERCHECK/YKMON/YTYKOPERPERSONCHECK/YTYKMONPERSONCHECK）与命令来源实核
    //    操作人/监护人（本站人机与操作票要求操作人与监护人非空且同时要求二人核验时互不相同；远方调度与
    //    自动遥调无本站人机双人登录语义，按原业务放行）；
    // 3) 对 RTCONTROL.CONDITIONEXPID != 0 && != -1 的遥控调用条件计算引擎按实时库断面实算闭锁条件。
    ControlCommand control;
    control.CTRLSIGNALID = command.CTRLSIGNALID;
    control.targetKind = command.targetKind;
    control.CONTROLTYPE = command.CONTROLTYPE;
    control.OPERTYPE = command.OPERTYPE;
    control.hasOperValue = true;
    control.OPERVALUE = command.SETTINGVALUE;
    control.wfResult = command.wfResult;
    control.wfRuleId = command.wfRuleId;
    if (command.wfResult == wf_result::Rejected && command.wfRuleId != 0) {
        control.wfHint = m_wfHint.hintFor(command.wfRuleId, &rtdb::RtdbMng::instance());
    }
    control.OPERATORNAME = QString::fromUtf8(
        rtdb::utf8Field(command.operatorName, sizeof(command.operatorName)).c_str());
    control.SUPERVISORNAME = QString::fromUtf8(
        rtdb::utf8Field(command.supervisorName, sizeof(command.supervisorName)).c_str());
    control.ticketId = command.ticketId;
    control.ticketItem = command.ticketItem;
    control.requestId = command.requestId;
    // 来源（布局 13/18/19）：远方/就地按它放行（CommandSourceAuto 旁路站级远方/就地），写 HTOPERATIONLOG.ORIGSTATION。
    control.source = command.source;
    control.sourceChannel = command.sourceChannel;
    control.sourceName = QString::fromUtf8(
        rtdb::utf8Field(command.sourceName, sizeof(command.sourceName)).c_str());
    control.peerEndpoint = QString::fromUtf8(
        rtdb::utf8Field(command.peerEndpoint, sizeof(command.peerEndpoint)).c_str());
    control.rawFrame =
        rawFrameOf(command.rawFrame, command.rawFrameLen, sizeof(command.rawFrame));

    const int rawStep = static_cast<int>(command.controlStep);
    if (rawStep != control_phase::Idle && rawStep != control_phase::Selected
        && rawStep != control_phase::Executing && rawStep != control_phase::Cancel) {
        return;
    }

    // (a) 关联位置遥信回填（RTDIGITAL.LINKCTRLID -> RTDB 断面 / 运行库状态）。
    if (command.targetKind == control_target::Control && rawStep != control_phase::Cancel) {
        const qint64 linkedYxId = m_runtime.linkedDigitalId(command.CTRLSIGNALID);
        if (linkedYxId > 0) {
            rtdb::DigitalValue img = rtdb::DigitalValue::empty();
            if (rtdb::RtdbMng::instance().readYx(linkedYxId, &img)) {
                control.hasDigital = true;
                control.REALVALUE = static_cast<qint64>(img.REALVALUE);
                control.digitalStatus = img.STATUS;
            } else {
                qint64 realVal = 0;
                qint64 status = 0;
                qint64 timeTag = 0;
                if (m_runtime.digitalRuntimeState(linkedYxId, &realVal, &status, &timeTag)
                    && (timeTag != 0 || quality::blocksValue(status))) {
                    control.hasDigital = true;
                    control.REALVALUE = realVal;
                    control.digitalStatus = status;
                }
            }
        }
    }

    // (b) 服务端操作人/监护人核验：
    // - 调度转发（Dispatch）与自动控制（Auto）无站内双人操作票登录语义，豁免人机操作/监护人字段；
    // - 维护调试对点（MaintDebug）由客户端维护账户鉴权并过五防与挂牌校验，强制核验操作人非空，豁免双人异名监护；
    // - 本站人机（LocalHmi）、操作票（Ticket）及未填来源（Unknown）统一按 SYSINFOTABLE 严格实核操作人与监护人非空，
    //   且同时开启操作人+监护人校验时严禁二人同名（堵死 source==0 在 YTYKMONPERSONCHECK!=0 下的旁路）。
    const SysInfo sys = m_runtime.sysInfo();
    const bool requireOper = (sys.YKOPERCHECK != 0 || sys.YTYKOPERPERSONCHECK != 0);
    const bool requireSup = (sys.YKMON != 0 || sys.YTYKMONPERSONCHECK != 0);
    if (command.source == command_source::Dispatch || command.source == command_source::Auto) {
        control.operatorChecked = true;
        control.supervisorChecked = true;
    } else if (command.source == command_source::MaintDebug) {
        const QString op = control.OPERATORNAME.trimmed();
        control.operatorChecked = !op.isEmpty();
        control.supervisorChecked = !op.isEmpty();
    } else {
        const QString op = control.OPERATORNAME.trimmed();
        const QString sup = control.SUPERVISORNAME.trimmed();
        control.operatorChecked = !op.isEmpty();
        control.supervisorChecked =
            !requireSup || (!sup.isEmpty() && (!requireOper || sup != op));
    }

    // (c) 闭锁条件表达式（RTCONTROL.CONDITIONEXPID）实算。
    if (rawStep != control_phase::Cancel && command.targetKind == control_target::Control
        && m_runtime.hasControl(command.CTRLSIGNALID)) {
        const qint64 condExpId = m_runtime.control(command.CTRLSIGNALID).CONDITIONEXPID;
        if (condExpId == 0 || condExpId == -1) {
            control.conditionPassed = true;
        } else {
            control.conditionPassed = m_conditionChecker.evaluate(
                condExpId, &rtdb::RtdbMng::instance(), &control.conditionDetail);
        }
    } else {
        control.conditionPassed = true;
    }

    // 命令时效校验（布局 17）：拦截因网络滞后、单平面迁移积压或游标回绕重放的过期遥控命令，防止误动作现场开关。
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 maxAgeMs = m_runtime.operTimeoutMs();
    if (command.CURRENTTIMETAG > 0 && maxAgeMs > 0 && (now - command.CURRENTTIMETAG) > maxAgeMs) {
        HtOperationLog expired;
        expired.ok = false;
        expired.timedOut = true;
        expired.LOCALID = m_runtime.nextOperationId();
        expired.CTRLSIGID = command.CTRLSIGNALID;
        expired.targetKind = command.targetKind;
        if (command.targetKind == control_target::ArpSet) {
            if (m_runtime.hasSetpoint(command.CTRLSIGNALID)) {
                expired.CTRLSIGNAME = m_runtime.setpoint(command.CTRLSIGNALID).YSSIGNALNAME;
            }
            const qint64 effType = control_type::isSetpoint(command.CONTROLTYPE)
                ? command.CONTROLTYPE
                : static_cast<qint64>(control_type::SetpointFloat);
            expired.CTRLTYPE = arpset_log::CtrlTypeBase + effType;
        } else if (m_runtime.hasControl(command.CTRLSIGNALID)) {
            const RtControl row = m_runtime.control(command.CTRLSIGNALID);
            expired.CTRLSIGNAME = row.CTRLSIGNALNAME;
            expired.CTRLTYPE = row.CONTROLTYPE;
        } else {
            expired.CTRLTYPE = command.CONTROLTYPE;
        }
        expired.OPERTYPE = command.OPERTYPE;
        expired.OPERVALUE = command.SETTINGVALUE;
        expired.STARTTIME = now;
        expired.OPERATORNAME = control.OPERATORNAME;
        expired.SUPERVISORNAME = control.SUPERVISORNAME;
        expired.ORIGSTATION = control.peerEndpoint.isEmpty()
            ? control.sourceName
            : truncateOperUtf8(control.sourceName + QStringLiteral(" [") + control.peerEndpoint
                                   + QLatin1Char(']'),
                               kMaxOperMsgBytes);
        expired.peerEndpoint = control.peerEndpoint;
        expired.OPERATIONRESULT = processText("遥控命令已过期，拒绝执行");
        expired.controlStep = command.controlStep;
        expired.ticketId = command.ticketId;
        expired.ticketItem = command.ticketItem;
        expired.requestId = command.requestId;
        recordOperation(expired);
        publishLog(expired, command.controlStep);
        return;
    }

    const bool isSetpointCmd = (command.targetKind == control_target::ArpSet)
        || control_type::isSetpoint(command.CONTROLTYPE)
        || (command.targetKind == control_target::Control
            && m_runtime.hasControl(command.CTRLSIGNALID)
            && control_type::isSetpoint(m_runtime.control(command.CTRLSIGNALID).CONTROLTYPE));

    // 开关遥控受理前保持零轮询窗口同步复核在线挂牌；高频遥设（ARPSET/设点）走 250ms 单调 TTL 缓存。
    // 若库瞬断则保留已有挂牌缓存不清空（从严不失防）。
    if (rawStep != control_phase::Cancel) {
        refreshSignsIfNeeded(!isSetpointCmd);
    }

    HtOperationLog log;
    switch (rawStep) {
    case control_phase::Idle:
        log = m_runtime.directExecute(control);
        break;
    case control_phase::Selected:
        log = m_runtime.select(control);
        break;
    case control_phase::Executing:
        log = m_runtime.execute(control);
        break;
    case control_phase::Cancel:
        log = m_runtime.cancel(control);
        break;
    default:
        return;
    }
    const qint64 step = log.controlStep != 0 ? log.controlStep : command.controlStep;
    const bool isVirtual = m_runtime.isVirtualTarget(command.targetKind, command.CTRLSIGNALID);
    bool sentDown = false;
    if (log.ok) {
        // 通过状态机的阶段交给前置（物理装置）或虚装置控制进程（VIRTUALFLAG=1）下发。
        rtdb::CommandValue down = command;
        if (!isVirtual && command.targetKind == control_target::Control
            && m_runtime.hasControl(command.CTRLSIGNALID)) {
            const qint64 rowType = m_runtime.control(command.CTRLSIGNALID).CONTROLTYPE;
            if (control_type::isSetpoint(command.CONTROLTYPE)
                && (control_type::isSetpoint(rowType)
                    || rowType == control_type::ModbusRegister)) {
                down.CONTROLTYPE = rowType;
            }
        }
        sentDown = isVirtual
            ? (rtdb::RtdbMng::instance().writeVirtualDown(down) == rtdb::kOk)
            : (rtdb::RtdbMng::instance().writeControlDown(down) == rtdb::kOk);
        if (!sentDown) {
            std::fprintf(stderr, "arp_scada: %s downlink queue is full\n",
                         isVirtual ? "virtual device" : "control");
            // SCADA-04：无条件中止并释放本次建立或推进的控制会话（含 Selected 阶段），
            // 并将入库操作日志改为真实拒绝原因，绝不锁死 15s 也绝不错记「选择成功」。
            m_runtime.abortSession(command.targetKind, command.CTRLSIGNALID);
            if (rawStep != control_phase::Cancel) {
                log.ok = false;
                log.OPERATIONRESULT =
                    isVirtual ? processText("虚装置下行队列满") : processText("遥控下行队列满");
            }
        }
    }
    bool suppressAudit = false;
    if (log.ok && sentDown && isSetpointCmd && rawStep == control_phase::Idle
        && command.source == rtdb::CommandSourceDispatch && m_dispatchDedup) {
        suppressAudit = m_dispatchDedup->shouldSuppressDirectLog(
            command.sourceChannel, command.targetKind, command.CTRLSIGNALID, command.SETTINGVALUE,
            m_monoClock.elapsed());
    } else if (m_dispatchDedup) {
        m_dispatchDedup->clearPendingConfirm(command.targetKind, command.CTRLSIGNALID);
    }
    if (!suppressAudit) {
        recordOperation(log);
    }
    // 给人机的结论：被拒（含会话超时、下行队列满）、撤销立即给；选择、执行下发了就等前置或虚装置的回执再给。
    if (!log.ok || command.controlStep == control_phase::Cancel) {
        publishLog(log, step);
    }
}

// 前置或虚装置的回执：执行的回执结束这条遥控（执行成功或装置拒绝）；选择的回执成功时只给人机结论
// （选择成功已在请求时记过），失败时结束会话并记「装置拒绝选择」；撤销的回执不再记（撤销在请求时已记、已给结论）。
void ScadaProcess::handleResult(const rtdb::ControlResult &result)
{
    if (result.controlStep == control_phase::Cancel) {
        return;
    }
    const bool deviceOk = result.resultCode == control_result::Success;
    const qint64 id = result.CTRLSIGNALID;
    const qint64 targetKind = result.targetKind;

    ControlSessionInfo session;
    const bool hasSession = m_runtime.controlSession(targetKind, id, &session);
    // SEAM-02：回执携带非零 requestId 时严格核对当前在途会话，拦截迟到旧回执误结案或误杀新会话；
    // result.requestId == 0 保持兼容旧前置/虚装置回执。
    if (result.requestId != 0) {
        if (!hasSession) {
            std::fprintf(stderr,
                         "arp_scada: ignored stale control result without active session "
                         "for (%lld,%lld) step=%lld requestId=%lld\n",
                         static_cast<long long>(targetKind), static_cast<long long>(id),
                         static_cast<long long>(result.controlStep),
                         static_cast<long long>(result.requestId));
            return;
        }
        if (session.requestId != 0 && result.requestId != session.requestId) {
            std::fprintf(stderr,
                         "arp_scada: ignored mismatched control result for (%lld,%lld) step=%lld: "
                         "result.requestId=%lld != session.requestId=%lld\n",
                         static_cast<long long>(targetKind), static_cast<long long>(id),
                         static_cast<long long>(result.controlStep),
                         static_cast<long long>(result.requestId),
                         static_cast<long long>(session.requestId));
            return;
        }
    }
    if (result.controlStep == control_phase::Selected) {
        if (!hasSession) {
            return;
        }
        if (deviceOk) {
            HtOperationLog selected;
            selected.ok = true;
            selected.CTRLSIGID = id;
            selected.targetKind = targetKind;
            selected.controlStep = control_phase::Selected;
            selected.ticketId = session.ticketId;
            selected.ticketItem = session.ticketItem;
            selected.requestId = session.requestId;
            selected.STARTTIME = result.CURRENTTIMETAG;
            selected.OPERATIONRESULT = processText("选择成功");
            selected.peerEndpoint = QString::fromUtf8(
                rtdb::utf8Field(result.peerEndpoint, sizeof(result.peerEndpoint)).c_str());
            selected.txFrame =
                rawFrameOf(result.txFrame, result.txFrameLen, sizeof(result.txFrame));
            selected.rxFrame =
                rawFrameOf(result.rxFrame, result.rxFrameLen, sizeof(result.rxFrame));
            publishLog(selected, control_phase::Selected);
            return;
        }
        ControlCommand control;
        control.CTRLSIGNALID = id;
        control.targetKind = targetKind;
        control.OPERTYPE = session.OPERTYPE;
        control.OPERATORNAME = session.OPERATORNAME;
        control.SUPERVISORNAME = session.SUPERVISORNAME;
        control.ticketId = session.ticketId;
        control.ticketItem = session.ticketItem;
        control.requestId = session.requestId;
        control.source = session.source;
        control.sourceChannel = session.sourceChannel;
        control.sourceName = session.sourceName;
        control.peerEndpoint = session.peerEndpoint;
        HtOperationLog log = m_runtime.cancel(control);
        if (log.ok) {
            log.ok = false;
            log.OPERATIONRESULT = processText("装置拒绝选择");
        }
        appendDeviceFrameTrace(&log, result);
        recordOperation(log);
        publishLog(log, control_phase::Selected);
        return;
    }
    HtOperationLog log = m_runtime.confirm(targetKind, id, deviceOk);
    appendDeviceFrameTrace(&log, result);
    const bool suppressed = m_dispatchDedup
        && m_dispatchDedup->consumeSuppressConfirm(targetKind, id) && deviceOk && log.ok;
    if (!suppressed) {
        recordOperation(log);
    }
    if (result.controlStep == control_phase::Executing
        || result.controlStep == control_phase::Idle) {
        publishLog(log, control_phase::Executing);
    }
}

// 一条遥控结论写进结果队列（source 为 scada）：带这条请求的编号、票号、结论文字与取证端点/帧摘要。
void ScadaProcess::publishLog(const HtOperationLog &log, qint64 step)
{
    rtdb::ControlResult outcome = rtdb::ControlResult();
    outcome.CTRLSIGNALID = log.CTRLSIGID;
    outcome.targetKind = log.targetKind;
    outcome.controlStep = log.controlStep != 0 ? log.controlStep : step;
    outcome.resultCode = log.ok ? control_result::Success
                                : (log.timedOut ? control_result::Timeout : control_result::Rejected);
    outcome.CURRENTTIMETAG = log.STARTTIME;
    outcome.source = rtdb::ControlResultSourceScada;
    outcome.ticketId = log.ticketId;
    outcome.ticketItem = log.ticketItem;
    outcome.requestId = log.requestId;
    rtdb::copyUtf8Field(std::string(log.OPERATIONRESULT.toUtf8().constData()), outcome.reason,
                        sizeof(outcome.reason));
    if (!log.peerEndpoint.isEmpty()) {
        rtdb::copyUtf8Field(std::string(log.peerEndpoint.toUtf8().constData()),
                            outcome.peerEndpoint, sizeof(outcome.peerEndpoint));
    }
    if (!log.txFrame.isEmpty()) {
        outcome.txFrameLen = rtdb::copyRawFrame(log.txFrame.constData(),
                                                static_cast<std::size_t>(log.txFrame.size()),
                                                outcome.txFrame, sizeof(outcome.txFrame));
    }
    if (!log.rxFrame.isEmpty()) {
        outcome.rxFrameLen = rtdb::copyRawFrame(log.rxFrame.constData(),
                                                static_cast<std::size_t>(log.rxFrame.size()),
                                                outcome.rxFrame, sizeof(outcome.rxFrame));
    }
    if (rtdb::RtdbMng::instance().writeControlResult(outcome) != rtdb::kOk) {
        std::fprintf(stderr, "arp_scada: control result queue is full, conclusion for %lld lost\n",
                     static_cast<long long>(log.CTRLSIGID));
    }
}

void ScadaProcess::recordEvents(const ScadaEvents &events)
{
    for (const HtCosLog &row : events.cos) {
        m_store.addCos(row);
        m_spoolDirty = true;
        trackSequence(row.LOCALID, &m_seqCos);
    }
    for (const HtSoeLog &row : events.soe) {
        m_store.addSoe(row);
        m_spoolDirty = true;
        trackSequence(row.LOCALID, &m_seqSoe);
    }
    for (const HtBreakLimitLog &row : events.limits) {
        m_store.addLimit(row);
        m_spoolDirty = true;
        trackSequence(row.LOCALID, &m_seqLimit);
    }
    for (const HtOperationLog &row : events.controls) {
        recordOperation(row);
        // 运行库结算的遥控（选择、执行超时）同样给人机一条结论。
        publishLog(row, row.controlStep);
    }
}

void ScadaProcess::recordOperation(const HtOperationLog &log)
{
    // 运行库给每条操作记录分配了 LOCALID；没有分配的（无效调用）不入库。
    if (log.LOCALID <= 0) {
        return;
    }
    m_store.addOperation(log);
    m_spoolDirty = true;
    trackSequence(log.LOCALID, &m_seqOper);
}

void ScadaProcess::trackSequence(qint64 localId, qint64 *current)
{
    if (localId > *current) {
        *current = localId;
    }
}

bool ScadaProcess::loadSpool(QString *error)
{
    if (m_options.spoolPath.isEmpty() || !QFile::exists(m_options.spoolPath)) {
        return true;
    }
    QFile file(m_options.spoolPath);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("cannot open %1").arg(m_options.spoolPath);
        return false;
    }
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    file.close();
    if (!document.isObject()) {
        *error = QStringLiteral("spool file is not a JSON object");
        return false;
    }
    const QJsonObject root = document.object();
    QList<ScadaEventStore::Statement> statements;
    if (!ScadaEventStore::fromJson(root[QStringLiteral("statements")].toArray(), &statements)) {
        *error = QStringLiteral("spool file holds a malformed statement");
        return false;
    }
    // 落地文件里记的序号可能比库里的新：没写进库的那部分序号也要留着，不能重排。
    const QJsonObject sequences = root[QStringLiteral("sequences")].toObject();
    m_seqCos = std::max(m_seqCos, sequences[QStringLiteral("cos")].toString().toLongLong());
    m_seqSoe = std::max(m_seqSoe, sequences[QStringLiteral("soe")].toString().toLongLong());
    m_seqLimit = std::max(m_seqLimit, sequences[QStringLiteral("limit")].toString().toLongLong());
    m_seqOper = std::max(m_seqOper, sequences[QStringLiteral("oper")].toString().toLongLong());
    // 上次进程可能在提交成功与删除落地文件之间被强杀：跳过库里已有该 LOCALID 的 INSERT，避免重放撞主键卡住。
    ScadaEventStore::filterCommitted(&statements, m_dbMaxCos, m_dbMaxSoe, m_dbMaxLimit,
                                     m_dbMaxOper);
    if (!statements.isEmpty()) {
        m_store.prepend(statements);
        m_spoolDirty = true;
        m_spoolFilePresent = true;
    } else {
        m_spoolFilePresent = true;
        removeSpool();
    }
    m_runtime.setSequences(m_seqCos, m_seqSoe, m_seqLimit, m_seqOper);
    return true;
}

void ScadaProcess::writeSpool()
{
    if (m_options.spoolPath.isEmpty() || m_store.pending() == 0) {
        return;
    }
    QJsonObject sequences;
    sequences[QStringLiteral("cos")] = QString::number(m_seqCos);
    sequences[QStringLiteral("soe")] = QString::number(m_seqSoe);
    sequences[QStringLiteral("limit")] = QString::number(m_seqLimit);
    sequences[QStringLiteral("oper")] = QString::number(m_seqOper);
    QJsonObject root;
    root[QStringLiteral("sequences")] = sequences;
    root[QStringLiteral("statements")] = m_store.toJson();
    // QSaveFile 先写临时文件再换名，进程在写的途中被杀，旧文件仍完整。
    QSaveFile file(m_options.spoolPath);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
        if (file.commit()) {
            m_spoolFilePresent = true;
        }
    }
}

void ScadaProcess::removeSpool()
{
    if (!m_spoolFilePresent || m_options.spoolPath.isEmpty()) {
        return;
    }
    if (QFile::exists(m_options.spoolPath)) {
        QFile::remove(m_options.spoolPath);
    }
    m_spoolFilePresent = false;
}

void ScadaProcess::flushEvents(bool forceSpool)
{
    if (m_seqCos != m_seqSavedCos || m_seqSoe != m_seqSavedSoe
        || m_seqLimit != m_seqSavedLimit || m_seqOper != m_seqSavedOper) {
        m_store.addSequences(m_seqCos, m_seqSoe, m_seqLimit, m_seqOper);
        m_spoolDirty = true;
        m_seqSavedCos = m_seqCos;
        m_seqSavedSoe = m_seqSoe;
        m_seqSavedLimit = m_seqLimit;
        m_seqSavedOper = m_seqOper;
    }
    if (m_store.pending() == 0) {
        removeSpool();
        m_spoolDirty = false;
        m_lastSpoolWriteMs = 0;
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!m_dbOk) {
        // 断库持续风暴期间按 500ms 节流重写落地文件，首次断库与退出收尾立即落盘。
        if (m_spoolDirty
            && (forceSpool || m_lastSpoolWriteMs == 0
                || (now - m_lastSpoolWriteMs) >= kOutageSpoolIntervalMs)) {
            writeSpool();
            m_lastSpoolWriteMs = now;
            m_spoolDirty = false;
        }
        if (!forceSpool && now - m_lastRetryMs < kReconnectIntervalMs) {
            return;
        }
        m_lastRetryMs = now;
        QString reconnectError;
        if (!connectDb(&reconnectError)) {
            return;
        }
        m_dbOk = true;
    }
    const int beforePending = m_store.pending();
    // 常规 tick 限制单次写库批次数避免阻塞 20ms 主循环；退出收尾（forceSpool）放开上限尽量清空。
    const int maxBatches = forceSpool ? 0 : kMaxFlushBatchesPerTick;
    QString error;
    if (m_store.flush(&m_db, &error, maxBatches)) {
        m_dbOk = true;
        if (m_store.pending() == 0) {
            removeSpool();
            m_lastSpoolWriteMs = 0;
            m_spoolDirty = false;
        } else if (forceSpool || m_lastSpoolWriteMs == 0
                   || (now - m_lastSpoolWriteMs) >= kOutageSpoolIntervalMs) {
            // 正常写库仍有积压时同样按 500ms 节流落盘，避免告警风暴期间每 tick 全量 fsync。
            writeSpool();
            m_lastSpoolWriteMs = now;
            m_spoolDirty = false;
        }
        return;
    }
    const bool wasDbOk = m_dbOk;
    if (wasDbOk) {
        std::fprintf(stderr, "arp_scada: database write failed, events kept in memory: %s\n",
                     utf8(error).c_str());
    }
    m_dbOk = false;
    m_lastRetryMs = QDateTime::currentMSecsSinceEpoch();
    // 首次断库、部分批次成功需删去已入库行、进程退出或超过节流间隔时立即落盘。
    if (wasDbOk || forceSpool || m_store.pending() < beforePending || m_lastSpoolWriteMs == 0
        || (now - m_lastSpoolWriteMs) >= kOutageSpoolIntervalMs) {
        writeSpool();
        m_lastSpoolWriteMs = now;
        m_spoolDirty = false;
    }
}

}  // namespace scada
}  // namespace arp
