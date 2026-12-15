#ifndef ARP_AGVC_TYPES_H
#define ARP_AGVC_TYPES_H

#include "arp/rtdb/rtdb_mng.h"

#include <QtCore/QString>
#include <QtCore/QVector>
#include <QtGlobal>

#include <cstdint>

namespace arp {
namespace agvc {

// 对应 docs/data/agvc-conventions.md 的数据库约定（AGVC 关系配置表 CFGAGVCPARAM/CFGAGVCUNIT/CFGAGVCVIRTUAL 豁免零新表）。
const qint64 kFileTypePackage = 21;   // FILECONF.FILETYPE：策略包（加密二进制 ARPCTL2\0）
const qint64 kFileTypeRunState = 22;  // FILECONF.FILETYPE：冷启动运行态快照
const qint64 kFileTypeRunData = 23;   // FILECONF.FILETYPE：当日运行数据快照

const qint64 kHtAgvcFileSnapshot = 1;  // HTAGVCFILE.HTAGVCFILETYPE：策略发布快照
const qint64 kHtAgvcFileDailyKpi = 2;  // HTAGVCFILE.HTAGVCFILETYPE：日 KPI 归档
const qint64 kHtAgvcFileState = 3;     // HTAGVCFILE.HTAGVCFILETYPE：状态归档

enum AdjustObjType {
    AdjustObjRenewableAgvc = 1,  // 新能源场站 AGC/AVC
    AdjustObjStorageEms = 2,     // 储能/微网 EMS
    AdjustObjHybrid = 3          // 风光储混合
};

enum RecType {
    RecTargetAccept = 1,  // 目标受理
    RecRegulate = 2,      // 调节输出
    RecDiscrete = 3,      // 离散动作
    RecLockChange = 4,    // 闭锁/解锁
    RecModeChange = 5,    // 投退/模式切换
    RecConfig = 6,        // 配置热重载
    RecFault = 7          // 异常告警
};

enum ActTactic {
    ActAgc = 1,
    ActAvc = 2,
    ActPfr = 3,
    ActAntiBackflow = 4,
    ActDemand = 5,
    ActPeakValley = 6,
    ActSocBalance = 7,
    ActSchedule = 8
};

enum class UnitKind {
    Inverter = 1,  // 光伏逆变器 / 风机
    Pcs = 2,       // 储能变流器 PCS
    Svg = 3        // 静止无功发生器 SVG / STATCOM
};

enum class AgcTargetSource {
    Hold = 0,      // 保持当前出力
    Dispatch = 1,  // 调度 104 目标（虚装置下发）
    Schedule = 2   // 本站计划目标
};

enum class AgcAllocPolicy {
    EqualMargin = 0,   // 等裕度比例分配
    Proportional = 1,  // 按额定容量等比例分配
    Priority = 2       // 按优先级顺序分配（限电恢复优先）
};

enum class AvcMode {
    Voltage = 0,      // 母线电压目标（kV）
    Reactive = 1,     // 并网点无功目标（Mvar）
    PowerFactor = 2   // 功率因数目标（cos phi）
};

enum class PqConflictPolicy {
    ActivePriority = 0,       // 有功优先（默认）
    VoltageEmergencyYield = 1  // 母线电压严重越限且 SVG 满发时临时让渡有功
};

enum class PfrMode {
    Disabled = 0,
    External = 1,  // 默认：外部专用快频装置协调 + 冻结反向 AGC
    Software = 2   // 直连高速以太网储能 PCS 可选 50ms 软件下垂快环
};

// 四级闭锁诊断位字（回写虚装置闭锁诊断 YC，供人机逐位翻译中文原因）。
enum LockBit {
    LockNone = 0,
    LockNotMaster = 1 << 0,       // 非主机或主备租约过期
    LockDataStale = 1 << 1,       // 前置现场数据心跳静默超时
    LockBreakerOpen = 1 << 2,     // 并网主开关分位
    LockEmergencyStop = 1 << 3,   // 急停/消防联锁动作
    LockDebugMode = 1 << 4,       // AGVCISDEBUG=1 调试演练态（物理零发令）
    LockGridMeasureBad = 1 << 5,  // 并网点测量品质无效或被人工置数
    LockNoHealthyUnit = 1 << 6,   // 无可调健康机组
    LockCrcMismatch = 1 << 7,     // 主备分库策略包 CRC32 不一致（升主联锁退开环）
    LockExternalPfr = 1 << 8,     // 外部一次调频动作中（冻结反向 AGC）
    LockManualHeld = 1 << 9       // 存在机组处于人工保持窗
};

// 单台可控设备（逆变器 / 风机 / PCS / SVG）配置。
struct UnitConfig {
    qint64 unitId;
    qint64 equipId;
    qint64 bayId;
    qint64 siteId;
    QString name;
    UnitKind kind;
    int priority;            // 越小越优先
    bool enabled;
    bool fastEthernetPcs;    // 直连高速以太网储能 PCS（允许 50ms 软件 PFR 快环）

