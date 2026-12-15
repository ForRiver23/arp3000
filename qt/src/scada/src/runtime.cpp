#include "cxx11.h"
#include "arp/scada/quality.h"
#include "arp/scada/runtime.h"

#include <QDateTime>
#include <QHash>
#include <QSet>
#include <QStringList>
#include <QTimer>

#include <cmath>
#include <set>
#include <utility>
#include <vector>

namespace arp {
namespace scada {
namespace {

qint64 secondsToMs(qint64 seconds)
{
    if (seconds <= 0) {
        return 0;
    }
    const qint64 cap = 86400LL * 365;
    if (seconds > cap) {
        seconds = cap;
    }
    return seconds * 1000;
}

qint64 msecOf(qint64 timeMs)
{
    if (timeMs <= 0) {
        return 0;
    }
    return timeMs % 1000;
}

bool alarmMaskOn(qint64 mask, int bit)
{
    return (mask & bit) != 0;
}

double limitOf(const RtAnalog& row, int zone)
{
    switch (zone) {
    case break_limit::Top:
        return row.ALARMTOP;
    case break_limit::Bottom:
        return row.ALARMBOTTOM;
    case break_limit::HiTop:
        return row.ALARMHITOP;
    case break_limit::LowBottom:
        return row.ALARMLOWBOTTOM;
    case break_limit::Change:
        return row.ALARMCHANGEVALUE;
    default:
        return 0.0;
    }
}

int rawZone(const RtAnalog& row, double value)
{
    if (alarmMaskOn(row.ALARMAVAILBLE, analog_alarm_mask::HiTop) && value >= row.ALARMHITOP) {
        return break_limit::HiTop;
    }
    if (alarmMaskOn(row.ALARMAVAILBLE, analog_alarm_mask::LowBottom) && value <= row.ALARMLOWBOTTOM) {
        return break_limit::LowBottom;
    }
    if (alarmMaskOn(row.ALARMAVAILBLE, analog_alarm_mask::Top) && value >= row.ALARMTOP) {
        return break_limit::Top;
    }
    if (alarmMaskOn(row.ALARMAVAILBLE, analog_alarm_mask::Bottom) && value <= row.ALARMBOTTOM) {
        return break_limit::Bottom;
    }
    return break_limit::Normal;
}

int stableZone(const RtAnalog& row, double value, qint64 previous)
{
    const int zone = rawZone(row, value);
    if (previous == break_limit::HiTop
        && alarmMaskOn(row.ALARMAVAILBLE, analog_alarm_mask::HiTop)
        && row.ALARMHITOPDEATH > 0.0 && value < row.ALARMHITOP
        && value >= row.ALARMHITOP - row.ALARMHITOPDEATH) {
        return break_limit::HiTop;
    }
    if (previous == break_limit::Top && zone != break_limit::HiTop
        && alarmMaskOn(row.ALARMAVAILBLE, analog_alarm_mask::Top)
        && row.ALARMTOPDEATH > 0.0
        && value < row.ALARMTOP && value >= row.ALARMTOP - row.ALARMTOPDEATH) {
        return break_limit::Top;
    }
    if (previous == break_limit::LowBottom
        && alarmMaskOn(row.ALARMAVAILBLE, analog_alarm_mask::LowBottom)
        && row.ALARMLOWBOTTOMDEATH > 0.0 && value > row.ALARMLOWBOTTOM
        && value <= row.ALARMLOWBOTTOM + row.ALARMLOWBOTTOMDEATH) {
        return break_limit::LowBottom;
    }
    if (previous == break_limit::Bottom && zone != break_limit::LowBottom
        && alarmMaskOn(row.ALARMAVAILBLE, analog_alarm_mask::Bottom)
        && row.ALARMBOTTOMDEATH > 0.0
        && value > row.ALARMBOTTOM && value <= row.ALARMBOTTOM + row.ALARMBOTTOMDEATH) {
        return break_limit::Bottom;
    }
    return zone;
}

void noteDeadline(qint64 candidate, qint64* best)
{
    if (candidate < 0) {
        return;
    }
    if (*best < 0 || candidate < *best) {
        *best = candidate;
    }
}

QString ctrlText(const char* source)
{
    return ScadaRuntime::tr(source);
}

bool signBansOper(qint64 banType, qint64 operType)
{
    if (banType == sign_ban_type::None) {
        return false;
    }
    if (banType == sign_ban_type::Close) {
        return operType == oper_type::Close;
    }
    if (banType == sign_ban_type::Open) {
        return operType == oper_type::Trip;
    }
    // All(3) 或未知非零值：从严一律禁止。
    return true;
}

const int kMaxOperTextBytes = 300;

QString truncateUtf8Bytes(const QString& text, int maxBytes)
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

void appendNoteText(QString* target, const QString& extra)
{
    if (extra.isEmpty()) {
        return;
    }
    if (target->isEmpty()) {
        *target = extra;
    } else {
        *target += ScadaRuntime::tr("；") + extra;
    }
}

// 放行时的说明（五防不可用、按设置允许）记在 OPERATIONMSG 前面，票号接在后面。
HtOperationLog withNote(HtOperationLog log, const QString& note)
{
    if (!note.isEmpty()) {
        log.OPERATIONMSG = log.OPERATIONMSG.isEmpty()
            ? note
            : note + ScadaRuntime::tr("；") + log.OPERATIONMSG;
        log.OPERATIONMSG = truncateUtf8Bytes(log.OPERATIONMSG, kMaxOperTextBytes);
    }
    return log;
}

// 票内遥控在 OPERATIONMSG 里记票号与项号（HTOPERATIONLOG 没有票号列）；单项遥控为空。
QString ticketText(qint64 ticketId, qint64 ticketItem)
{
    if (ticketId == 0) {
        return QString();
    }
    return ScadaRuntime::tr("操作票 %1 第 %2 项").arg(ticketId).arg(ticketItem);
}

// 来源没填的按本站人机（实时库布局 13 以前的写法）。
qint64 normalizedSource(qint64 source)
{
    return source == command_source::Unknown ? static_cast<qint64>(command_source::LocalHmi)
                                             : source;
}

// 发令来源，写 HTOPERATIONLOG.ORIGSTATION：调度来的写「调度：通道名」（没有名字时「调度通道 N」），
// 本站人机、操作票、自动控制后面括注发令的工作站/模块名；当 peerEndpoint 非空时附加网络地址/OA，
// 保持不超过表列 VARCHAR2(300) 上限。peerEndpoint 为空时保持与既有格式完全一致。
QString origStationOf(qint64 source, qint64 channel, const QString& name,
                      const QString& peerEndpoint = QString())
{
    QString text;
    if (source == command_source::Dispatch) {
        text = name.isEmpty() ? ScadaRuntime::tr("调度通道 %1").arg(channel)
                              : ScadaRuntime::tr("调度：%1").arg(name);
        if (!peerEndpoint.isEmpty()) {
            text += QStringLiteral(" [") + peerEndpoint + QLatin1Char(']');
        }
        return truncateUtf8Bytes(text, kMaxOperTextBytes);
    }
    QString kind;
    if (source == command_source::Auto) {
        kind = ctrlText("自动控制");
    } else if (source == command_source::MaintDebug) {
        kind = ctrlText("调试对点");
    } else {
        kind = source == command_source::Ticket ? ctrlText("操作票") : ctrlText("本站人机");
    }
    if (peerEndpoint.isEmpty()) {
        text = name.isEmpty() ? kind : ScadaRuntime::tr("%1（%2）").arg(kind, name);
    } else if (name.isEmpty()) {
        text = ScadaRuntime::tr("%1（%2）").arg(kind, peerEndpoint);
    } else {
        text = ScadaRuntime::tr("%1（%2 %3）").arg(kind, name, peerEndpoint);
    }
    return truncateUtf8Bytes(text, kMaxOperTextBytes);
}

struct TargetKey {
    qint64 targetKind;
    qint64 id;

    TargetKey()
        : targetKind(control_target::Control)
        , id(0)
    {
    }
    TargetKey(qint64 k, qint64 i)
        : targetKind(k)
        , id(i)
    {
    }
    bool operator==(const TargetKey& other) const
    {
        return targetKind == other.targetKind && id == other.id;
    }
};

inline uint qHash(const TargetKey& key, uint seed = 0)
{
    return ::qHash(key.id, seed) ^ (::qHash(key.targetKind, seed) * 2654435761u);
}

qint64 effectiveArpSetType(qint64 commandControlType)
{
    return (commandControlType >= 0 && control_type::isSetpoint(commandControlType))
        ? commandControlType
        : static_cast<qint64>(control_type::SetpointFloat);
}

void appendEvents(ScadaEvents* to, const ScadaEvents& from)
{
    to->cos += from.cos;
    to->soe += from.soe;
    to->limits += from.limits;
    to->controls += from.controls;
    to->updatedDigitals += from.updatedDigitals;
    to->updatedAnalogs += from.updatedAnalogs;
}

}  // namespace

class ScadaRuntime::Private {
public:
    struct DelayedCos {
        qint64 deadlineMs = 0;
        HtCosLog log;
    };
    struct DelayedSoe {
        qint64 deadlineMs = 0;
        HtSoeLog log;
    };
    struct DigitalSlot {
        RtDigital row;
        bool seen = false;
        qint64 lastAcceptMs = 0;
        bool alwaysFired = false;
        bool debounceOn = false;
        qint64 debounceValue = 0;
        qint64 debounceTimeMs = 0;
        qint64 debounceDeadlineMs = 0;
        bool debounceSoe = false;
        QVector<DelayedCos> delayedCos;
        QVector<DelayedSoe> delayedSoe;
        // 本点在定时索引里的键（最早到期的毫秒），-1 表示不在索引里。
        qint64 dueMs = -1;
    };
    struct AnalogSlot {
        RtAnalog row;
        bool seen = false;
        bool delayOn = false;
        int delayZone = break_limit::Normal;
        qint64 delayDeadlineMs = 0;
        qint64 violationStartMs = 0;
        double violationPeakValue = 0.0;
        bool hasViolationPeak = false;
        qint64 dueMs = -1;
    };
    struct Session {
        qint64 CTRLSIGNALID = 0;
        qint64 targetKind = control_target::Control;
        QString CTRLSIGNAME;
        qint64 CTRLTYPE = 0;
        // 原始控制类型（供设点阶段判断，ARPSET 时 CTRLTYPE 存 200+effectiveType，rawControlType 存 4/5/6）。
        qint64 rawControlType = 0;
        qint64 OPERTYPE = 0;
        double OPERVALUE = 0;
        int phase = control_phase::Idle;
        qint64 deadlineMs = 0;
        // 最近一次命令（选择或执行）带来的人名与操作票，前置回执、超时的记录照写。
        QString OPERATORNAME;
        QString SUPERVISORNAME;
        qint64 ticketId = 0;
        qint64 ticketItem = 0;
        qint64 requestId = 0;
        // 开会话的命令的来源（来源没填的已按本站人机）：执行、撤销要同一来源，记录写 ORIGSTATION。
        qint64 source = command_source::LocalHmi;
        qint64 sourceChannel = 0;
        QString sourceName;
        QString peerEndpoint;
    };

    explicit Private(ScadaRuntime* owner);

    qint64 nowMs() const;
    void setNowMs(qint64 ms);
    void useSystemClock();
    qint64 operTimeoutMs() const;
    void reschedule();
    qint64 earliest() const;
    qint64 digitalDeadline(const DigitalSlot& slot) const;
    void scheduleDigital(qint64 id, DigitalSlot& slot);
    void scheduleAnalog(qint64 id, AnalogSlot& slot);
    void pollDigital(DigitalSlot& slot, qint64 now, ScadaEvents* events);
    void pollAnalog(AnalogSlot& slot, qint64 now, ScadaEvents* events);

    void setDigital(const RtDigital& row);
    void reconfigureDigital(const RtDigital& row);
    bool hasDigital(qint64 id) const;
    RtDigital digital(qint64 id) const;
    bool digitalRuntimeState(qint64 id, qint64* realValue, qint64* status, qint64* timeTag) const;
    void indexDigitalLink(qint64 yxId, qint64 ctrlId);
    void unindexDigitalLink(qint64 yxId, qint64 ctrlId);
    qint64 linkedDigitalId(qint64 ctrlId) const;
    DigitalUpdateResult applyDigital(qint64 id, const DigitalSample& sample);

    void setAnalog(const RtAnalog& row);
    void reconfigureAnalog(const RtAnalog& row);
    bool hasAnalog(qint64 id) const;
    RtAnalog analog(qint64 id) const;
    bool analogRuntimeState(qint64 id, double* realValue, qint64* status, qint64* timeTag,
                            qint64* breakLimit) const;
    AnalogUpdateResult applyAnalog(qint64 id, const AnalogSample& sample);
    void removePoint(bool analog, qint64 id);