    // 测点绑定（<=0 表示未配置）
    qint64 pMeasYcId;        // 实测有功 YC（MW）
    qint64 qMeasYcId;        // 实测无功 YC（Mvar）
    qint64 onlineYxId;       // 并网/运行状态 YX（1=在线）
    qint64 commFaultYxId;    // 通信故障 YX（1=故障）
    qint64 localLockYxId;    // 装置就地/不可调闭锁 YX（1=闭锁）

    // 下行设定值目标（走车道 A 128B 邮箱，仅允许设点类）
    qint64 pSetTargetKind;   // rtdb::SetpointTargetKind (0=RTCONTROL, 1=ARPSET)
    qint64 pSetTargetId;     // <=0 表示不可调有功（例如纯 SVG）
    qint32 pSetControlType;  // -1 按前置绑定，否则 4/5/6

    qint64 qSetTargetKind;
    qint64 qSetTargetId;     // <=0 表示不可调无功
    qint32 qSetControlType;

    // 物理限值与死区
    double pRated;           // 额定有功（MW）
    double pMin;             // 有功下限（MW，储能可负）
    double pMax;             // 有功上限（MW）
    double qMin;             // 无功下限（Mvar，通常为负）
    double qMax;             // 无功上限（Mvar）
    double sRated;           // 额定视在功率（MVA，0 表示不限圆）
    double pDeadband;        // 单机有功下发死区（MW）
    double qDeadband;        // 单机无功下发死区（Mvar）

    UnitConfig()
        : unitId(0)
        , equipId(0)
        , bayId(0)
        , siteId(0)
        , name()
        , kind(UnitKind::Inverter)
        , priority(100)
        , enabled(true)
        , fastEthernetPcs(false)
        , pMeasYcId(0)
        , qMeasYcId(0)
        , onlineYxId(0)
        , commFaultYxId(0)
        , localLockYxId(0)
        , pSetTargetKind(rtdb::SetpointTargetArpSet)
        , pSetTargetId(0)
        , pSetControlType(-1)
        , qSetTargetKind(rtdb::SetpointTargetArpSet)
        , qSetTargetId(0)
        , qSetControlType(-1)
        , pRated(10.0)
        , pMin(0.0)
        , pMax(10.0)
        , qMin(-5.0)
        , qMax(5.0)
        , sRated(11.0)
        , pDeadband(0.05)
        , qDeadband(0.05)
    {
    }
};

// 虚装置（CFGUNITMODEL.VIRTUALFLAG=1）命令与返送点映射（<=0 表示未绑定）。
struct VirtualPointMap {
    qint64 virtualUnitId;

    // 调度/人机经 kQueueVirtualDown 下发的命令目标
    qint64 agcTargetKind;
    qint64 agcTargetCmdId;
    qint64 avcTargetKind;
    qint64 avcTargetCmdId;
    qint64 agcEnableCmdId;    // RTCONTROL：合=投 AGC，分=退 AGC
    qint64 avcEnableCmdId;    // RTCONTROL：合=投 AVC，分=退 AVC
    qint64 debugModeCmdId;    // RTCONTROL：合=进调试态，分=退调试态
    qint64 remoteModeCmdId;   // RTCONTROL：合=远方(调度)，分=就地(本站)

    // 控制引擎回写实时库的虚装置返送 YC（同时经 ImageSync 同步至备机实现无扰跟踪）
    qint64 activePTargetYcId;   // 当前生效 AGC 目标（MW）
    qint64 activeQTargetYcId;   // 当前生效 AVC 目标（kV/Mvar/PF）
    qint64 pCapMaxYcId;         // 全站当前可调有功上限（MW）
    qint64 pCapMinYcId;         // 全站当前可调有功下限（MW）
    qint64 qCapMaxYcId;         // 全站当前可调无功上限（Mvar）
    qint64 qCapMinYcId;         // 全站当前可调无功下限（Mvar）
    qint64 agcIntegralYcId;     // AGC PI 积分（供备机跟踪）
    qint64 avcIntegralYcId;     // AVC PI 积分（供备机跟踪）
    qint64 agcRampedYcId;       // AGC 斜坡当前值（供备机跟踪）
    qint64 lockMaskYcId;        // 四级闭锁位字
    qint64 packageCrcYcId;      // 策略包 CRC32（供备机核对一致性）

    // 返送 YX
    qint64 agcOnYxId;
    qint64 avcOnYxId;
    qint64 remoteYxId;
    qint64 debugYxId;
    qint64 lockedYxId;

    VirtualPointMap()
        : virtualUnitId(0)
        , agcTargetKind(rtdb::SetpointTargetArpSet)
        , agcTargetCmdId(0)
        , avcTargetKind(rtdb::SetpointTargetArpSet)
        , avcTargetCmdId(0)
        , agcEnableCmdId(0)
        , avcEnableCmdId(0)
        , debugModeCmdId(0)
        , remoteModeCmdId(0)
        , activePTargetYcId(0)
        , activeQTargetYcId(0)
        , pCapMaxYcId(0)
        , pCapMinYcId(0)
        , qCapMaxYcId(0)
        , qCapMinYcId(0)
        , agcIntegralYcId(0)
        , avcIntegralYcId(0)
        , agcRampedYcId(0)
        , lockMaskYcId(0)
        , packageCrcYcId(0)
        , agcOnYxId(0)
        , avcOnYxId(0)
        , remoteYxId(0)
        , debugYxId(0)
        , lockedYxId(0)
    {
    }
};

struct AgcConfig {
    bool enabled;
    AgcTargetSource targetSource;
    AgcAllocPolicy allocPolicy;
    double scheduleTargetMw;
    double pMinStationMw;
    double pMaxStationMw;
    double deadbandMw;
    double rampMwPerMin;
    double kp;
    double ki;
    double integralLimitMw;
    int periodMs;

    AgcConfig()
        : enabled(true)
        , targetSource(AgcTargetSource::Dispatch)
        , allocPolicy(AgcAllocPolicy::EqualMargin)
        , scheduleTargetMw(0.0)
        , pMinStationMw(0.0)
        , pMaxStationMw(100.0)
        , deadbandMw(0.2)
        , rampMwPerMin(60.0)
        , kp(0.25)
        , ki(0.08)
        , integralLimitMw(20.0)
        , periodMs(1000)
    {
    }
};

struct AvcConfig {
    bool enabled;
    AvcMode mode;
    PqConflictPolicy pqPolicy;
    double targetVoltageKv;
    double targetReactiveMvar;
    double targetPowerFactor;
    double vMinKv;
    double vMaxKv;
    double vEmergLowKv;
    double vEmergHighKv;
    double qMinStationMvar;
    double qMaxStationMvar;
    double vDeadbandKv;
    double qDeadbandMvar;
    double pfDeadband;
    double vGainMvarPerKv;    // 电压偏差换算无功增益（Mvar/kV）
    double kp;
    double ki;
    double integralLimitMvar;
    double svgReserveRatio;   // SVG 输出超过该比例时，平稳将稳态无功置换至逆变器/PCS
    double svgTransferStepMvar;
    int periodMs;