    void setControl(const RtControl& row);
    bool hasControl(qint64 id) const;
    RtControl control(qint64 id) const;
    void setSetpoint(const ArpSet& row);
    bool hasSetpoint(qint64 id) const;
    ArpSet setpoint(qint64 id) const;
    bool isVirtualUnit(qint64 unitId, qint64 unitModelId) const;
    bool isVirtualTarget(qint64 targetKind, qint64 id) const;
    bool resolveTarget(qint64 targetKind, qint64 id, qint64 commandControlType, RtControl* viewOut,
                       bool* isArpSetOut, bool* isVirtualOut) const;
    HtOperationLog select(const ControlCommand& command);
    HtOperationLog execute(const ControlCommand& command);
    HtOperationLog directExecute(const ControlCommand& command);
    HtOperationLog cancel(const ControlCommand& command);
    HtOperationLog confirm(qint64 targetKind, qint64 id, bool deviceOk);
    bool abortSession(qint64 targetKind, qint64 id);
    int controlPhase(qint64 targetKind, qint64 id) const;
    bool controlSession(qint64 targetKind, qint64 id, ControlSessionInfo* out) const;
    void clearControlSessions();

    ScadaEvents poll();

    ScadaRuntime* self;
    QTimer* tick;
    bool manualClock;
    qint64 manualNow;
    qint64 operTimeoutOverrideMs;
    SysInfo sys;
    QHash<qint64, DigitalSlot> digitals;
    // RTDIGITAL.LINKCTRLID -> 已排序的 YXSIGNALID 列表，供遥控位置遥信回填与 NEEDCHECKSTATE 校验 O(1) 反查。
    QHash<qint64, QVector<qint64>> ctrlToDigitals;
    QHash<qint64, AnalogSlot> analogs;
    QHash<qint64, RtControl> controlRows;
    QHash<qint64, ArpSet> setpointRows;
    QSet<qint64> virtualModels;
    QHash<qint64, qint64> unitToModel;
    QHash<qint64, RtUnit> units;
    QHash<qint64, CfgBay> bays;
    QHash<qint64, CfgEquip> equips;
    QHash<qint64, CfgSignModel> signModels;
    QVector<ActiveSign> activeSigns;
    WfVerifyCallback wfVerifier;
    QHash<TargetKey, Session> sessions;
    // 定时索引：(到期毫秒, 点号)。有防抖、告警延迟或长期不变定时的点各占一项，键是它最早的
    // 到期时间。改动一个点后只重算这一个点，所以排定时和 poll 都不用遍历全部点。
    std::set<std::pair<qint64, qint64>> digitalDue;
    std::set<std::pair<qint64, qint64>> analogDue;
    // QTimer 当前对准的到期时间，-1 表示没有启动。到期时间没变就不重启定时器。
    qint64 armedMs;
    // 定时器触发时结算出的事件，留到下一次 poll 一起返回，不丢。
    ScadaEvents carried;
    qint64 cosSeq;
    qint64 soeSeq;
    qint64 limitSeq;
    qint64 operSeq;

private:
    void acceptDigital(DigitalSlot& slot, qint64 value, qint64 when, bool soe, QVector<HtCosLog>* cosOut,
        QVector<HtSoeLog>* soeOut, bool* valueChanged);
    void considerLimit(AnalogSlot& slot, qint64 when, QVector<HtBreakLimitLog>* out);
    void commitZone(AnalogSlot& slot, int zone, qint64 when, QVector<HtBreakLimitLog>* out);
    HtBreakLimitLog makeLimit(const AnalogSlot& slot, int type, qint64 start, qint64 end, qint64 recovered,
        double breakValue, double recoverValue) ;
    // 拒绝原因；五防拒绝时 detail 给出写进 OPERATIONMSG 的说明（违反的规则），其余拒绝不动它。
    // 五防不可用而按设置放行时，note 给出写进 OPERATIONMSG 的说明（这时不拒绝）。
    QString rejectReason(const RtControl& row, const ControlCommand& command, bool isArpSet,
        bool isVirtual, QString* detail, QString* note) const;
    QString signVerdict(const RtControl& row, const ControlCommand& command, QString* detail) const;
    QString bayWfLockVerdict(const RtControl& row, bool isArpSet, QString* detail,
        QString* note) const;
    QString wfVerdict(const RtControl& row, const ControlCommand& command, QString* detail,
        QString* note) const;
    int remoteLocalPosition() const;
    QString remoteLocalVerdict(const ControlCommand& command) const;
    static bool sameSource(const Session& session, const ControlCommand& command);
    HtOperationLog rejectOper(const RtControl& row, const ControlCommand& command, bool isArpSet,
        const QString& reason, const QString& detail, qint64 when);
    bool takeExpired(const TargetKey& key, qint64 when, HtOperationLog* out);
    HtOperationLog makeOper(const RtControl* row, const ControlCommand& command, bool isArpSet,
        bool ok, const QString& result, qint64 when);
    HtOperationLog makeSessionOper(const Session& session, bool ok, const QString& result, qint64 when);
};

ScadaRuntime::Private::Private(ScadaRuntime* owner)
    : self(owner)
    , tick(new QTimer(owner))
    , manualClock(false)
    , manualNow(0)
    , operTimeoutOverrideMs(-1)
    , armedMs(-1)
    , cosSeq(0)
    , soeSeq(0)
    , limitSeq(0)
    , operSeq(0)
{
    tick->setSingleShot(true);
    tick->setTimerType(Qt::PreciseTimer);
    QObject::connect(tick, &QTimer::timeout, owner, [owner]() { owner->onTick(); });
}

qint64 ScadaRuntime::Private::nowMs() const
{
    if (manualClock) {
        return manualNow;
    }
    return QDateTime::currentMSecsSinceEpoch();
}

void ScadaRuntime::Private::setNowMs(qint64 ms)
{
    manualClock = true;
    manualNow = ms;
    tick->stop();
    armedMs = -1;
}

void ScadaRuntime::Private::useSystemClock()
{
    manualClock = false;
    reschedule();
}

qint64 ScadaRuntime::Private::operTimeoutMs() const
{
    if (operTimeoutOverrideMs >= 0) {
        return operTimeoutOverrideMs;
    }
    return secondsToMs(sys.OPERTIMEOUT);
}

qint64 ScadaRuntime::Private::digitalDeadline(const DigitalSlot& slot) const
{
    qint64 best = -1;
    if (slot.debounceOn) {
        noteDeadline(slot.debounceDeadlineMs, &best);
    }
    for (int i = 0; i < slot.delayedCos.size(); ++i) {
        noteDeadline(slot.delayedCos.at(i).deadlineMs, &best);
    }
    for (int i = 0; i < slot.delayedSoe.size(); ++i) {
        noteDeadline(slot.delayedSoe.at(i).deadlineMs, &best);
    }
    if (slot.seen && slot.row.ALWAYSONOFF != 0 && !slot.alwaysFired) {
        qint64 hold = 0;
        if (slot.row.REALVALUE == yx_value::Open) {
            hold = secondsToMs(slot.row.OPENALWAYSONOFF);
        } else if (slot.row.REALVALUE == yx_value::Close) {
            hold = secondsToMs(slot.row.CLOSEALWAYSONOFF);
        }
        if (hold > 0) {
            noteDeadline(slot.lastAcceptMs + hold, &best);
        }
    }
    return best;
}

void ScadaRuntime::Private::scheduleDigital(qint64 id, DigitalSlot& slot)
{
    const qint64 due = digitalDeadline(slot);
    if (due == slot.dueMs) {
        return;
    }
    if (slot.dueMs >= 0) {
        digitalDue.erase(std::make_pair(slot.dueMs, id));
    }
    slot.dueMs = due;
    if (due >= 0) {
        digitalDue.insert(std::make_pair(due, id));
    }
}

void ScadaRuntime::Private::scheduleAnalog(qint64 id, AnalogSlot& slot)
{
    const qint64 due = slot.delayOn && slot.delayDeadlineMs >= 0 ? slot.delayDeadlineMs : -1;
    if (due == slot.dueMs) {
        return;
    }
    if (slot.dueMs >= 0) {
        analogDue.erase(std::make_pair(slot.dueMs, id));
    }
    slot.dueMs = due;
    if (due >= 0) {
        analogDue.insert(std::make_pair(due, id));
    }
}

qint64 ScadaRuntime::Private::earliest() const
{
    qint64 best = -1;
    if (!digitalDue.empty()) {
        noteDeadline(digitalDue.begin()->first, &best);
    }
    if (!analogDue.empty()) {
        noteDeadline(analogDue.begin()->first, &best);
    }
    // 进行中的遥控只有几个，直接看。
    for (auto it = sessions.constBegin(); it != sessions.constEnd(); ++it) {
        noteDeadline(it.value().deadlineMs, &best);
    }
    return best;
}

void ScadaRuntime::Private::reschedule()
{
    if (manualClock) {
        tick->stop();
        armedMs = -1;
        return;
    }
    const qint64 next = earliest();
    if (next < 0) {
        tick->stop();
        armedMs = -1;
        return;
    }
    if (next == armedMs && tick->isActive()) {
        return;
    }
    qint64 wait = next - nowMs();
    if (wait < 0) {
        wait = 0;
    }
    if (wait > 2000000000LL) {
        wait = 2000000000LL;
    }
    tick->start(static_cast<int>(wait));
    armedMs = next;
}

void ScadaRuntime::Private::indexDigitalLink(qint64 yxId, qint64 ctrlId)
{
    if (yxId <= 0 || ctrlId <= 0) {
        return;
    }
    QVector<qint64>& ids = ctrlToDigitals[ctrlId];
    for (int i = 0; i < ids.size(); ++i) {
        if (ids.at(i) == yxId) {
            return;
        }
        if (ids.at(i) > yxId) {
            ids.insert(i, yxId);
            return;
        }
    }
    ids.append(yxId);
}

void ScadaRuntime::Private::unindexDigitalLink(qint64 yxId, qint64 ctrlId)
{
    if (yxId <= 0 || ctrlId <= 0) {
        return;
    }
    auto it = ctrlToDigitals.find(ctrlId);
    if (it == ctrlToDigitals.end()) {
        return;
    }
    QVector<qint64>& ids = it.value();
    const int idx = ids.indexOf(yxId);
    if (idx >= 0) {
        ids.removeAt(idx);
    }
    if (ids.isEmpty()) {
        ctrlToDigitals.erase(it);
    }
}

qint64 ScadaRuntime::Private::linkedDigitalId(qint64 ctrlId) const
{
    if (ctrlId <= 0) {
        return 0;
    }
    const auto it = ctrlToDigitals.constFind(ctrlId);
    if (it == ctrlToDigitals.constEnd() || it.value().isEmpty()) {
        return 0;
    }
    return it.value().first();
}

void ScadaRuntime::Private::setDigital(const RtDigital& row)
{
    if (row.YXSIGNALID <= 0) {
        return;
    }
    const auto old = digitals.constFind(row.YXSIGNALID);
    if (old != digitals.constEnd()) {
        if (old.value().dueMs >= 0) {
            digitalDue.erase(std::make_pair(old.value().dueMs, row.YXSIGNALID));
        }
        unindexDigitalLink(row.YXSIGNALID, old.value().row.LINKCTRLID);
    }
    DigitalSlot slot;
    slot.row = row;
    slot.seen = row.CURRENTTIMETAG != 0;
    slot.lastAcceptMs = slot.seen ? row.CURRENTTIMETAG : 0;
    DigitalSlot& stored = digitals.insert(row.YXSIGNALID, slot).value();
    indexDigitalLink(row.YXSIGNALID, row.LINKCTRLID);
    scheduleDigital(row.YXSIGNALID, stored);
    reschedule();
}

// 在线改了配置（改库）以后：配置列换成新的，运行中的状态留着——值、上次值、差值、品质、时标、
// 异常次数、置数值（运行库改的就是这几列），以及防抖、告警延迟、延迟中的变位和 SOE。
// 不留就会在下一个现场值进来时按库里的旧值算变位，或者丢掉还没到时的延迟告警。
void ScadaRuntime::Private::reconfigureDigital(const RtDigital& row)
{
    auto it = digitals.find(row.YXSIGNALID);
    if (it == digitals.end()) {
        setDigital(row);
        return;
    }
    DigitalSlot& slot = it.value();
    if (slot.row.LINKCTRLID != row.LINKCTRLID) {
        unindexDigitalLink(row.YXSIGNALID, slot.row.LINKCTRLID);
        indexDigitalLink(row.YXSIGNALID, row.LINKCTRLID);
    }
    RtDigital fresh = row;
    fresh.REALVALUE = slot.row.REALVALUE;
    fresh.VALUEOLD = slot.row.VALUEOLD;
    fresh.DVALUE = slot.row.DVALUE;
    fresh.STATUS = slot.row.STATUS;
    fresh.CURRENTTIMETAG = slot.row.CURRENTTIMETAG;
    fresh.ABNORMALTIMES = slot.row.ABNORMALTIMES;
    fresh.SETVALUE = slot.row.SETVALUE;
    slot.row = fresh;
    scheduleDigital(row.YXSIGNALID, slot);
    reschedule();
}

void ScadaRuntime::Private::removePoint(bool analog, qint64 id)
{
    if (analog) {
        const auto it = analogs.constFind(id);
        if (it != analogs.constEnd() && it.value().dueMs >= 0) {
            analogDue.erase(std::make_pair(it.value().dueMs, id));
        }
        analogs.remove(id);
    } else {
        const auto it = digitals.constFind(id);
        if (it != digitals.constEnd()) {
            if (it.value().dueMs >= 0) {
                digitalDue.erase(std::make_pair(it.value().dueMs, id));
            }
            unindexDigitalLink(id, it.value().row.LINKCTRLID);
        }
        digitals.remove(id);
    }
    reschedule();
}

bool ScadaRuntime::Private::hasDigital(qint64 id) const
{
    return digitals.contains(id);
}

RtDigital ScadaRuntime::Private::digital(qint64 id) const
{
    const auto it = digitals.constFind(id);
    if (it == digitals.constEnd()) {
        return RtDigital();
    }
    return it.value().row;
}

bool ScadaRuntime::Private::digitalRuntimeState(qint64 id, qint64* realValue, qint64* status,
                                                qint64* timeTag) const
{
    const auto it = digitals.constFind(id);
    if (it == digitals.constEnd()) {
        return false;
    }
    const RtDigital& row = it.value().row;
    if (realValue != nullptr) {
        *realValue = row.REALVALUE;
    }
    if (status != nullptr) {
        *status = row.STATUS;
    }
    if (timeTag != nullptr) {
        *timeTag = row.CURRENTTIMETAG;
    }
    return true;
}

void ScadaRuntime::Private::acceptDigital(DigitalSlot& slot, qint64 value, qint64 when, bool soe,
    QVector<HtCosLog>* cosOut, QVector<HtSoeLog>* soeOut, bool* valueChanged)
{
    RtDigital& row = slot.row;
    const bool changed = slot.seen && row.REALVALUE != value;
    if (!slot.seen) {
        row.VALUEOLD = value;
        row.REALVALUE = value;
        row.DVALUE = 0;
        slot.seen = true;
    } else if (changed) {
        row.DVALUE = value - row.REALVALUE;
        row.VALUEOLD = row.REALVALUE;
        row.REALVALUE = value;
        slot.alwaysFired = false;
        if (valueChanged) {
            *valueChanged = true;
        }
    }
    const qint64 deadlineBase = manualClock ? when : nowMs();
    row.CURRENTTIMETAG = when;
    slot.lastAcceptMs = deadlineBase;
    if ((row.STATUS & quality::Substituted) != 0) {
        row.SETVALUE = value;
    }

    const bool suppress = quality::suppressesAlarm(row.STATUS) || row.FILTERALARMONFLAG != 0;
    const bool suppressCos = suppress || row.FILTERCOS != 0;
    const bool suppressSoe = suppress || row.FILTERSOE != 0;
    qint64 delayMs = 0;
    if (row.DELAYALARMONFLAG != 0) {
        delayMs = secondsToMs(row.ALARMDELAYTIMER);
    }

    if (changed && !suppressCos) {
        HtCosLog log;
        log.LOCALID = ++cosSeq;
        log.YXID = row.YXSIGNALID;
        log.YXNAME = row.YXSIGNALNAME;
        log.OLDVALUE = row.VALUEOLD;
        log.NEWVALUE = row.REALVALUE;
        log.STARTTIME = when;
        log.MSEC = msecOf(when);
        log.SITEID = row.SITEID;
        log.BAYID = row.BAYID;
        log.EQUIPID = row.EQUIPID;
        if (delayMs > 0) {
            DelayedCos delayed;
            delayed.deadlineMs = deadlineBase + delayMs;
            delayed.log = log;
            slot.delayedCos.append(delayed);
        } else if (cosOut) {
            cosOut->append(log);
        }
    }
    if (soe && !suppressSoe) {
        HtSoeLog log;
        log.LOCALID = ++soeSeq;
        log.YXID = row.YXSIGNALID;
        log.YXNAME = row.YXSIGNALNAME;
        log.VALUETYPE = value;
        log.EVENTNAME = (value == yx_value::Close) ? row.ALARMCLOSEMSG : row.ALARMOPENMSG;
        log.STARTTIME = when;
        log.STARTMS = msecOf(when);
        log.SITEID = row.SITEID;
        log.BAYID = row.BAYID;
        log.EQUIPID = row.EQUIPID;
        if (delayMs > 0) {
            DelayedSoe delayed;
            delayed.deadlineMs = deadlineBase + delayMs;
            delayed.log = log;
            slot.delayedSoe.append(delayed);
        } else if (soeOut) {
            soeOut->append(log);
        }
    }
}

DigitalUpdateResult ScadaRuntime::Private::applyDigital(qint64 id, const DigitalSample& sample)
{
    DigitalUpdateResult out;
    auto it = digitals.find(id);
    if (it == digitals.end()) {
        return out;
    }
    DigitalSlot& slot = it.value();
    RtDigital& row = slot.row;
    out.found = true;
    const qint64 when = sample.timeMs > 0 ? sample.timeMs : nowMs();
    // SCADA-03：迟到的历史时标 SOE（when < 当前断面最新时标）仅补记 HTSOELOG，
    // 绝不回滚覆盖更新时标的当前 REALVALUE / STATUS / CURRENTTIMETAG，也不造假反向 COS。
    if (sample.soe && slot.seen && row.CURRENTTIMETAG > 0 && when < row.CURRENTTIMETAG) {
        const qint64 soeStatus = sample.hasStatus ? quality::merge(row.STATUS, sample.STATUS)
                                                  : row.STATUS;
        if (!sample.hasValue || quality::blocksValue(soeStatus)) {
            out.row = row;
            return out;
        }
        qint64 value = sample.REALVALUE;
        if (row.TYPE == 0 && (row.PROPERTY & signal_property::Reverse) != 0
            && (soeStatus & quality::Substituted) == 0) {
            if (value == yx_value::Open) {
                value = yx_value::Close;
            } else if (value == yx_value::Close) {
                value = yx_value::Open;
            }
        }
        const bool suppress = quality::suppressesAlarm(soeStatus) || row.FILTERALARMONFLAG != 0;
        const bool suppressSoe = suppress || row.FILTERSOE != 0;
        if (!suppressSoe) {
            HtSoeLog log;
            log.LOCALID = ++soeSeq;
            log.YXID = row.YXSIGNALID;
            log.YXNAME = row.YXSIGNALNAME;
            log.VALUETYPE = value;
            log.EVENTNAME = (value == yx_value::Close) ? row.ALARMCLOSEMSG : row.ALARMOPENMSG;
            log.STARTTIME = when;
            log.STARTMS = msecOf(when);
            log.SITEID = row.SITEID;
            log.BAYID = row.BAYID;
            log.EQUIPID = row.EQUIPID;
            qint64 delayMs = 0;
            if (row.DELAYALARMONFLAG != 0) {
                delayMs = secondsToMs(row.ALARMDELAYTIMER);
            }
            if (delayMs > 0) {
                const qint64 deadlineBase = manualClock ? when : nowMs();
                DelayedSoe delayed;
                delayed.deadlineMs = deadlineBase + delayMs;
                delayed.log = log;
                slot.delayedSoe.append(delayed);
                scheduleDigital(id, slot);
                reschedule();
            } else {
                out.soe.append(log);
            }
        }
        out.row = row;
        return out;
    }

    const qint64 oldStatus = row.STATUS;
    if (sample.hasStatus) {
        row.STATUS = quality::merge(row.STATUS, sample.STATUS);
    }
    if (quality::enteredBlockedValue(oldStatus, row.STATUS)) {
        row.ABNORMALTIMES += 1;
    }

    if (!sample.hasValue || quality::blocksValue(row.STATUS)) {
        if (sample.hasValue && quality::blocksValue(row.STATUS)) {
            slot.debounceOn = false;
        }
        row.CURRENTTIMETAG = when;
        out.row = row;
        scheduleDigital(id, slot);
        reschedule();
        return out;
    }

    // 单点遥信极性取反（RTDIGITAL.PROPERTY 0x20）：只对现场原始采集值反转，人工置数不反转。
    qint64 value = sample.REALVALUE;
    if (row.TYPE == 0 && (row.PROPERTY & signal_property::Reverse) != 0
        && (row.STATUS & quality::Substituted) == 0) {
        if (value == yx_value::Open) {
            value = yx_value::Close;
        } else if (value == yx_value::Close) {
            value = yx_value::Open;
        }
    }

    if (slot.seen && row.REALVALUE == value) {
        slot.debounceOn = false;
        row.CURRENTTIMETAG = when;
        if (sample.soe) {
            acceptDigital(slot, value, when, true, &out.cos, &out.soe, &out.valueChanged);
        }
        out.row = row;
        scheduleDigital(id, slot);
        reschedule();
        return out;
    }

    qint64 keepSec = 0;
    if (slot.seen && row.REALVALUE == yx_value::Close && value != yx_value::Close) {
        keepSec = row.KEEPFROMCLOSETOOTHER;
    } else if (slot.seen && row.REALVALUE == yx_value::Open && value != yx_value::Open) {
        keepSec = row.KEEPFROMOPENTOOTHER;
    }
    const qint64 keepMs = secondsToMs(keepSec);
    if (keepMs > 0) {
        const qint64 deadlineBase = manualClock ? when : nowMs();
        if (!slot.debounceOn || slot.debounceValue != value) {
            slot.debounceOn = true;
            slot.debounceValue = value;
            slot.debounceTimeMs = when;
            slot.debounceDeadlineMs = deadlineBase + keepMs;
            slot.debounceSoe = sample.soe;
            out.row = row;
            scheduleDigital(id, slot);
            reschedule();
            return out;
        }
        slot.debounceSoe = sample.soe;
        slot.debounceTimeMs = when;
        if (deadlineBase < slot.debounceDeadlineMs) {
            out.row = row;
            scheduleDigital(id, slot);
            reschedule();
            return out;
        }
        slot.debounceOn = false;
    } else {
        slot.debounceOn = false;
    }

    acceptDigital(slot, value, when, sample.soe, &out.cos, &out.soe, &out.valueChanged);
    out.row = slot.row;
    scheduleDigital(id, slot);
    reschedule();
    return out;
}

void ScadaRuntime::Private::setAnalog(const RtAnalog& row)
{
    if (row.YCSIGNALID <= 0) {
        return;
    }
    const auto old = analogs.constFind(row.YCSIGNALID);
    if (old != analogs.constEnd() && old.value().dueMs >= 0) {
        analogDue.erase(std::make_pair(old.value().dueMs, row.YCSIGNALID));
    }
    AnalogSlot slot;
    slot.row = row;
    slot.seen = row.CURRENTTIMETAG != 0;
    if (row.BREAKLIMIT != break_limit::Normal) {
        slot.violationStartMs = row.CURRENTTIMETAG;
        slot.violationPeakValue = row.REALVALUE;
        slot.hasViolationPeak = true;
    }
    analogs.insert(row.YCSIGNALID, slot);
    reschedule();
}

// 同 reconfigureDigital：配置列换新，值、品质、越限状态、时标和越限延迟留着。限值改了的，当前值马上按
// 新限值判一次（出越限或恢复记录，下一次 poll 返回），不等下一个现场值。
void ScadaRuntime::Private::reconfigureAnalog(const RtAnalog& row)
{
    auto it = analogs.find(row.YCSIGNALID);
    if (it == analogs.end()) {
        setAnalog(row);
        return;
    }
    AnalogSlot& slot = it.value();
    const qint64 oldBreakLimit = slot.row.BREAKLIMIT;
    RtAnalog fresh = row;
    fresh.REALVALUE = slot.row.REALVALUE;
    fresh.VALUEOLD = slot.row.VALUEOLD;
    fresh.DVALUE = slot.row.DVALUE;
    fresh.STATUS = slot.row.STATUS;
    fresh.BREAKLIMIT = slot.row.BREAKLIMIT;
    fresh.CURRENTTIMETAG = slot.row.CURRENTTIMETAG;
    fresh.ABNORMALTIMES = slot.row.ABNORMALTIMES;
    slot.row = fresh;

    bool currentZoneDisabled = (slot.row.ALARMAVAILBLE == 0);
    if (!currentZoneDisabled && slot.row.BREAKLIMIT != break_limit::Normal) {
        if (slot.row.BREAKLIMIT == break_limit::Top) {
            currentZoneDisabled = !alarmMaskOn(slot.row.ALARMAVAILBLE, analog_alarm_mask::Top);
        } else if (slot.row.BREAKLIMIT == break_limit::Bottom) {
            currentZoneDisabled = !alarmMaskOn(slot.row.ALARMAVAILBLE, analog_alarm_mask::Bottom);
        } else if (slot.row.BREAKLIMIT == break_limit::HiTop) {
            currentZoneDisabled = !alarmMaskOn(slot.row.ALARMAVAILBLE, analog_alarm_mask::HiTop);
        } else if (slot.row.BREAKLIMIT == break_limit::LowBottom) {
            currentZoneDisabled = !alarmMaskOn(slot.row.ALARMAVAILBLE, analog_alarm_mask::LowBottom);
        }
    }
    if (currentZoneDisabled) {
        slot.delayOn = false;
        slot.row.BREAKLIMIT = break_limit::Normal;
        slot.violationStartMs = 0;
        slot.violationPeakValue = 0.0;
        slot.hasViolationPeak = false;
        if (slot.seen && slot.row.ALARMAVAILBLE != 0) {
            considerLimit(slot, nowMs(), &carried.limits);
        }
    } else if (slot.seen) {
        considerLimit(slot, nowMs(), &carried.limits);
    }
    if (slot.row.BREAKLIMIT != oldBreakLimit) {
        carried.updatedAnalogs.append(row.YCSIGNALID);
    }
    scheduleAnalog(row.YCSIGNALID, slot);
    reschedule();
}

bool ScadaRuntime::Private::hasAnalog(qint64 id) const
{
    return analogs.contains(id);
}

RtAnalog ScadaRuntime::Private::analog(qint64 id) const
{
    const auto it = analogs.constFind(id);
    if (it == analogs.constEnd()) {
        return RtAnalog();
    }
    return it.value().row;
}

bool ScadaRuntime::Private::analogRuntimeState(qint64 id, double* realValue, qint64* status,
                                               qint64* timeTag, qint64* breakLimit) const
{
    const auto it = analogs.constFind(id);
    if (it == analogs.constEnd()) {
        return false;
    }
    const RtAnalog& row = it.value().row;
    if (realValue != nullptr) {
        *realValue = row.REALVALUE;
    }
    if (status != nullptr) {
        *status = row.STATUS;
    }
    if (timeTag != nullptr) {
        *timeTag = row.CURRENTTIMETAG;
    }
    if (breakLimit != nullptr) {
        *breakLimit = row.BREAKLIMIT;
    }
    return true;
}

HtBreakLimitLog ScadaRuntime::Private::makeLimit(const AnalogSlot& slot, int type, qint64 start, qint64 end,
    qint64 recovered, double breakValue, double recoverValue)
{
    HtBreakLimitLog log;
    log.LOCALID = ++limitSeq;
    log.SIGTYPE = sig_type::Analog;
    log.SIGNALID = slot.row.YCSIGNALID;
    log.SIGNALNAME = slot.row.YCSIGNALNAME;
    log.BREAKLIMITTYPE = type;
    log.STARTTIME = start;
    log.ENDTIME = end;
    log.LIMITVALUE = limitOf(slot.row, type);
    log.BREAKVALUE = breakValue;
    log.RECOVERD = recovered;
    log.SITEID = slot.row.SITEID;
    log.BAYID = slot.row.BAYID;
    log.EQUIPID = slot.row.EQUIPID;
    log.RECOVERVALUE = recoverValue;
    return log;
}

void ScadaRuntime::Private::commitZone(AnalogSlot& slot, int zone, qint64 when, QVector<HtBreakLimitLog>* out)
{
    const int old = static_cast<int>(slot.row.BREAKLIMIT);
    if (old == zone) {
        return;
    }
    const double peakValue = slot.hasViolationPeak ? slot.violationPeakValue : slot.row.REALVALUE;
    if (old != break_limit::Normal && out) {
        out->append(makeLimit(slot, old, slot.violationStartMs, when, 1, peakValue, slot.row.REALVALUE));
    }
    slot.row.BREAKLIMIT = zone;
    if (zone != break_limit::Normal) {
        slot.violationStartMs = when;
        slot.violationPeakValue = slot.row.REALVALUE;
        slot.hasViolationPeak = true;
        slot.row.ABNORMALTIMES += 1;
        if (out) {
            out->append(makeLimit(slot, zone, when, 0, 0, slot.row.REALVALUE, 0));
        }
    } else {
        slot.violationPeakValue = 0.0;
        slot.hasViolationPeak = false;
    }
}

void ScadaRuntime::Private::considerLimit(AnalogSlot& slot, qint64 when, QVector<HtBreakLimitLog>* out)
{
    if (slot.row.ALARMAVAILBLE == 0 || quality::suppressesAlarm(slot.row.STATUS)) {
        slot.delayOn = false;
        return;
    }
    const int zone = stableZone(slot.row, slot.row.REALVALUE, slot.row.BREAKLIMIT);
    const qint64 delayMs = secondsToMs(slot.row.ALARMDELAYTIMER);
    if (slot.row.BREAKLIMIT == break_limit::Top || slot.row.BREAKLIMIT == break_limit::HiTop) {
        if ((zone == slot.row.BREAKLIMIT || delayMs > 0)
            && (!slot.hasViolationPeak || slot.row.REALVALUE > slot.violationPeakValue)) {
            slot.violationPeakValue = slot.row.REALVALUE;
            slot.hasViolationPeak = true;
        }
    } else if (slot.row.BREAKLIMIT == break_limit::Bottom
               || slot.row.BREAKLIMIT == break_limit::LowBottom) {
        if ((zone == slot.row.BREAKLIMIT || delayMs > 0)
            && (!slot.hasViolationPeak || slot.row.REALVALUE < slot.violationPeakValue)) {
            slot.violationPeakValue = slot.row.REALVALUE;
            slot.hasViolationPeak = true;
        }
    }
    if (zone == slot.row.BREAKLIMIT) {
        slot.delayOn = false;
        return;
    }
    if (delayMs <= 0) {
        slot.delayOn = false;
        commitZone(slot, zone, when, out);
        return;
    }
    if (!slot.delayOn || slot.delayZone != zone) {
        const qint64 deadlineBase = manualClock ? when : nowMs();
        slot.delayOn = true;
        slot.delayZone = zone;
        slot.delayDeadlineMs = deadlineBase + delayMs;
    }
}

AnalogUpdateResult ScadaRuntime::Private::applyAnalog(qint64 id, const AnalogSample& sample)
{
    AnalogUpdateResult out;
    auto it = analogs.find(id);
    if (it == analogs.end()) {
        return out;
    }
    AnalogSlot& slot = it.value();
    RtAnalog& row = slot.row;
    out.found = true;
    const qint64 when = sample.timeMs > 0 ? sample.timeMs : nowMs();
    const qint64 oldStatus = row.STATUS;
    if (sample.hasStatus) {
        row.STATUS = quality::merge(row.STATUS, sample.STATUS);
    }
    if (quality::enteredBlockedValue(oldStatus, row.STATUS)) {
        row.ABNORMALTIMES += 1;
    }
    if (!sample.hasValue) {
        row.CURRENTTIMETAG = when;
        out.row = row;
        scheduleAnalog(id, slot);
        reschedule();
        return out;
    }
    if (!std::isfinite(sample.REALVALUE)) {
        row.STATUS |= quality::Invalid;
        slot.delayOn = false;
        row.CURRENTTIMETAG = when;
        out.row = row;
        scheduleAnalog(id, slot);
        reschedule();
        return out;
    }
    if (quality::blocksValue(row.STATUS)) {
        slot.delayOn = false;
        row.CURRENTTIMETAG = when;
        out.row = row;
        scheduleAnalog(id, slot);
        reschedule();
        return out;
    }
    if (row.YCMAXVALUE > 0.0 && std::fabs(sample.REALVALUE) > row.YCMAXVALUE) {
        row.STATUS |= quality::Overflow;
    } else if (!sample.hasStatus && row.YCMAXVALUE > 0.0) {
        row.STATUS &= ~quality::Overflow;
    }
    const bool alarmUnsuppressed =
        quality::suppressesAlarm(oldStatus) && !quality::suppressesAlarm(row.STATUS);
    if (slot.seen && !alarmUnsuppressed && row.SENSITY > 0.0
        && std::fabs(sample.REALVALUE - row.REALVALUE) < row.SENSITY) {
        row.CURRENTTIMETAG = when;
        out.row = row;
        scheduleAnalog(id, slot);
        reschedule();
        return out;
    }

    const bool changed = slot.seen && sample.REALVALUE != row.REALVALUE;
    if (!slot.seen) {
        row.VALUEOLD = sample.REALVALUE;
        row.REALVALUE = sample.REALVALUE;
        row.DVALUE = 0;
        slot.seen = true;
    } else if (changed) {
        row.DVALUE = sample.REALVALUE - row.REALVALUE;
        row.VALUEOLD = row.REALVALUE;
        row.REALVALUE = sample.REALVALUE;
        out.valueChanged = true;
    }
    row.CURRENTTIMETAG = when;

    if (changed && alarmMaskOn(row.ALARMAVAILBLE, analog_alarm_mask::Change)
        && !quality::suppressesAlarm(row.STATUS) && row.ALARMCHANGEVALUE > 0.0
        && std::fabs(row.DVALUE) >= row.ALARMCHANGEVALUE) {
        row.ABNORMALTIMES += 1;
        out.limits.append(makeLimit(slot, break_limit::Change, when, 0, 0, row.DVALUE, 0));
    }
    considerLimit(slot, when, &out.limits);
    out.row = row;
    scheduleAnalog(id, slot);
    reschedule();
    return out;
}

void ScadaRuntime::Private::setControl(const RtControl& row)
{
    if (row.CTRLSIGNALID <= 0) {
        return;
    }
    controlRows.insert(row.CTRLSIGNALID, row);
    sessions.remove(TargetKey(control_target::Control, row.CTRLSIGNALID));
    reschedule();
}

bool ScadaRuntime::Private::hasControl(qint64 id) const
{
    return controlRows.contains(id);
}

RtControl ScadaRuntime::Private::control(qint64 id) const
{
    const auto it = controlRows.constFind(id);
    if (it == controlRows.constEnd()) {
        return RtControl();
    }
    return it.value();
}

void ScadaRuntime::Private::setSetpoint(const ArpSet& row)
{
    if (row.YSSIGNALID <= 0) {
        return;
    }
    setpointRows.insert(row.YSSIGNALID, row);
    sessions.remove(TargetKey(control_target::ArpSet, row.YSSIGNALID));
    reschedule();
}

bool ScadaRuntime::Private::hasSetpoint(qint64 id) const
{
    return setpointRows.contains(id);
}

ArpSet ScadaRuntime::Private::setpoint(qint64 id) const
{
    const auto it = setpointRows.constFind(id);
    if (it == setpointRows.constEnd()) {
        return ArpSet();
    }
    return it.value();
}

bool ScadaRuntime::Private::isVirtualUnit(qint64 unitId, qint64 unitModelId) const
{
    if (unitModelId > 0 && virtualModels.contains(unitModelId)) {
        return true;
    }
    if (unitId > 0) {
        const auto it = unitToModel.constFind(unitId);
        if (it != unitToModel.constEnd() && virtualModels.contains(it.value())) {
            return true;
        }
    }
    return false;
}

bool ScadaRuntime::Private::isVirtualTarget(qint64 targetKind, qint64 id) const
{
    if (targetKind == control_target::ArpSet) {
        const auto it = setpointRows.constFind(id);
        return it != setpointRows.constEnd()
            && isVirtualUnit(it.value().UNITID, it.value().UNITMODELID);
    }
    const auto it = controlRows.constFind(id);
    return it != controlRows.constEnd()
        && isVirtualUnit(it.value().UNITID, it.value().UNITMODELID);
}

bool ScadaRuntime::Private::resolveTarget(qint64 targetKind, qint64 id, qint64 commandControlType,
                                          RtControl* viewOut, bool* isArpSetOut,
                                          bool* isVirtualOut) const
{
    if (id <= 0 || viewOut == nullptr) {
        return false;
    }
    if (targetKind == control_target::ArpSet) {
        const auto it = setpointRows.constFind(id);
        if (it == setpointRows.constEnd()) {
            return false;
        }
        const ArpSet& sp = it.value();
        RtControl view;
        view.CTRLSIGNALID = sp.YSSIGNALID;
        view.CTRLSIGNALNAME = sp.YSSIGNALNAME;
        view.SITEID = sp.SITEID;
        view.BAYID = sp.BAYID;
        view.EQUIPID = sp.EQUIPID;
        view.NODEALIAID = sp.NODEALIAID;
        view.UNITID = sp.UNITID;
        view.UNITMODELID = sp.UNITMODELID;
        view.CHANNELTYPE = sp.CHANNELTYPE;
        view.UNITLOGICID = sp.UNITLOGICID;
        view.CONTROLTYPE = effectiveArpSetType(commandControlType);
        // SEAM-01：补全 ARPSET 所属 BAYID / SITEID（依次经 EQUIPID -> CFGEQUIP、UNITID -> RTUNITINFO、BAYID -> CFGBAY），
        // 确保挂牌硬闭锁与 CFGBAY.BAYWFLOCKYXID 对遥设/定值区切换完整生效。
        if (view.BAYID <= 0 && view.EQUIPID > 0) {
            const auto eqIt = equips.constFind(view.EQUIPID);
            if (eqIt != equips.constEnd() && eqIt.value().BAYID > 0) {
                view.BAYID = eqIt.value().BAYID;
            }
        }
        if (view.BAYID <= 0 && view.UNITID > 0) {
            const auto unitIt = units.constFind(view.UNITID);
            if (unitIt != units.constEnd() && unitIt.value().BAYID > 0) {
                view.BAYID = unitIt.value().BAYID;
            }
        }
        if (view.SITEID <= 0 && view.BAYID > 0) {
            const auto bayIt = bays.constFind(view.BAYID);
            if (bayIt != bays.constEnd() && bayIt.value().SITEID > 0) {
                view.SITEID = bayIt.value().SITEID;
            }
        }
        if (view.SITEID <= 0 && view.UNITID > 0) {
            const auto unitIt = units.constFind(view.UNITID);
            if (unitIt != units.constEnd() && unitIt.value().SITEID > 0) {
                view.SITEID = unitIt.value().SITEID;
            }
        }
        *viewOut = view;
        if (isArpSetOut != nullptr) {
            *isArpSetOut = true;
        }
        if (isVirtualOut != nullptr) {
            *isVirtualOut = isVirtualUnit(sp.UNITID, sp.UNITMODELID);
        }
        return true;
    }
    const auto it = controlRows.constFind(id);
    if (it == controlRows.constEnd()) {
        return false;
    }
    RtControl view = it.value();
    if (view.BAYID <= 0 && view.EQUIPID > 0) {
        const auto eqIt = equips.constFind(view.EQUIPID);
        if (eqIt != equips.constEnd() && eqIt.value().BAYID > 0) {
            view.BAYID = eqIt.value().BAYID;
        }
    }
    if (view.BAYID <= 0 && view.UNITID > 0) {
        const auto unitIt = units.constFind(view.UNITID);
        if (unitIt != units.constEnd() && unitIt.value().BAYID > 0) {
            view.BAYID = unitIt.value().BAYID;
        }
    }
    if (view.SITEID <= 0 && view.BAYID > 0) {
        const auto bayIt = bays.constFind(view.BAYID);
        if (bayIt != bays.constEnd() && bayIt.value().SITEID > 0) {
            view.SITEID = bayIt.value().SITEID;
        }
    }
    if (view.SITEID <= 0 && view.UNITID > 0) {
        const auto unitIt = units.constFind(view.UNITID);
        if (unitIt != units.constEnd() && unitIt.value().SITEID > 0) {
            view.SITEID = unitIt.value().SITEID;
        }
    }
    *viewOut = view;
    if (isArpSetOut != nullptr) {
        *isArpSetOut = false;
    }
    if (isVirtualOut != nullptr) {
        *isVirtualOut = isVirtualUnit(it.value().UNITID, it.value().UNITMODELID);
    }
    return true;
}

// 五防放行的一处判断（用户 2026-11-14 定的统一规则，客户端、前置、scada 一致）：
//   SYSINFOTABLE.ISWFEXIST 为 0（没有五防）或 RTCONTROL.NEEDWFCHECK 为 0：不查，放行。
//   五防闭锁 SYSINFOTABLE.WFLOCK 是总开关。退出时都不拦，只把不通过、不可用照实记进 note
//   （「五防不通过（违反五防规则 N：提示），五防闭锁已退出，未拦」），通过与未经五防不额外记。
//   投入时按 wfResult：1 通过放行；3 不可用时 RTCONTROL.WFINVALIDYK 非 0（五防不可用时仍允许该遥控）放行，
//   note 记「五防不可用，按设置允许」，为 0 拒「五防不可用」；2 不通过拒，detail 记规则号与提示；
//   0 拒「未经五防」；其他值拒「五防结果无效」。
// 放行返回空串。
QString ScadaRuntime::Private::wfVerdict(const RtControl& row, const ControlCommand& command,
    QString* detail, QString* note) const
{
    if (sys.ISWFEXIST == 0 || row.NEEDWFCHECK == 0 || command.OPERTYPE == oper_type::Stop) {
        return QString();
    }

    // SEAM-01：先严格校验命令是否携带有效 wfResult（闭锁投入时未经五防/无效值直接拒绝，
    // 不允许靠服务端复核把未过前端五防的命令洗白）；再对声称 Passed（或 WFINVALIDYK 下声称 Unavailable）
    // 的命令调用服务端独立五防复核回调（如 WFTYPE==1 一体化五防），杜绝伪造 wfResult==1 旁路五防。
    qint64 effectiveResult = command.wfResult;
    qint64 effectiveRuleId = command.wfRuleId;
    QString effectiveHint = command.wfHint;

    if (wfVerifier
        && (command.wfResult == wf_result::Passed
            || command.wfResult == wf_result::Unavailable)) {
        const WfVerifyResult verified = wfVerifier(row, command);
        if (verified.active) {
            if (command.wfResult == wf_result::Passed
                || verified.wfResult == wf_result::Rejected) {
                effectiveResult = verified.wfResult;
                effectiveRuleId = verified.wfRuleId;
                effectiveHint = verified.wfHint;
            }
        }
    }

    QString violation;
    if (effectiveResult == wf_result::Rejected) {
        violation = effectiveRuleId != 0
            ? ScadaRuntime::tr("违反五防规则 %1").arg(effectiveRuleId)
            : ctrlText("违反五防规则");
        if (!effectiveHint.isEmpty()) {
            violation += ScadaRuntime::tr("：") + effectiveHint;
        }
    }
    if (sys.WFLOCK == 0) {
        switch (static_cast<int>(effectiveResult)) {
        case wf_result::Passed:
        case wf_result::Unchecked:
            break;
        case wf_result::Rejected:
            *note = ScadaRuntime::tr("五防不通过（%1），五防闭锁已退出，未拦").arg(violation);
            break;
        case wf_result::Unavailable:
            *note = ctrlText("五防不可用，五防闭锁已退出，未拦");
            break;
        default:
            *note = ctrlText("五防结果无效，五防闭锁已退出，未拦");
            break;
        }
        return QString();
    }
    switch (static_cast<int>(effectiveResult)) {
    case wf_result::Passed:
        return QString();
    case wf_result::Unavailable:
        if (row.WFINVALIDYK != 0) {
            *note = ctrlText("五防不可用，按设置允许");
            return QString();
        }
        return ctrlText("五防不可用");
    case wf_result::Rejected:
        *detail = violation;
        return ctrlText("五防不通过");
    case wf_result::Unchecked:
        return ctrlText("未经五防");
    default:
        return ctrlText("五防结果无效");
    }
}

// 远方/就地位置：SYSINFOTABLE.REMOTELOCALYXID 指的遥信。合（1）为远方、分（0）为就地（取值约定待现场确认，
// 只在这里换算）；没配信号、断面没有这个点、品质无效或非当前、值不是 0 或 1 都算不明。
// 人工置数、封锁的值照用：位置信号可以是人机上置数的虚遥信。
int ScadaRuntime::Private::remoteLocalPosition() const
{
    if (sys.REMOTELOCALYXID <= 0) {
        return remote_local::Unknown;
    }
    const auto it = digitals.constFind(sys.REMOTELOCALYXID);
    if (it == digitals.constEnd()) {
        return remote_local::Unknown;
    }
    const RtDigital& row = it.value().row;
    if ((row.STATUS & (quality::Invalid | quality::NonTopical)) != 0) {
        return remote_local::Unknown;
    }
    if (row.REALVALUE == yx_value::Close) {
        return remote_local::Remote;
    }
    if (row.REALVALUE == yx_value::Open) {
        return remote_local::Local;
    }
    return remote_local::Unknown;
}

// 远方/就地（用户 2026-11-17 定）：SYSINFOTABLE.REMOTELOCALLOCK 是投入/退出开关，退出时都不拦。
// 投入时：远方位置只收调度来的命令，本站人机与操作票拒「远方位置，本站不能操作」；
// 就地位置只收本站的，调度来的拒「就地位置，调度不能操作」；位置不明时一律拒「远方/就地位置不明」。
// 遥控、遥调、设点、急停都按这条。放行返回空串。
QString ScadaRuntime::Private::remoteLocalVerdict(const ControlCommand& command) const
{
    if (sys.REMOTELOCALLOCK == 0) {
        return QString();
    }
    const qint64 src = normalizedSource(command.source);
    // 自动控制（AGVC/EMS 离散动作）不受站级远方/就地约束，但仍经挂牌硬闭锁、五防与操作日志审计。
    if (src == command_source::Auto) {
        return QString();
    }
    const bool fromDispatch = src == command_source::Dispatch;
    switch (remoteLocalPosition()) {
    case remote_local::Remote:
        return fromDispatch ? QString() : ctrlText("远方位置，本站不能操作");
    case remote_local::Local:
        return fromDispatch ? ctrlText("就地位置，调度不能操作") : QString();
    default:
        return ctrlText("远方/就地位置不明");
    }
}

// 同一来源：来源一类（没填的按本站人机）；调度的还要同一调度通道，且同一通道多主站连接时核对 TCP 对端 IP:Port。本站不区分工作站。
bool ScadaRuntime::Private::sameSource(const Session& session, const ControlCommand& command)
{
    const qint64 source = normalizedSource(command.source);
    if (source != session.source) {
        return false;
    }
    if (source != command_source::Dispatch) {
        return true;
    }
    if (command.sourceChannel != session.sourceChannel) {
        return false;
    }
    const QString sSock = session.peerEndpoint.section(QLatin1Char(' '), 0, 0).trimmed();
    const QString cSock = command.peerEndpoint.section(QLatin1Char(' '), 0, 0).trimmed();
    if (!sSock.isEmpty() && !cSock.isEmpty() && !sSock.startsWith(QStringLiteral("OA="))
        && !cSock.startsWith(QStringLiteral("OA="))) {
        return sSock == cSock;
    }
    return true;
}

QString ScadaRuntime::Private::signVerdict(const RtControl& row, const ControlCommand& command,
    QString* detail) const
{
    if (activeSigns.isEmpty()) {
        return QString();
    }
    const qint64 targetEquipId = row.EQUIPID;
    qint64 targetBayId = row.BAYID;
    qint64 targetSiteId = row.SITEID;
    if (targetBayId <= 0 && targetEquipId > 0) {
        const auto eqIt = equips.constFind(targetEquipId);
        if (eqIt != equips.constEnd() && eqIt.value().BAYID > 0) {
            targetBayId = eqIt.value().BAYID;
        }
    }
    if (targetSiteId <= 0 && targetBayId > 0) {
        const auto bayIt = bays.constFind(targetBayId);
        if (bayIt != bays.constEnd() && bayIt.value().SITEID > 0) {
            targetSiteId = bayIt.value().SITEID;
        }
    }
    if (targetEquipId <= 0 && targetBayId <= 0 && targetSiteId <= 0) {
        return QString();
    }

    QStringList blockers;
    for (int i = 0; i < activeSigns.size(); ++i) {
        const ActiveSign& sign = activeSigns.at(i);
        if (sign.SIGNONLINE == 0 || sign.EQUIPID <= 0) {
            continue;
        }
        const auto modelIt = signModels.constFind(sign.MODELID);
        const bool hasModel = modelIt != signModels.constEnd();
        const qint64 scope =
            hasModel ? modelIt.value().BANOBJECT : static_cast<qint64>(sign_ban_object::Equip);
        bool matches = false;
        if (scope == sign_ban_object::Site) {
            if (targetSiteId > 0) {
                const auto sEq = equips.constFind(sign.EQUIPID);
                if (sEq != equips.constEnd()) {
                    const auto sBay = bays.constFind(sEq.value().BAYID);
                    matches = (sBay != bays.constEnd() && sBay.value().SITEID == targetSiteId);
                }
            }
            if (!matches && targetEquipId > 0) {
                matches = (sign.EQUIPID == targetEquipId);
            }
        } else if (scope == sign_ban_object::Bay) {
            if (targetBayId > 0) {
                const auto sEq = equips.constFind(sign.EQUIPID);
                matches = (sEq != equips.constEnd() && sEq.value().BAYID == targetBayId);
            }
            if (!matches && targetEquipId > 0) {
                matches = (sign.EQUIPID == targetEquipId);
            }
        } else {
            matches = (targetEquipId > 0 && sign.EQUIPID == targetEquipId);
        }
        if (!matches) {
            continue;
        }

        bool bans = false;
        QString label;
        if (!hasModel) {
            // 挂牌模板缺失：按从严原则闭锁，防止漏放。
            bans = true;
            label = ScadaRuntime::tr("未知标志牌模板 %1").arg(sign.MODELID);
        } else {
            const CfgSignModel& model = modelIt.value();
            bans = signBansOper(model.BANTYPE, command.OPERTYPE);
            if (bans) {
                label = model.SIGNNAME.trimmed();
                if (label.isEmpty()) {
                    label = model.BANTYPE == sign_ban_type::Close ? ctrlText("禁止合闸")
                          : model.BANTYPE == sign_ban_type::Open  ? ctrlText("禁止分闸")
                                                                  : ctrlText("禁止操作");
                }
            }
        }
        if (!bans) {
            continue;
        }
        const QString person = sign.CREATEPERSON.trimmed();
        if (!person.isEmpty()) {
            blockers.append(ScadaRuntime::tr("%1（挂牌人：%2）").arg(label, person));
        } else {
            blockers.append(label);
        }
    }
    if (blockers.isEmpty()) {
        return QString();
    }
    const QString actionBan = command.OPERTYPE == oper_type::Close ? ctrlText("禁止合闸")
                            : command.OPERTYPE == oper_type::Trip  ? ctrlText("禁止分闸")
                                                                   : ctrlText("禁止操作");
    if (blockers.size() == 1) {
        *detail = ScadaRuntime::tr("设备已挂牌%1：%2").arg(actionBan, blockers.first());
    } else {
        *detail = ScadaRuntime::tr("设备已挂 %1 块闭锁牌%2：%3")
                      .arg(blockers.size())
                      .arg(actionBan, blockers.join(QStringLiteral("、")));
    }
    return ctrlText("挂牌硬闭锁");
}

QString ScadaRuntime::Private::bayWfLockVerdict(const RtControl& row, bool isArpSet,
    QString* detail, QString* note) const
{
    // SEAM-01：ARPSET 无 NEEDWFCHECK 列，只要系统启用了五防（ISWFEXIST != 0）就必须校验所属间隔的 BAYWFLOCKYXID。
    if (sys.ISWFEXIST == 0 || (!isArpSet && row.NEEDWFCHECK == 0)) {
        return QString();
    }
    qint64 bayId = row.BAYID;
    if (bayId <= 0 && row.EQUIPID > 0) {
        const auto eqIt = equips.constFind(row.EQUIPID);
        if (eqIt != equips.constEnd()) {
            bayId = eqIt.value().BAYID;
        }
    }
    if (bayId <= 0 && row.UNITID > 0) {
        const auto unitIt = units.constFind(row.UNITID);
        if (unitIt != units.constEnd()) {
            bayId = unitIt.value().BAYID;
        }
    }
    if (bayId <= 0) {
        return QString();
    }
    const auto bayIt = bays.constFind(bayId);
    if (bayIt == bays.constEnd() || bayIt.value().BAYWFLOCKYXID <= 0) {
        return QString();
    }
    const qint64 lockYxId = bayIt.value().BAYWFLOCKYXID;
    const auto yxIt = digitals.constFind(lockYxId);
    QString lockDetail;
    if (yxIt == digitals.constEnd() || quality::blocksValue(yxIt.value().row.STATUS)) {
        lockDetail = ScadaRuntime::tr("间隔五防闭锁信号状态不明（遥信 %1）").arg(lockYxId);
    } else if (yxIt.value().row.REALVALUE != 0) {
        lockDetail = ScadaRuntime::tr("本间隔处于五防闭锁状态（遥信 %1）").arg(lockYxId);
    } else {
        return QString();
    }
    if (sys.WFLOCK == 0) {
        appendNoteText(note,
            ScadaRuntime::tr("间隔五防闭锁（%1），五防闭锁已退出，未拦").arg(lockDetail));
        return QString();
    }
    *detail = lockDetail;
    return ctrlText("间隔五防闭锁");
}

QString ScadaRuntime::Private::rejectReason(const RtControl& row, const ControlCommand& command,
    bool isArpSet, bool isVirtual, QString* detail, QString* note) const
{
    // 1. 挂牌硬闭锁最高优先级：本站人机、操作票、自动控制与远方调度 IEC 104 遥控均强制硬闭锁，不可旁路。
    const QString sign = signVerdict(row, command, detail);
    if (!sign.isEmpty()) {
        return sign;
    }
    const QString remoteLocal = remoteLocalVerdict(command);
    if (!remoteLocal.isEmpty()) {
        return remoteLocal;
    }
    const QString bayLock = bayWfLockVerdict(row, isArpSet, detail, note);
    if (!bayLock.isEmpty()) {
        return bayLock;
    }
    QString wfNote;
    const QString wf = wfVerdict(row, command, detail, &wfNote);
    appendNoteText(note, wfNote);
    if (!wf.isEmpty()) {
        return wf;
    }
    if (command.OPERTYPE != oper_type::Trip && command.OPERTYPE != oper_type::Close
        && command.OPERTYPE != oper_type::Stop) {
        return ctrlText("操作类型无效");
    }
    if (command.OPERTYPE == oper_type::Stop && row.YKALLOWSTOP == 0) {
        return ctrlText("急停未允许");
    }
    qint64 effectiveType = row.CONTROLTYPE;
    if (isArpSet) {
        if (command.CONTROLTYPE >= 0 && !control_type::isSetpoint(command.CONTROLTYPE)) {
            return ctrlText("控制类型不一致");
        }
        effectiveType = effectiveArpSetType(command.CONTROLTYPE);
    } else if ((control_type::isRegulating(row.CONTROLTYPE)
                || control_type::isRegulating(command.CONTROLTYPE))
               && command.CONTROLTYPE >= 0 && command.CONTROLTYPE != row.CONTROLTYPE) {
        // 虚装置或远方调度转发换算为工程量的设点：允许 C_SE_NA_1/NB_1/NC_1 换算后下发至设点或写寄存器型物理 RTCONTROL，
        // 由前置通道按装置侧控制类型与反工程量系数编码；本站直接请求仍要求类型严格一致。
        const bool dispatchSetpointToPhysical =
            (normalizedSource(command.source) == command_source::Dispatch)
            && control_type::isSetpoint(command.CONTROLTYPE)
            && (control_type::isSetpoint(row.CONTROLTYPE)
                || row.CONTROLTYPE == control_type::ModbusRegister);
        if ((isVirtual && control_type::isSetpoint(row.CONTROLTYPE)
             && control_type::isSetpoint(command.CONTROLTYPE))
            || dispatchSetpointToPhysical) {
            effectiveType = command.CONTROLTYPE;
        } else {
            return ctrlText("控制类型不一致");
        }
    }
    if (control_type::isSetpoint(effectiveType)) {
        if (command.OPERTYPE != oper_type::Close) {
            return ctrlText("操作类型无效");
        }
        const double value = command.hasOperValue ? command.OPERVALUE : row.SETTINGVALUE;
        if (!control_type::settingInRange(effectiveType, value)) {
            return ctrlText("设定值超出范围");
        }
    }
    const bool needOper = (sys.YKOPERCHECK != 0 || sys.YTYKOPERPERSONCHECK != 0);
    const bool needSup = (sys.YKMON != 0 || sys.YTYKMONPERSONCHECK != 0);
    if (needOper && !command.operatorChecked) {
        return ctrlText("未经操作人确认");
    }
    const bool exemptDualSup = (command.source == command_source::Dispatch
                                || command.source == command_source::Auto
                                || command.source == command_source::MaintDebug);
    if (needSup && !exemptDualSup) {
        const QString op = command.OPERATORNAME.trimmed();
        const QString sup = command.SUPERVISORNAME.trimmed();
        if (needOper && !op.isEmpty() && op == sup) {
            *detail = ctrlText("监护人不能与操作人相同");
            return ctrlText("未经监护人确认");
        }
        if (!command.supervisorChecked) {
            return ctrlText("未经监护人确认");
        }
    }
    if (row.CONDITIONEXPID != 0 && row.CONDITIONEXPID != -1 && !command.conditionPassed) {
        if (!command.conditionDetail.isEmpty()) {
            *detail = command.conditionDetail;
        }
        return ctrlText("条件不满足");
    }
    if (row.NEEDCHECKSTATE != 0 && command.OPERTYPE != oper_type::Stop
        && !control_type::isRegulating(effectiveType)) {
        const bool forceOk = command.force && sys.FORCEOPENORCLOSECHECK != 0;
        if (!forceOk) {
            bool hasDigital = command.hasDigital;
            qint64 digitalValue = command.REALVALUE;
            qint64 digitalStatus = command.digitalStatus;
            if (!hasDigital && !isArpSet) {
                const qint64 linkedId = linkedDigitalId(row.CTRLSIGNALID);
                if (linkedId > 0) {
                    const auto yxIt = digitals.constFind(linkedId);
                    if (yxIt != digitals.constEnd()) {
                        const DigitalSlot& slot = yxIt.value();
                        if (slot.seen || quality::blocksValue(slot.row.STATUS)) {
                            hasDigital = true;
                            digitalValue = slot.row.REALVALUE;
                            digitalStatus = slot.row.STATUS;
                        }
                    }
                }
            }
            if (!hasDigital) {
                return ctrlText("缺少位置遥信");
            }
            if (quality::blocksValue(digitalStatus)) {
                return ctrlText("位置遥信品质无效");
            }
            if (command.OPERTYPE == oper_type::Close && digitalValue == yx_value::Close) {
                return ctrlText("状态不需操作");
            }
            if (command.OPERTYPE == oper_type::Trip && digitalValue == yx_value::Open) {
                return ctrlText("状态不需操作");
            }
        }
    }
    return QString();
}

HtOperationLog ScadaRuntime::Private::makeOper(const RtControl* row, const ControlCommand& command,
    bool isArpSet, bool ok, const QString& result, qint64 when)
{
    HtOperationLog log;
    log.ok = ok;
    log.LOCALID = ++operSeq;
    log.CTRLSIGID = command.CTRLSIGNALID;
    log.targetKind = command.targetKind;
    log.ORIGSTATION = origStationOf(normalizedSource(command.source), command.sourceChannel,
                                    command.sourceName, command.peerEndpoint);
    log.peerEndpoint = command.peerEndpoint;
    log.OPERTYPE = command.OPERTYPE;
    if (row) {
        log.CTRLSIGNAME = row->CTRLSIGNALNAME;
        log.CTRLTYPE = isArpSet ? (arpset_log::CtrlTypeBase + effectiveArpSetType(command.CONTROLTYPE))
                                : row->CONTROLTYPE;
        if (!command.hasOperValue) {
            log.OPERVALUE = row->SETTINGVALUE;
        }
    } else if (isArpSet) {
        log.CTRLTYPE = arpset_log::CtrlTypeBase + effectiveArpSetType(command.CONTROLTYPE);
    }
    if (command.hasOperValue) {
        log.OPERVALUE = command.OPERVALUE;
    }
    log.STARTTIME = when;
    log.OPERATORNAME = command.OPERATORNAME;
    log.SUPERVISORNAME = command.SUPERVISORNAME;
    log.OPERATIONMSG = ticketText(command.ticketId, command.ticketItem);
    if (!command.rawFrame.isEmpty()) {
        const QString hex = QString::fromLatin1(command.rawFrame.toHex().toUpper());
        const QString frameTrace = command.requestId != 0
            ? QStringLiteral("req=%1 RX=%2").arg(command.requestId).arg(hex)
            : QStringLiteral("RX=%1").arg(hex);
        appendNoteText(&log.OPERATIONMSG, frameTrace);
        log.OPERATIONMSG = truncateUtf8Bytes(log.OPERATIONMSG, kMaxOperTextBytes);
        log.rxFrame = command.rawFrame;
    }
    log.OPERATIONRESULT = result;
    log.ticketId = command.ticketId;
    log.ticketItem = command.ticketItem;
    log.requestId = command.requestId;
    return log;
}

// 拒绝的记录：五防拒绝时 OPERATIONMSG 记违反的规则，票内遥控再接上票号与项号。
HtOperationLog ScadaRuntime::Private::rejectOper(const RtControl& row, const ControlCommand& command,
    bool isArpSet, const QString& reason, const QString& detail, qint64 when)
{
    HtOperationLog log = makeOper(&row, command, isArpSet, false, reason, when);
    if (!detail.isEmpty()) {
        log.OPERATIONMSG = log.OPERATIONMSG.isEmpty()
            ? detail
            : detail + ScadaRuntime::tr("；") + log.OPERATIONMSG;
        log.OPERATIONMSG = truncateUtf8Bytes(log.OPERATIONMSG, kMaxOperTextBytes);
    }
    return log;
}

HtOperationLog ScadaRuntime::Private::makeSessionOper(const Session& session, bool ok, const QString& result,
    qint64 when)
{
    HtOperationLog log;
    log.ok = ok;
    log.LOCALID = ++operSeq;
    log.CTRLSIGID = session.CTRLSIGNALID;
    log.targetKind = session.targetKind;
    log.CTRLSIGNAME = session.CTRLSIGNAME;
    log.ORIGSTATION = origStationOf(session.source, session.sourceChannel, session.sourceName,
                                    session.peerEndpoint);
    log.peerEndpoint = session.peerEndpoint;
    log.CTRLTYPE = session.CTRLTYPE;
    log.OPERTYPE = session.OPERTYPE;
    log.OPERVALUE = session.OPERVALUE;
    log.STARTTIME = when;
    log.OPERATORNAME = session.OPERATORNAME;
    log.SUPERVISORNAME = session.SUPERVISORNAME;
    log.OPERATIONMSG = ticketText(session.ticketId, session.ticketItem);
    log.OPERATIONRESULT = result;
    log.controlStep = session.phase;
    log.ticketId = session.ticketId;
    log.ticketItem = session.ticketItem;
    log.requestId = session.requestId;
    return log;
}

bool ScadaRuntime::Private::takeExpired(const TargetKey& key, qint64 when, HtOperationLog* out)
{
    auto it = sessions.find(key);
    if (it == sessions.end() || it.value().deadlineMs > when) {
        return false;
    }
    const Session session = it.value();
    sessions.remove(key);
    const QString result = session.phase == control_phase::Executing ? ctrlText("执行超时") : ctrlText("选择超时");
    if (out) {
        *out = makeSessionOper(session, false, result, when);
        out->timedOut = true;
    }
    emit self->controlTimedOut(session.CTRLSIGNALID);
    reschedule();
    return true;
}

HtOperationLog ScadaRuntime::Private::select(const ControlCommand& command)
{
    const qint64 when = nowMs();
    const TargetKey key(command.targetKind, command.CTRLSIGNALID);
    const bool wantArpSet = command.targetKind == control_target::ArpSet;
    HtOperationLog expired;
    if (takeExpired(key, when, &expired)) {
        return expired;
    }
    RtControl row;
    bool isArpSet = wantArpSet;
    bool isVirtual = false;
    if (!resolveTarget(command.targetKind, command.CTRLSIGNALID, command.CONTROLTYPE, &row,
                       &isArpSet, &isVirtual)) {
        return makeOper(0, command, wantArpSet, false, ctrlText("信号不存在"), when);
    }
    if (sessions.contains(key)) {
        return makeOper(&row, command, isArpSet, false, ctrlText("已在选择或执行"), when);
    }
    QString detail;
    QString note;
    const QString reason = rejectReason(row, command, isArpSet, isVirtual, &detail, &note);
    if (!reason.isEmpty()) {
        return rejectOper(row, command, isArpSet, reason, detail, when);
    }
    Session session;
    session.CTRLSIGNALID = command.CTRLSIGNALID;
    session.targetKind = command.targetKind;
    session.CTRLSIGNAME = row.CTRLSIGNALNAME;
    session.rawControlType = isArpSet ? effectiveArpSetType(command.CONTROLTYPE) : row.CONTROLTYPE;
    session.CTRLTYPE = isArpSet ? (arpset_log::CtrlTypeBase + session.rawControlType) : row.CONTROLTYPE;
    session.OPERTYPE = command.OPERTYPE;
    session.OPERVALUE = command.hasOperValue ? command.OPERVALUE : row.SETTINGVALUE;
    session.phase = control_phase::Selected;
    session.deadlineMs = when + operTimeoutMs();
    session.OPERATORNAME = command.OPERATORNAME;
    session.SUPERVISORNAME = command.SUPERVISORNAME;
    session.ticketId = command.ticketId;
    session.ticketItem = command.ticketItem;
    session.requestId = command.requestId;
    session.source = normalizedSource(command.source);
    session.sourceChannel = command.sourceChannel;
    session.sourceName = command.sourceName;
    session.peerEndpoint = command.peerEndpoint;
    sessions.insert(key, session);
    if (!isArpSet) {
        auto ctrlIt = controlRows.find(command.CTRLSIGNALID);
        if (ctrlIt != controlRows.end()) {
            ctrlIt.value().OPERTYPE = command.OPERTYPE;
        }
    }
    reschedule();
    return withNote(makeOper(&row, command, isArpSet, true, ctrlText("选择成功"), when), note);
}

HtOperationLog ScadaRuntime::Private::execute(const ControlCommand& command)
{
    const qint64 when = nowMs();
    const TargetKey key(command.targetKind, command.CTRLSIGNALID);
    const bool wantArpSet = command.targetKind == control_target::ArpSet;
    HtOperationLog expired;
    if (takeExpired(key, when, &expired)) {
        return expired;
    }
    RtControl row;
    bool isArpSet = wantArpSet;
    bool isVirtual = false;
    if (!resolveTarget(command.targetKind, command.CTRLSIGNALID, command.CONTROLTYPE, &row,
                       &isArpSet, &isVirtual)) {
        return makeOper(0, command, wantArpSet, false, ctrlText("信号不存在"), when);
    }
    auto sessionIt = sessions.find(key);
    if (sessionIt == sessions.end() || sessionIt.value().phase != control_phase::Selected) {
        return makeOper(&row, command, isArpSet, false, ctrlText("未选择"), when);
    }
    // 执行要与选择同一来源（同一类来源；调度的还要同一通道），不能由别处执行这里选的遥控。
    if (!sameSource(sessionIt.value(), command)) {
        return makeOper(&row, command, isArpSet, false, ctrlText("来源与选择时不一致"), when);
    }
    if (sessionIt.value().OPERTYPE != command.OPERTYPE) {
        return makeOper(&row, command, isArpSet, false, ctrlText("操作类型不一致"), when);
    }
    // 设点：执行的值必须与选择时相同，不能在选择后换值。
    if ((control_type::isSetpoint(sessionIt.value().rawControlType)
         || control_type::isSetpoint(command.CONTROLTYPE))
        && command.hasOperValue && command.OPERVALUE != sessionIt.value().OPERVALUE) {
        return makeOper(&row, command, isArpSet, false, ctrlText("设定值与选择时不一致"), when);
    }
    QString detail;
    QString note;
    const QString reason = rejectReason(row, command, isArpSet, isVirtual, &detail, &note);
    if (!reason.isEmpty()) {
        return rejectOper(row, command, isArpSet, reason, detail, when);
    }
    sessionIt.value().phase = control_phase::Executing;
    sessionIt.value().deadlineMs = when + operTimeoutMs();
    sessionIt.value().OPERATORNAME = command.OPERATORNAME;
    sessionIt.value().SUPERVISORNAME = command.SUPERVISORNAME;
    sessionIt.value().ticketId = command.ticketId;
    sessionIt.value().ticketItem = command.ticketItem;
    sessionIt.value().requestId = command.requestId;
    if (!command.peerEndpoint.isEmpty()) {
        sessionIt.value().peerEndpoint = command.peerEndpoint;
    }
    if (command.hasOperValue) {
        if (!isArpSet) {
            auto ctrlIt = controlRows.find(command.CTRLSIGNALID);
            if (ctrlIt != controlRows.end()) {
                ctrlIt.value().SETTINGVALUE = command.OPERVALUE;
            }
        }
        sessionIt.value().OPERVALUE = command.OPERVALUE;
    }
    reschedule();
    return withNote(makeOper(&row, command, isArpSet, true, ctrlText("执行已下发"), when), note);
}

HtOperationLog ScadaRuntime::Private::directExecute(const ControlCommand& command)
{
    const qint64 when = nowMs();
    const TargetKey key(command.targetKind, command.CTRLSIGNALID);
    const bool wantArpSet = command.targetKind == control_target::ArpSet;
    HtOperationLog expired;
    if (takeExpired(key, when, &expired)) {
        return expired;
    }
    RtControl row;
    bool isArpSet = wantArpSet;
    bool isVirtual = false;
    if (!resolveTarget(command.targetKind, command.CTRLSIGNALID, command.CONTROLTYPE, &row,
                       &isArpSet, &isVirtual)) {
        return makeOper(0, command, wantArpSet, false, ctrlText("信号不存在"), when);
    }
    if (sessions.contains(key)) {
        return makeOper(&row, command, isArpSet, false, ctrlText("已在选择或执行"), when);
    }
    QString detail;
    QString note;
    const QString reason = rejectReason(row, command, isArpSet, isVirtual, &detail, &note);
    if (!reason.isEmpty()) {
        return rejectOper(row, command, isArpSet, reason, detail, when);
    }
    Session session;
    session.CTRLSIGNALID = command.CTRLSIGNALID;
    session.targetKind = command.targetKind;
    session.CTRLSIGNAME = row.CTRLSIGNALNAME;
    session.rawControlType = isArpSet ? effectiveArpSetType(command.CONTROLTYPE) : row.CONTROLTYPE;
    session.CTRLTYPE = isArpSet ? (arpset_log::CtrlTypeBase + session.rawControlType) : row.CONTROLTYPE;
    session.OPERTYPE = command.OPERTYPE;
    session.OPERVALUE = command.hasOperValue ? command.OPERVALUE : row.SETTINGVALUE;
    session.phase = control_phase::Executing;
    session.deadlineMs = when + operTimeoutMs();
    session.OPERATORNAME = command.OPERATORNAME;
    session.SUPERVISORNAME = command.SUPERVISORNAME;
    session.ticketId = command.ticketId;
    session.ticketItem = command.ticketItem;
    session.requestId = command.requestId;
    session.source = normalizedSource(command.source);
    session.sourceChannel = command.sourceChannel;
    session.sourceName = command.sourceName;
    session.peerEndpoint = command.peerEndpoint;
    sessions.insert(key, session);
    if (!isArpSet) {
        auto ctrlIt = controlRows.find(command.CTRLSIGNALID);
        if (ctrlIt != controlRows.end()) {
            ctrlIt.value().OPERTYPE = command.OPERTYPE;
            if (command.hasOperValue) {
                ctrlIt.value().SETTINGVALUE = command.OPERVALUE;
            }
        }
    }
    reschedule();
    return withNote(makeOper(&row, command, isArpSet, true, ctrlText("直接执行已下发"), when), note);
}

HtOperationLog ScadaRuntime::Private::cancel(const ControlCommand& command)
{
    const qint64 when = nowMs();
    const TargetKey key(command.targetKind, command.CTRLSIGNALID);
    const bool wantArpSet = command.targetKind == control_target::ArpSet;
    HtOperationLog expired;
    if (takeExpired(key, when, &expired)) {
        return expired;
    }
    RtControl rowView;
    bool isArpSet = wantArpSet;
    bool isVirtual = false;
    const bool found = resolveTarget(command.targetKind, command.CTRLSIGNALID, command.CONTROLTYPE,
                                     &rowView, &isArpSet, &isVirtual);
    const RtControl* row = found ? &rowView : 0;
    const auto sessionIt = sessions.constFind(key);
    if (sessionIt == sessions.constEnd()) {
        return makeOper(row, command, isArpSet, false, ctrlText("未选择"), when);
    }
    if (!sameSource(sessionIt.value(), command)) {
        return makeOper(row, command, isArpSet, false, ctrlText("来源与选择时不一致"), when);
    }
    sessions.remove(key);
    reschedule();
    return makeOper(row, command, isArpSet, true, ctrlText("撤销"), when);
}

HtOperationLog ScadaRuntime::Private::confirm(qint64 targetKind, qint64 id, bool deviceOk)
{
    const qint64 when = nowMs();
    const TargetKey key(targetKind, id);
    HtOperationLog expired;
    if (takeExpired(key, when, &expired)) {
        return expired;
    }
    auto sessionIt = sessions.find(key);
    if (sessionIt == sessions.end() || sessionIt.value().phase != control_phase::Executing) {
        HtOperationLog log;
        log.ok = false;
        log.LOCALID = ++operSeq;
        log.CTRLSIGID = id;
        log.targetKind = targetKind;
        log.STARTTIME = when;
        log.OPERATIONRESULT = ctrlText("未执行");
        return log;
    }
    const Session session = sessionIt.value();
    sessions.remove(key);
    reschedule();
    if (deviceOk) {
        return makeSessionOper(session, true, ctrlText("执行成功"), when);
    }
    return makeSessionOper(session, false, ctrlText("装置拒绝"), when);
}

bool ScadaRuntime::Private::abortSession(qint64 targetKind, qint64 id)
{
    const TargetKey key(targetKind, id);
    if (sessions.remove(key) == 0) {
        return false;
    }
    reschedule();
    return true;
}

bool ScadaRuntime::Private::controlSession(qint64 targetKind, qint64 id,
                                           ControlSessionInfo* out) const
{
    const auto it = sessions.constFind(TargetKey(targetKind, id));
    if (it == sessions.constEnd()) {
        return false;
    }
    const Session& session = it.value();
    out->phase = session.phase;
    out->targetKind = session.targetKind;
    out->OPERTYPE = session.OPERTYPE;
    out->source = session.source;
    out->sourceChannel = session.sourceChannel;
    out->sourceName = session.sourceName;
    out->peerEndpoint = session.peerEndpoint;
    out->OPERATORNAME = session.OPERATORNAME;
    out->SUPERVISORNAME = session.SUPERVISORNAME;
    out->ticketId = session.ticketId;
    out->ticketItem = session.ticketItem;
    out->requestId = session.requestId;
    return true;
}

int ScadaRuntime::Private::controlPhase(qint64 targetKind, qint64 id) const
{
    const auto it = sessions.constFind(TargetKey(targetKind, id));
    if (it == sessions.constEnd()) {
        return control_phase::Idle;
    }
    return it.value().phase;
}

void ScadaRuntime::Private::pollDigital(DigitalSlot& slot, qint64 now, ScadaEvents* events)
{
    bool imageUpdated = false;
    if (slot.debounceOn && now >= slot.debounceDeadlineMs) {
        const qint64 value = slot.debounceValue;
        const qint64 when = slot.debounceTimeMs > 0 ? slot.debounceTimeMs : now;
        const bool soe = slot.debounceSoe;
        slot.debounceOn = false;
        acceptDigital(slot, value, when, soe, &events->cos, &events->soe, 0);
        imageUpdated = true;
    }
    QVector<DelayedCos> keepCos;
    for (int i = 0; i < slot.delayedCos.size(); ++i) {
        if (slot.delayedCos.at(i).deadlineMs <= now) {
            events->cos.append(slot.delayedCos.at(i).log);
            imageUpdated = true;
        } else {
            keepCos.append(slot.delayedCos.at(i));
        }
    }
    slot.delayedCos = keepCos;
    if (imageUpdated) {
        events->updatedDigitals.append(slot.row.YXSIGNALID);
    }
    QVector<DelayedSoe> keepSoe;
    for (int i = 0; i < slot.delayedSoe.size(); ++i) {
        if (slot.delayedSoe.at(i).deadlineMs <= now) {
            events->soe.append(slot.delayedSoe.at(i).log);
        } else {
            keepSoe.append(slot.delayedSoe.at(i));
        }
    }
    slot.delayedSoe = keepSoe;
    if (slot.seen && slot.row.ALWAYSONOFF != 0 && !slot.alwaysFired) {
        qint64 hold = 0;
        if (slot.row.REALVALUE == yx_value::Open) {
            hold = secondsToMs(slot.row.OPENALWAYSONOFF);
        } else if (slot.row.REALVALUE == yx_value::Close) {
            hold = secondsToMs(slot.row.CLOSEALWAYSONOFF);
        }
        if (hold > 0 && now >= slot.lastAcceptMs + hold) {
            slot.row.ABNORMALTIMES += 1;
            slot.alwaysFired = true;
        }
    }
}

void ScadaRuntime::Private::pollAnalog(AnalogSlot& slot, qint64 now, ScadaEvents* events)
{
    if (!slot.delayOn || now < slot.delayDeadlineMs) {
        return;
    }
    slot.delayOn = false;
    if (slot.row.ALARMAVAILBLE == 0 || quality::suppressesAlarm(slot.row.STATUS)) {
        return;
    }
    const int zone = stableZone(slot.row, slot.row.REALVALUE, slot.row.BREAKLIMIT);
    if (zone != slot.row.BREAKLIMIT) {
        commitZone(slot, zone, now, &events->limits);
        events->updatedAnalogs.append(slot.row.YCSIGNALID);
    }
}

ScadaEvents ScadaRuntime::Private::poll()
{
    ScadaEvents events;
    const qint64 now = nowMs();

    // 只处理定时索引里已经到期的点；没到期的点处理了也什么都不做，跳过它们结果相同。
    // 同一次 poll 里的事件按到期时间、再按点号排列。
    std::vector<qint64> dueIds;
    for (auto it = digitalDue.begin(); it != digitalDue.end() && it->first <= now; ++it) {
        dueIds.push_back(it->second);
    }
    for (std::size_t i = 0; i < dueIds.size(); ++i) {
        auto it = digitals.find(dueIds[i]);
        if (it != digitals.end()) {
            pollDigital(it.value(), now, &events);
            scheduleDigital(dueIds[i], it.value());
        }
    }
    dueIds.clear();
    for (auto it = analogDue.begin(); it != analogDue.end() && it->first <= now; ++it) {
        dueIds.push_back(it->second);
    }
    for (std::size_t i = 0; i < dueIds.size(); ++i) {
        auto it = analogs.find(dueIds[i]);
        if (it != analogs.end()) {
            pollAnalog(it.value(), now, &events);
            scheduleAnalog(dueIds[i], it.value());
        }
    }

    QVector<TargetKey> sessionKeys;
    for (auto it = sessions.constBegin(); it != sessions.constEnd(); ++it) {
        if (it.value().deadlineMs <= now) {
            sessionKeys.append(it.key());
        }
    }
    for (int i = 0; i < sessionKeys.size(); ++i) {
        HtOperationLog expired;
        if (takeExpired(sessionKeys.at(i), now, &expired)) {
            events.controls.append(expired);
        }
    }

    reschedule();
    return events;
}

ScadaRuntime::ScadaRuntime(QObject* parent)
    : QObject(parent)
    , d_(new Private(this))
{
}

ScadaRuntime::~ScadaRuntime()
{
    if (d_ && d_->tick) {
        d_->tick->stop();
        d_->tick->disconnect();
    }
}

void ScadaRuntime::onTick()
{
    if (!d_ || d_->manualClock) {
        return;
    }
    appendEvents(&d_->carried, d_->poll());
}

void ScadaRuntime::setNowMs(qint64 nowMs)
{
    d_->setNowMs(nowMs);
}

void ScadaRuntime::useSystemClock()
{
    d_->useSystemClock();
}

qint64 ScadaRuntime::nowMs() const
{
    return d_->nowMs();
}

void ScadaRuntime::setSysInfo(const SysInfo& info)
{
    d_->sys = info;
}

SysInfo ScadaRuntime::sysInfo() const
{
    return d_->sys;
}

void ScadaRuntime::setOperTimeoutOverrideMs(qint64 ms)
{
    d_->operTimeoutOverrideMs = ms;
}

qint64 ScadaRuntime::operTimeoutMs() const
{
    return d_->operTimeoutMs();
}

void ScadaRuntime::setDigital(const RtDigital& row)
{
    d_->setDigital(row);
}

bool ScadaRuntime::hasDigital(qint64 YXSIGNALID) const
{
    return d_->hasDigital(YXSIGNALID);
}

RtDigital ScadaRuntime::digital(qint64 YXSIGNALID) const
{
    return d_->digital(YXSIGNALID);
}

bool ScadaRuntime::digitalRuntimeState(qint64 YXSIGNALID, qint64* realValue, qint64* status,
                                       qint64* timeTag) const
{
    return d_->digitalRuntimeState(YXSIGNALID, realValue, status, timeTag);
}

qint64 ScadaRuntime::linkedDigitalId(qint64 CTRLSIGNALID) const
{
    return d_->linkedDigitalId(CTRLSIGNALID);
}

void ScadaRuntime::setAnalog(const RtAnalog& row)
{
    d_->setAnalog(row);
}

bool ScadaRuntime::hasAnalog(qint64 YCSIGNALID) const
{
    return d_->hasAnalog(YCSIGNALID);
}

RtAnalog ScadaRuntime::analog(qint64 YCSIGNALID) const
{
    return d_->analog(YCSIGNALID);
}

bool ScadaRuntime::analogRuntimeState(qint64 YCSIGNALID, double* realValue, qint64* status,
                                      qint64* timeTag, qint64* breakLimit) const
{
    return d_->analogRuntimeState(YCSIGNALID, realValue, status, timeTag, breakLimit);
}

QVector<qint64> ScadaRuntime::analogIds() const
{
    return d_->analogs.keys().toVector();
}

QVector<qint64> ScadaRuntime::digitalIds() const
{
    return d_->digitals.keys().toVector();
}

void ScadaRuntime::setControl(const RtControl& row)
{
    d_->setControl(row);
}

void ScadaRuntime::reconfigureControl(const RtControl& row)
{
    if (row.CTRLSIGNALID > 0) {
        // 只换配置行，进行中的会话（选择后等执行）留着。
        d_->controlRows.insert(row.CTRLSIGNALID, row);
    }
}

void ScadaRuntime::removeControl(qint64 CTRLSIGNALID)
{
    d_->controlRows.remove(CTRLSIGNALID);
}

void ScadaRuntime::setSetpoint(const ArpSet& row)
{
    d_->setSetpoint(row);
}

void ScadaRuntime::reconfigureSetpoint(const ArpSet& row)
{
    if (row.YSSIGNALID > 0) {
        d_->setpointRows.insert(row.YSSIGNALID, row);
    }
}

void ScadaRuntime::removeSetpoint(qint64 YSSIGNALID)
{
    d_->setpointRows.remove(YSSIGNALID);
}

bool ScadaRuntime::hasSetpoint(qint64 YSSIGNALID) const
{
    return d_->hasSetpoint(YSSIGNALID);
}

ArpSet ScadaRuntime::setpoint(qint64 YSSIGNALID) const
{
    return d_->setpoint(YSSIGNALID);
}

QVector<qint64> ScadaRuntime::setpointIds() const
{
    return d_->setpointRows.keys().toVector();
}

void ScadaRuntime::setUnitModels(const QVector<CfgUnitModel>& models)
{
    d_->virtualModels.clear();
    for (int i = 0; i < models.size(); ++i) {
        if (models.at(i).UNITMODELID > 0 && models.at(i).VIRTUALFLAG != 0) {
            d_->virtualModels.insert(models.at(i).UNITMODELID);
        }
    }
}

void ScadaRuntime::setUnits(const QVector<RtUnit>& units)
{
    d_->unitToModel.clear();
    d_->units.clear();
    for (int i = 0; i < units.size(); ++i) {
        const RtUnit& u = units.at(i);
        if (u.UNITID > 0) {
            d_->units.insert(u.UNITID, u);
            if (u.UNITMODELID > 0) {
                d_->unitToModel.insert(u.UNITID, u.UNITMODELID);
            }
        }
    }
}

bool ScadaRuntime::isVirtualTarget(qint64 targetKind, qint64 signalId) const
{
    return d_->isVirtualTarget(targetKind, signalId);
}

void ScadaRuntime::reconfigureAnalog(const RtAnalog& row)
{
    d_->reconfigureAnalog(row);
}

void ScadaRuntime::reconfigureDigital(const RtDigital& row)
{
    d_->reconfigureDigital(row);
}

void ScadaRuntime::removeAnalog(qint64 YCSIGNALID)
{
    d_->removePoint(true, YCSIGNALID);
}

void ScadaRuntime::removeDigital(qint64 YXSIGNALID)
{
    d_->removePoint(false, YXSIGNALID);
}

QVector<qint64> ScadaRuntime::controlIds() const
{
    return d_->controlRows.keys().toVector();
}

bool ScadaRuntime::hasControl(qint64 CTRLSIGNALID) const
{
    return d_->hasControl(CTRLSIGNALID);
}

RtControl ScadaRuntime::control(qint64 CTRLSIGNALID) const
{
    return d_->control(CTRLSIGNALID);
}

void ScadaRuntime::setBays(const QVector<CfgBay>& bays)
{
    d_->bays.clear();
    for (int i = 0; i < bays.size(); ++i) {
        if (bays.at(i).BAYID > 0) {
            d_->bays.insert(bays.at(i).BAYID, bays.at(i));
        }
    }
}

void ScadaRuntime::setEquips(const QVector<CfgEquip>& equips)
{
    d_->equips.clear();
    for (int i = 0; i < equips.size(); ++i) {
        if (equips.at(i).EQUIPID > 0) {
            d_->equips.insert(equips.at(i).EQUIPID, equips.at(i));
        }
    }
}

void ScadaRuntime::reconfigureBay(const CfgBay& bay)
{
    if (bay.BAYID > 0) {
        d_->bays.insert(bay.BAYID, bay);
    }
}

void ScadaRuntime::removeBay(qint64 BAYID)
{
    d_->bays.remove(BAYID);
}

void ScadaRuntime::reconfigureEquip(const CfgEquip& equip)
{
    if (equip.EQUIPID > 0) {
        d_->equips.insert(equip.EQUIPID, equip);
    }
}

void ScadaRuntime::removeEquip(qint64 EQUIPID)
{
    d_->equips.remove(EQUIPID);
}

void ScadaRuntime::setSignModels(const QVector<CfgSignModel>& models)
{
    d_->signModels.clear();
    for (int i = 0; i < models.size(); ++i) {
        if (models.at(i).SIGNID > 0) {
            d_->signModels.insert(models.at(i).SIGNID, models.at(i));
        }
    }
}

void ScadaRuntime::setActiveSigns(const QVector<ActiveSign>& signs)
{
    d_->activeSigns = signs;
}

void ScadaRuntime::setWfVerifier(WfVerifyCallback verifier)
{
    d_->wfVerifier = std::move(verifier);
}

DigitalUpdateResult ScadaRuntime::applyDigital(qint64 YXSIGNALID, const DigitalSample& sample)
{
    return d_->applyDigital(YXSIGNALID, sample);
}

AnalogUpdateResult ScadaRuntime::applyAnalog(qint64 YCSIGNALID, const AnalogSample& sample)
{
    return d_->applyAnalog(YCSIGNALID, sample);
}

HtOperationLog ScadaRuntime::select(const ControlCommand& command)
{
    return d_->select(command);
}

HtOperationLog ScadaRuntime::execute(const ControlCommand& command)
{
    return d_->execute(command);
}

HtOperationLog ScadaRuntime::directExecute(const ControlCommand& command)
{
    return d_->directExecute(command);
}

HtOperationLog ScadaRuntime::cancel(const ControlCommand& command)
{
    return d_->cancel(command);
}

HtOperationLog ScadaRuntime::confirm(qint64 CTRLSIGNALID, bool deviceOk)
{
    return d_->confirm(control_target::Control, CTRLSIGNALID, deviceOk);
}

HtOperationLog ScadaRuntime::confirm(qint64 targetKind, qint64 signalId, bool deviceOk)
{
    return d_->confirm(targetKind, signalId, deviceOk);
}

bool ScadaRuntime::abortSession(qint64 CTRLSIGNALID)
{
    return d_->abortSession(control_target::Control, CTRLSIGNALID);
}

bool ScadaRuntime::abortSession(qint64 targetKind, qint64 signalId)
{
    return d_->abortSession(targetKind, signalId);
}

int ScadaRuntime::controlPhase(qint64 CTRLSIGNALID) const
{
    return d_->controlPhase(control_target::Control, CTRLSIGNALID);
}

int ScadaRuntime::controlPhase(qint64 targetKind, qint64 signalId) const
{
    return d_->controlPhase(targetKind, signalId);
}

void ScadaRuntime::Private::clearControlSessions()
{
    sessions.clear();
    carried.controls.clear();
    reschedule();
}

bool ScadaRuntime::controlSession(qint64 CTRLSIGNALID, ControlSessionInfo* out) const
{
    return d_->controlSession(control_target::Control, CTRLSIGNALID, out);
}

bool ScadaRuntime::controlSession(qint64 targetKind, qint64 signalId, ControlSessionInfo* out) const
{
    return d_->controlSession(targetKind, signalId, out);
}

void ScadaRuntime::clearControlSessions()
{
    d_->clearControlSessions();
}

qint64 ScadaRuntime::nextOperationId()
{
    return ++d_->operSeq;
}

void ScadaRuntime::setSequences(qint64 lastCos, qint64 lastSoe, qint64 lastLimit, qint64 lastOper)
{
    d_->cosSeq = lastCos;
    d_->soeSeq = lastSoe;
    d_->limitSeq = lastLimit;
    d_->operSeq = lastOper;
}

ScadaEvents ScadaRuntime::poll()
{
    const ScadaEvents fresh = d_->poll();
    if (d_->carried.cos.isEmpty() && d_->carried.soe.isEmpty() && d_->carried.limits.isEmpty()
        && d_->carried.controls.isEmpty() && d_->carried.updatedDigitals.isEmpty()
        && d_->carried.updatedAnalogs.isEmpty()) {
        return fresh;
    }
    // 定时器先结算的事件更早，排在前面。
    ScadaEvents out = d_->carried;
    d_->carried = ScadaEvents();
    appendEvents(&out, fresh);
    return out;
}

}  // namespace scada
}  // namespace arp