    AvcConfig()
        : enabled(false)
        , mode(AvcMode::Voltage)
        , pqPolicy(PqConflictPolicy::ActivePriority)
        , targetVoltageKv(35.0)
        , targetReactiveMvar(0.0)
        , targetPowerFactor(0.98)
        , vMinKv(32.0)
        , vMaxKv(38.0)
        , vEmergLowKv(33.0)
        , vEmergHighKv(37.2)
        , qMinStationMvar(-30.0)
        , qMaxStationMvar(30.0)
        , vDeadbandKv(0.15)
        , qDeadbandMvar(0.2)
        , pfDeadband(0.005)
        , vGainMvarPerKv(20.0)
        , kp(0.6)
        , ki(0.12)
        , integralLimitMvar(15.0)
        , svgReserveRatio(0.75)
        , svgTransferStepMvar(1.0)
        , periodMs(2000)
    {
    }
};

struct PfrConfig {
    PfrMode mode;
    double nominalFreqHz;
    double deadbandHz;
    double droopRatio;        // 调差系数（如 0.03 表示 3%）
    double maxDeltaPMw;
    qint64 externalActiveYxId;  // 外部快频装置动作信号 YX（1=动作中）
    int softwarePeriodMs;

    PfrConfig()
        : mode(PfrMode::External)
        , nominalFreqHz(50.0)
        , deadbandHz(0.03)
        , droopRatio(0.03)
        , maxDeltaPMw(10.0)
        , externalActiveYxId(0)
        , softwarePeriodMs(50)
    {
    }
};

// 单个调节对象（AGVCADJUSTOBJ）的完整策略包。
struct ObjectPackage {
    int schemaVersion;
    qint64 objectId;
    QString objectName;
    qint64 objectType;       // AdjustObjType
    qint64 siteId;
    QString siteName;
    bool debugMode;          // AGVCISDEBUG
    bool remoteMode;         // 1=远方接受调度目标，0=就地仅本站计划/保持

    // 并网点测点与硬安全闭锁信号
    qint64 gridPYcId;
    qint64 gridQYcId;
    qint64 gridVYcId;
    qint64 gridFreqYcId;
    qint64 gridBreakerYxId;     // <=0 不检查；>0 时须为 1（合位）才允许闭环
    qint64 emergencyStopYxId;   // <=0 不检查；>0 时为 1（动作）立即硬闭锁
    qint64 bayWfLockYxId;       // <=0 不检查；>0 时为 1（间隔闭锁）立即闭锁
    qint64 dataBeatTimeoutMs;   // 前置现场心跳静默超时（默认 2500ms）
    qint64 sampleMaxAgeMs;      // 单点采样新鲜度上限（0=不检查，默认 5000ms）
    qint64 setpointTtlMs;       // 自动遥调邮箱单次请求有效时长（默认 3000ms）

    AgcConfig agc;
    AvcConfig avc;
    PfrConfig pfr;
    VirtualPointMap virtualPoints;
    QVector<UnitConfig> units;

    // 解码或计算后填充的摘要（不参与规范二进制编码）
    quint32 crc32;
    QString sha256;
    bool siteKeyProtected;

    ObjectPackage()
        : schemaVersion(2)
        , objectId(0)
        , objectName()
        , objectType(AdjustObjRenewableAgvc)
        , siteId(-1)
        , siteName()
        , debugMode(false)
        , remoteMode(true)
        , gridPYcId(0)
        , gridQYcId(0)
        , gridVYcId(0)
        , gridFreqYcId(0)
        , gridBreakerYxId(0)
        , emergencyStopYxId(0)
        , bayWfLockYxId(0)
        , dataBeatTimeoutMs(2500)
        , sampleMaxAgeMs(5000)
        , setpointTtlMs(3000)
        , agc()
        , avc()
        , pfr()
        , virtualPoints()
        , units()
        , crc32(0)
        , sha256()
        , siteKeyProtected(false)
    {
    }
};

// 冷启动/热切换持久运行态（存 FILECONF FILETYPE=22）。
struct RuntimeSnapshot {
    qint64 objectId;
    bool agcOn;
    bool avcOn;
    bool debugMode;
    bool remoteMode;
    double activePTargetMw;
    double activeAvcTarget;
    double agcIntegralMw;
    double avcIntegralMvar;
    double agcRampedTargetMw;
    qint64 savedAtUtcMs;

    RuntimeSnapshot()
        : objectId(0)
        , agcOn(false)
        , avcOn(false)
        , debugMode(false)
        , remoteMode(true)
        , activePTargetMw(0.0)
        , activeAvcTarget(35.0)
        , agcIntegralMw(0.0)
        , avcIntegralMvar(0.0)
        , agcRampedTargetMw(0.0)
        , savedAtUtcMs(0)
    {
    }
};

struct AnalogSample {
    bool present;
    double value;
    qint64 status;
    qint64 monoMs;
    int manualState;

    AnalogSample()
        : present(false)
        , value(0.0)
        , status(0)
        , monoMs(0)
        , manualState(rtdb::ManualStateNone)
    {
    }
};

struct DigitalSample {
    bool present;
    int value;
    qint64 status;
    int manualState;

    DigitalSample()
        : present(false)
        , value(0)
        , status(0)
        , manualState(rtdb::ManualStateNone)
    {
    }
};

struct UnitRuntimeInput {
    AnalogSample pMeas;
    AnalogSample qMeas;
    DigitalSample online;
    DigitalSample commFault;
    DigitalSample localLock;
    bool signBlocked;       // HISSIGNDATA 挂牌闭锁
    bool manualHeld;        // 前置车道 M 人工保持窗（AutoHeldByManual）
    bool hasLastSentP;
    double lastSentP;
    bool hasLastSentQ;
    double lastSentQ;

    UnitRuntimeInput()
        : pMeas()
        , qMeas()
        , online()
        , commFault()
        , localLock()
        , signBlocked(false)
        , manualHeld(false)
        , hasLastSentP(false)
        , lastSentP(0.0)
        , hasLastSentQ(false)
        , lastSentQ(0.0)
    {
    }
};

// 单拍输入快照（纯内存结构，便于单元测试与物理仿真驱动）。
struct TickInput {
    qint64 nowUtcMs;
    qint64 nowMonoMs;
    int effectiveRole;          // rtdb::NodeRole
    quint32 roleEpoch;
    qint64 frontDataBeatUtcMs;  // rtdb::dataBeatMs()；0 表示单进程仿真未设心跳
    bool requireFrontBeat;

    AnalogSample gridP;
    AnalogSample gridQ;
    AnalogSample gridV;
    AnalogSample gridFreq;
    DigitalSample gridBreaker;
    DigitalSample emergencyStop;
    DigitalSample bayWfLock;
    DigitalSample externalPfrActive;

    // 备机跟踪用：从虚装置遥测镜像读到的主机状态
    bool hasPeerMirror;
    bool hasPeerActivePTarget;
    bool hasPeerActiveAvcTarget;
    bool hasPeerAgcIntegral;
    bool hasPeerAvcIntegral;
    bool hasPeerAgcRamped;
    bool hasPeerPackageCrc;
    double peerActivePTarget;
    double peerActiveAvcTarget;
    double peerAgcIntegral;
    double peerAvcIntegral;
    double peerAgcRamped;
    quint32 peerPackageCrc;

    QVector<UnitRuntimeInput> units;

    TickInput()
        : nowUtcMs(0)
        , nowMonoMs(0)
        , effectiveRole(rtdb::NodeRoleMaster)
        , roleEpoch(1)
        , frontDataBeatUtcMs(0)
        , requireFrontBeat(true)
        , gridP()
        , gridQ()
        , gridV()
        , gridFreq()
        , gridBreaker()
        , emergencyStop()
        , bayWfLock()
        , externalPfrActive()
        , hasPeerMirror(false)
        , hasPeerActivePTarget(true)
        , hasPeerActiveAvcTarget(true)
        , hasPeerAgcIntegral(true)
        , hasPeerAvcIntegral(true)
        , hasPeerAgcRamped(true)
        , hasPeerPackageCrc(true)
        , peerActivePTarget(0.0)
        , peerActiveAvcTarget(0.0)
        , peerAgcIntegral(0.0)
        , peerAvcIntegral(0.0)
        , peerAgcRamped(0.0)
        , peerPackageCrc(0)
        , units()
    {
    }
};

struct VqcLogEntry {
    qint64 siteId;
    QString siteName;
    qint64 deviceId;
    QString deviceName;
    QString tfUnitName;
    qint64 adjustSite;
    qint64 recType;
    qint64 actTactic;
    QString actResult;
    QString actSet;
    QString actInfoBefore;
    QString actInfoAfter;
    QString origStation;
    QString operatorName;
    qint64 utcMs;

    VqcLogEntry()
        : siteId(-1)
        , siteName()
        , deviceId(0)
        , deviceName()
        , tfUnitName()
        , adjustSite(0)
        , recType(RecRegulate)
        , actTactic(ActAgc)
        , actResult()
        , actSet()
        , actInfoBefore()
        , actInfoAfter()
        , origStation()
        , operatorName()
        , utcMs(0)
    {
    }
};

struct VirtualAnalogOut {
    qint64 signalId;
    double value;
};

struct VirtualDigitalOut {
    qint64 signalId;
    int value;
};

struct UnitTrialResult {
    qint64 unitId;
    bool available;
    double targetP;
    double targetQ;
};

struct TickOutput {
    quint32 lockMask;
    bool agcActive;
    bool avcActive;
    bool pfrActive;
    bool fastPreempt;
    double activePTargetMw;
    double activeAvcTarget;
    double stationPMaxMw;
    double stationPMinMw;
    double stationQMaxMvar;
    double stationQMinMvar;
    QVector<rtdb::AutoSetpointRequest> setpoints;
    QVector<VirtualAnalogOut> virtualAnalogs;
    QVector<VirtualDigitalOut> virtualDigitals;
    QVector<UnitTrialResult> trials;
    QVector<VqcLogEntry> logs;

    TickOutput()
        : lockMask(LockNone)
        , agcActive(false)
        , avcActive(false)
        , pfrActive(false)
        , fastPreempt(false)
        , activePTargetMw(0.0)
        , activeAvcTarget(0.0)
        , stationPMaxMw(0.0)
        , stationPMinMw(0.0)
        , stationQMaxMvar(0.0)
        , stationQMinMvar(0.0)
        , setpoints()
        , virtualAnalogs()
        , virtualDigitals()
        , trials()
        , logs()
    {
    }
};

struct VirtualCmdDecision {
    bool handled;
    bool accepted;
    QString reason;
    QVector<VqcLogEntry> logs;

    VirtualCmdDecision() : handled(false), accepted(false), reason(), logs() {}
};

// 静态校验目录（由配置库加载后传入 PackageValidator，检查测点、计算点与控制类型合法性）。
struct ValidationCatalog {
    bool populated;
    QVector<qint64> analogIds;
    QVector<qint64> calcAnalogIds;   // CALCID > 0 的遥测点（严禁作虚装置返送输出点）
    QVector<qint64> digitalIds;
    QVector<qint64> calcDigitalIds;  // CALCID > 0 的遥信点
    QVector<qint64> arpSetIds;
    QVector<qint64> controlIds;
    QVector<qint64> controlTypes;    // 与 controlIds 等长，对应 RTCONTROL.CONTROLTYPE

    ValidationCatalog() : populated(false) {}
};

struct ValidationIssue {
    bool isError;
    QString field;
    QString message;

    ValidationIssue() : isError(true), field(), message() {}
    ValidationIssue(bool err, const QString& f, const QString& msg)
        : isError(err), field(f), message(msg)
    {
    }
};

}  // namespace agvc
}  // namespace arp

#endif  // ARP_AGVC_TYPES_H
