#ifndef ARP_RTDB_RTDB_MNG_H
#define ARP_RTDB_RTDB_MNG_H

#include "arp/rtdb/export.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace arp {
namespace rtdb {

// rtdbmng 实时库。两种后端，接口相同：
//   进程内：open() 在本进程的一块内存里建库，供单进程自检和本地试验。
//   跨进程：createShared() 由宿主进程（arp_rtdbmng）建共享段并常驻；
//           attachShared() 由其他进程附着。段名 arp3000.<实例名>.rtdb。
//           互斥锁是段内的锁字，带持锁者进程号和心跳计数。持锁者死掉时，
//           等待方在超时后接管并修复段，见 rtdb_shm_layout.h。实例名不写死站名。
//
// 遥测点值用 RTANALOG 已有列，遥信和 SOE 点值用 RTDIGITAL 已有列，遥脉用 RTPOWER 已有列：
//   REALVALUE       值
//   STATUS          品质
//   CURRENTTIMETAG  时间。原列是 DATE，这里按 Unix 纪元毫秒存放。
// 主键是 YCSIGNALID、YXSIGNALID、YMSIGNALID。
// 命令队列用 RTCONTROL 已有列：CTRLSIGNALID、CONTROLTYPE、OPERTYPE、SETTINGVALUE。
// controlStep 是进程间消息字段（选择、执行、撤销），不是数据库列；取值见 scada 的 records.h。
// 遥控结果队列的字段：CTRLSIGNALID、controlStep、resultCode（取值同样见 records.h）、CURRENTTIMETAG。
//
// 断面按主键覆盖，记录保留到 close。队列是先进先出。
// 队列已满时这一笔整笔拒绝，断面和队列都保持原样。
//
// 并发（布局 15）：写入、出队持段锁；读断面（readYc、read*Batch、manualState、readManualPoints）和读段头里的
// 单字状态（nodeRole、dataBeatMs、配置版本、已占用槽数）不加段锁，按序号锁读出一致的值，扫全库不挡写入。
// 成批读不是整批同一时刻的快照：每个点各自一致。
//
// 可选的 WriteStatus *status 出参（缺省不要）区分「正常，只是没有数据」和「出错」：
//   kOk           操作做了。读断面时返回值说明点在不在，出队、游标读时返回值是条数（可以是 0）。
//   kNotOpen      库没打开
//   kSystemError  加段锁超时（持锁者卡住）
//   kBadArgument  出参指针为空，或参数不对
//   kNoMemory     出参的缓冲分配不出来

enum WriteStatus {
    kOk = 0,
    kNotOpen = 1,
    kBadArgument = 2,
    kNoSlot = 3,
    kQueueFull = 4,
    kAlreadyOpen = 5,
    kNoMemory = 6,
    kNoSegment = 7,    // attachShared：共享段不存在，宿主未启动或实例名不对
    kBadLayout = 8,    // attachShared：版本、容量头或布局校验不过
    kSystemError = 9   // 共享段系统调用失败，或加锁超时
};

enum QueueKind {
    kQueueYc = 0,
    kQueueYx = 1,
    kQueueSoe = 2,
    kQueueCommand = 3,
    kQueueControlResult = 4,
    kQueueControlDown = 5,
    kQueueAck = 6,
    kQueueYm = 7,
    kQueueManual = 8,
    kQueueVirtualDown = 9
};

// 人工置数与封锁。点表类型，同时是 ManualCommand::pointType 的取值。
enum ManualPointType {
    ManualPointAnalog = 1,   // 遥测（RTANALOG，YCSIGNALID）
    ManualPointDigital = 2,  // 遥信，含双点（RTDIGITAL，YXSIGNALID）
    ManualPointPower = 3     // 遥脉（RTPOWER，YMSIGNALID）
};

// 断面上一个点的人工状态，存在断面槽里。非 0 时前置的 writeYc、writeYx、writeYm 照常入队，
// 但不改这个点的断面（不闪回现场值）；只写断面的接口（updateYcImage、writePower 等，scada 回写
// 与双机同步用）不受它约束。
enum ManualState {
    ManualStateNone = 0,
    ManualStateSet = 1,      // 置数：断面是人工值，品质带 Substituted（0x20）
    ManualStateBlocked = 2   // 封锁：断面冻结在封锁时的值，品质带 Blocked（0x10）
};

// 本机节点的运行角色，存在段头里：主备节点（arp_standby）按判定结果写，scada 每轮读。
// 取值与 RTNODEINFO.MAINSLAVESTATUS 相同（arp/standby/column_values.h）。
enum NodeRole {
    NodeRoleUnknown = 0,  // 没有主备节点或还没判定：scada 单机照常工作
    NodeRoleMaster = 1,   // 主：scada 照常工作
    NodeRoleStandby = 2   // 备：scada 取空队列但不产生事件、不执行遥控，事件与断面由主机同步过来
};

// ManualCommand::action 的取值。
enum ManualAction {
    ManualActionSet = 1,      // 置数（值在 value）；已置数的点再置数改为新值
    ManualActionCancel = 2,   // 取消置数，恢复最近的现场值与品质
    ManualActionBlock = 3,    // 封锁：冻结当前值，不接收更新
    ManualActionUnblock = 4   // 解除封锁，恢复最近的现场值与品质
};

// 断面槽数和队列深度。0 表示这块不接收对应数据。负值会被 open 拒绝。
struct Capacity {
    int analogPoints;
    int digitalPoints;
    int ycQueue;
    int yxQueue;
    int soeQueue;
    int commandQueue;
    int powerPoints;
    int controlResultQueue;
    int controlDownQueue;
    int ackQueue;
    // 遥脉（累计量，RTPOWER）队列深度。0 表示不接收 writeYm，只能用 writePower 写断面。
    int ymQueue;
    // 人工操作（置数、封锁）队列深度。0 表示不接收 writeManual。
    int manualQueue;
    // 布局 18：自动遥调邮箱目标上限（0 表示关闭自动遥调邮箱）。
    int autoSetpointSlots;
    // 布局 18：虚装置下行队列深度（0 表示不接收 writeVirtualDown）。
    int virtualDownQueue;

    Capacity()
        : analogPoints(0)
        , digitalPoints(0)
        , ycQueue(0)
        , yxQueue(0)
        , soeQueue(0)
        , commandQueue(0)
        , powerPoints(0)
        , controlResultQueue(0)
        , controlDownQueue(0)
        , ackQueue(0)
        , ymQueue(0)
        , manualQueue(0)
        , autoSetpointSlots(0)
        , virtualDownQueue(0)
    {
    }
};

// 现场数据心跳停了多久算送数据的进程停了（毫秒）。前置每秒写一次（RtdbMng::beatData）。
const std::int64_t kDataSilentMs = 10000;

// 段头里的配置版本（布局 14）。generation 是宿主每发现一次配置库版本变化加一的计数，0 表示宿主还没读到；
// version 是配置库的改库版本（CFGMODIFYINDEXLOG 最大的 INDEXID，没有记录时为 0）。
struct ConfigStamp {
    std::uint32_t generation;
    std::int64_t version;

    ConfigStamp()
        : generation(0)
        , version(0)
    {
    }
};

// 遥测断面值。BREAKLIMIT 是越限状态（RTANALOG 已有列），由 scada 判越限时写入断面。
struct AnalogValue {
    // 全部字段为 0 的一条（值初始化）。不加构造函数，结构仍是 trivial，可以整条拷进共享段。
    static AnalogValue empty() { return AnalogValue(); }

    std::int64_t YCSIGNALID;
    double REALVALUE;
    std::int64_t STATUS;
    std::int64_t CURRENTTIMETAG;
    std::int64_t BREAKLIMIT;
};

// 遥测无死区原始采集值（布局 18）：供闭环控制引擎读取未经 SENSITY 死区回滚的真实前置采样与单调新鲜度。
struct AnalogRawValue {
    static AnalogRawValue empty() { return AnalogRawValue(); }

    std::int64_t YCSIGNALID;
    double REALVALUE;       // SCADA 处理后的断面值
    double rawFieldValue;   // 前置原始无死区工程值（updateYcImage 不覆盖）
    std::int64_t rawFieldMonoMs;  // 前置写入时的系统单调时钟毫秒（0 表示从未由前置写入）
    std::int64_t STATUS;
    std::int64_t CURRENTTIMETAG;
    std::int32_t manual;    // ManualState
    std::int32_t reserved;
};

// 遥信断面值。unacked 是变位未确认标志（进程间字段，不是数据库列）：
// scada 变位时置 1，收到确认后清 0。前置写 writeYx 时不改它。
struct DigitalValue {
    // 全部字段为 0 的一条（值初始化）。不加构造函数，结构仍是 trivial，可以整条拷进共享段。
    static DigitalValue empty() { return DigitalValue(); }

    std::int64_t YXSIGNALID;
    double REALVALUE;
    std::int64_t STATUS;
    std::int64_t CURRENTTIMETAG;
    std::int64_t unacked;
};

struct SoeValue {
    // 全部字段为 0 的一条（值初始化）。不加构造函数，结构仍是 trivial，可以整条拷进共享段。
    static SoeValue empty() { return SoeValue(); }

    std::int64_t YXSIGNALID;
    double REALVALUE;
    std::int64_t STATUS;
    std::int64_t CURRENTTIMETAG;
};

struct PowerValue {
    // 全部字段为 0 的一条（值初始化）。不加构造函数，结构仍是 trivial，可以整条拷进共享段。
    static PowerValue empty() { return PowerValue(); }

    std::int64_t YMSIGNALID;
    double REALVALUE;
    std::int64_t STATUS;
    std::int64_t CURRENTTIMETAG;
};

// CommandValue::wfResult 的取值：人机在下发遥控前调五防校验（arp_wf），把结果随命令带给 scada。
enum WfResult {
    WfResultUnchecked = 0,   // 未经五防：没有五防（SYSINFOTABLE.ISWFEXIST 为 0）或该遥控免校验
    WfResultPassed = 1,      // 五防通过
    WfResultRejected = 2,    // 五防不通过，违反的规则在 wfRuleId
    WfResultUnavailable = 3  // 五防不可用（五防机超时、断线）
};

// CommandValue::source 的取值（布局 13 起）：遥控、遥调从哪里来。scada 按它和远方/就地位置放行
// （SYSINFOTABLE.REMOTELOCALLOCK 投入时：远方只收调度的，就地只收本站的），并写进 HTOPERATIONLOG.ORIGSTATION。
enum CommandSource {
    CommandSourceUnknown = 0,     // 没填来源（布局 13 以前的写法）：scada 按本站处理
    CommandSourceLocalHmi = 1,    // 本站人机：运行主程序上的单项遥控、遥调
    CommandSourceTicket = 2,      // 本站操作票：票内遥控
    CommandSourceDispatch = 3,    // 调度：前置调度转发通道收到的主站命令
    CommandSourceAuto = 4,        // 自动控制（布局 18）：AGVC/EMS 自动离散动作（过五防与操作日志，不受站级远方/就地约束）
    CommandSourceMaintDebug = 5   // 维护调试对点：维护账户单人诊断遥控/遥调/遥设（经五防与挂牌校验，豁免双人异名监护）
};

// 控制目标表种类（布局 18）：消除 RTCONTROL.CTRLSIGNALID 与 ARPSET.YSSIGNALID 主键空间撞号。
enum SetpointTargetKind {
    SetpointTargetControl = 0,  // RTCONTROL.CTRLSIGNALID
    SetpointTargetArpSet = 1    // ARPSET.YSSIGNALID
};

// 二元组控制目标键（popControlDownForTargets 等接口按 (targetKind, targetId) 排序匹配）。
struct ControlTargetKey {
    std::int64_t targetKind;
    std::int64_t targetId;
};

// 自动遥调邮箱优先级（布局 18）。
enum AutoSetpointPriority {
    AutoPriorityFast = 1,    // 一次调频 / 防逆流快切（抢占常规遥调）
    AutoPriorityNormal = 2   // AGC / AVC / EMS 常规调节
};

// 自动遥调邮箱标志位（AutoSetpointRequest::flags）。
enum AutoSetpointFlags {
    AutoFlagNone = 0,
    AutoFlagPeriodicRefresh = 0x01,  // 值未变化也按周期刷新下发
    AutoFlagNeedCheckValue = 0x02,   // 需要返校核对（ARPSET.NEEDCHECKVALUE）
    AutoFlagFast = 0x04              // 快环一次调频/防逆流标记
};

// 自动遥调邮箱响应状态（AutoSetpointResponse::state）。
enum AutoSetpointState {
    AutoIdle = 0,
    AutoQueued = 1,
    AutoSent = 2,
    AutoDone = 3,
    AutoFailed = 4,
    AutoExpired = 5,
    AutoSuperseded = 6,
    AutoHeldByManual = 7,
    AutoStaleEpoch = 8,
    AutoNoBinding = 9
};

// 自动遥调邮箱请求半区（控制引擎批量写，前置无锁读）。
struct AutoSetpointRequest {
    static AutoSetpointRequest empty() { return AutoSetpointRequest(); }

    std::int64_t targetKind;        // SetpointTargetKind (0=RTCONTROL, 1=ARPSET)
    std::int64_t targetId;          // CTRLSIGNALID 或 YSSIGNALID
    double value;                   // 工程值
    std::int32_t CONTROLTYPE;       // -1 按绑定；否则只允许设点类 4/5/6（非设点类型被硬拒绝）
    std::int32_t objectId;          // AGVCADJUSTOBJ.AGVCADJUSTOBJID
    std::uint64_t reqSeq;           // 写入时由实时库自增并回填（从 1 起）
    std::uint32_t issuerEpoch;      // 发令时的 roleEpoch()
    std::uint16_t priority;         // AutoSetpointPriority (1 快抢占 / 2 常规)
    std::uint16_t flags;            // AutoSetpointFlags 掩码
    std::int64_t validUntilMonoMs;  // 单调时钟截止时刻（0 表示不限期）
};

// 自动遥调邮箱响应半区（前置写，控制引擎无锁读）。
struct AutoSetpointResponse {
    static AutoSetpointResponse empty() { return AutoSetpointResponse(); }

    std::uint64_t ackReqSeq;        // 对应的 AutoSetpointRequest::reqSeq
    std::int32_t state;             // AutoSetpointState
    std::int32_t reserved;
    std::int64_t resultCode;        // scada::control_result
    double lastSentValue;           // 最近一次成功送达设备的工程值
    std::int64_t ackMonoMs;         // 回执时的本机单调时钟毫秒
};

// 遥控命令（命令队列 writeCommand，遥控下行队列 writeControlDown 用同一个记录）。
// 字段约定只增不改；以后要加字段时在末尾追加并升布局版本。controlStep 起的字段都是进程间消息字段，不是数据库列。
//   wfResult        WfResult
//   wfRuleId        五防不通过时违反的规则（CFGWFRULE.RULEID），否则 0
//   operatorName    操作人，UTF-8，超过 63 字节截断，以 0 结尾；scada 写 HTOPERATIONLOG.OPERATORNAME
//   supervisorName  监护人，同上；写 HTOPERATIONLOG.SUPERVISORNAME
//   ticketId        票内遥控时的操作票号，单项遥控为 0
//   ticketItem      票内遥控时的项号，单项遥控为 0
//   requestId       请求编号（布局 12 起）：发起方每写一条命令用 newRequestId() 取一个，scada 写这条请求的结论时带回，
//                   发起方按它对结论；0 表示没有编号（这样的请求读不到对得上的结论）
//   source          来源 CommandSource（布局 13 起）
//   sourcePort      调度来的：调度通道挂接的端口 CFGCOMMPORT.PORTID；本站为 0
//   sourceChannel   调度来的：调度通道 CFGDIAODU.DIAODUID；本站为 0
//   sourceName      来源名称，UTF-8，同 operatorName 的截断规则：调度来的是通道名（挂接端口的 PORTNAME），本站可以为空
//   CURRENTTIMETAG  布局 17 起：命令发起时刻（Unix 纪元毫秒）；为 0 时 writeCommand 自动补当前时刻，scada 与转发链路据此拒绝超期/重放命令
// 写命令时整条先值初始化（CommandValue command = CommandValue();），没用到的字段才都是 0。
struct CommandValue {
    // 全部字段为 0 的一条（值初始化）。不加构造函数，结构仍是 trivial，可以整条拷进共享段。
    static CommandValue empty() { return CommandValue(); }

    std::int64_t CTRLSIGNALID;
    std::int64_t CONTROLTYPE;
    std::int64_t OPERTYPE;
    double SETTINGVALUE;
    // 控制阶段：选择、执行、撤销。
    std::int64_t controlStep;
    std::int64_t wfResult;
    std::int64_t wfRuleId;
    char operatorName[64];
    char supervisorName[64];
    std::int64_t ticketId;
    std::int64_t ticketItem;
    std::int64_t requestId;
    std::int64_t source;
    std::int64_t sourcePort;
    std::int64_t sourceChannel;
    char sourceName[64];
    std::int64_t CURRENTTIMETAG;
    // 布局 18：目标表种类 SetpointTargetKind（0=RTCONTROL，1=ARPSET），默认 0 兼容既有代码。
    std::int64_t targetKind;
    // 布局 19：全链路控制溯源（对端 IP:Port 及 OA；入站原始控制帧字节，最多 64 字节）。
    char peerEndpoint[64];
    std::uint16_t rawFrameLen;
    std::uint8_t rawFrame[64];
    std::uint8_t rawFrameReserved[6];
};

// ControlResult::source 的取值：结果队列里有两种记录。
enum ControlResultSource {
    ControlResultSourceFront = 0,  // 前置：装置对一个阶段的回执，scada 取出后确认、写 HTOPERATIONLOG
    ControlResultSourceScada = 1   // scada：每条遥控请求的结论，给人机、操作票用只读游标读（scada 自己取到时跳过）
};

// 遥控结果（结果队列 writeControlResult / popControlResult / readControlResultSince）。
// resultCode 的取值由 scada 的 records.h 的 control_result 定义（0 成功、1 拒绝、2 超时、3 未选择），这里只存整数。
// 字段约定只增不改；布局 11 起在末尾追加：
//   source                ControlResultSource；前置写的是 0
//   ticketId、ticketItem   票内遥控的票号与项号：scada 写的取自命令，前置写的为 0
//   reason                结论文字（即 HTOPERATIONLOG.OPERATIONRESULT），UTF-8，超过 63 字节在字符边界截断，以 0 结尾
//   requestId             布局 12 起：scada 写的是这条结论所属请求的编号（CommandValue::requestId），前置写的为 0
// 写结果时整条先值初始化（ControlResult result = ControlResult();）。
struct ControlResult {
    // 全部字段为 0 的一条（值初始化）。不加构造函数，结构仍是 trivial，可以整条拷进共享段。
    static ControlResult empty() { return ControlResult(); }

    std::int64_t CTRLSIGNALID;
    std::int64_t controlStep;
    std::int64_t resultCode;
    std::int64_t CURRENTTIMETAG;
    std::int64_t source;
    std::int64_t ticketId;
    std::int64_t ticketItem;
    char reason[64];
    std::int64_t requestId;
    // 布局 18：目标表种类 SetpointTargetKind（0=RTCONTROL，1=ARPSET），默认 0 兼容既有代码。
    std::int64_t targetKind;
    // 布局 19：目标装置/对端地址及前置下发/装置回执的原始报文（各最多 64 字节）。
    char peerEndpoint[64];
    std::uint16_t txFrameLen;
    std::uint16_t rxFrameLen;
    std::uint32_t frameReserved;
    std::uint8_t txFrame[64];
    std::uint8_t rxFrame[64];
};

// 变位确认。人机写入，scada 消费：清除遥信断面上的未确认标志，并把对应 HTCOSLOG 行的
// FLAGACK、ACKPERSON 写库。ackPerson 是确认人的 UTF-8 字节，超过 63 字节截断。
struct AckValue {
    // 全部字段为 0 的一条（值初始化）。不加构造函数，结构仍是 trivial，可以整条拷进共享段。
    static AckValue empty() { return AckValue(); }

    std::int64_t YXSIGNALID;
    std::int64_t CURRENTTIMETAG;
    char ackPerson[64];
};

// 人工操作命令。人机写入（writeManual），scada 消费（popManual）后执行并写 HTOPERATIONLOG。
// 字段约定只增不改；以后要加字段时在末尾追加并升布局版本。
//   action          ManualAction
//   pointType       ManualPointType
//   pointId         YCSIGNALID、YXSIGNALID 或 YMSIGNALID
//   value           置数值（只有置数用）。遥信是 0 到 3 的整数，取值与前置写 writeYx 的相同（单点、双点）
//   CURRENTTIMETAG  操作时刻（Unix 纪元毫秒）；0 表示由 scada 取执行时刻
//   operatorName    操作人，UTF-8，超过 63 字节截断，以 0 结尾
struct ManualCommand {
    // 全部字段为 0 的一条（值初始化）。不加构造函数，结构仍是 trivial，可以整条拷进共享段。
    static ManualCommand empty() { return ManualCommand(); }

    std::int64_t action;
    std::int64_t pointType;
    std::int64_t pointId;
    double value;
    std::int64_t CURRENTTIMETAG;
    char operatorName[64];
};

// 只读游标。每个读者自己保存一份，读取时不消费队列，scada 的出队照旧。
// next 是下一条要读的累计序号（从 0 计）。落后到已被覆盖时，读取会报告跳过的条数。
struct QueueCursor {
    std::uint64_t next;

    QueueCursor()
        : next(0)
    {
    }
};

// 遥控请求编号（CommandValue::requestId）：高 32 位是本进程号，低 32 位是从随机起点自增的序号，
// 跨进程唯一（同一进程号重新起来时起点不同），不会是 0。线程安全。
ARP_RTDB_EXPORT std::int64_t newRequestId();

// 定长文本字段（AckValue::ackPerson、ManualCommand::operatorName、CommandValue 的操作人、监护人与来源名称）。
// copyUtf8Field：UTF-8 文本写进 size 字节的字段，超过 size - 1 字节时在字符边界上截断（不留半个汉字），其余补 0。
// utf8Field：读出字段里的文本，到第一个 0 为止，没有 0 时取满 size 字节。
ARP_RTDB_EXPORT void copyUtf8Field(const std::string &utf8, char *field, std::size_t size);
ARP_RTDB_EXPORT std::string utf8Field(const char *field, std::size_t size);

// 把原始报文切片（最多 dstSize 字节）拷入定长缓冲区并返回实际拷贝字节数；空输入清空并返回 0。
inline std::uint16_t copyRawFrame(const void *src, std::size_t srcLen, std::uint8_t *dst,
                                  std::size_t dstSize)
{
    if (dst == nullptr || dstSize == 0) {
        return 0;
    }
    std::memset(dst, 0, dstSize);
    if (src == nullptr || srcLen == 0) {
        return 0;
    }
    const std::size_t n = srcLen < dstSize ? srcLen : dstSize;
    std::memcpy(dst, src, n);
    return static_cast<std::uint16_t>(n);
}

// 整个进程共用 instance() 持有的那一个库句柄。
class ARP_RTDB_EXPORT RtdbMng {
public:
    static RtdbMng &instance();

    ~RtdbMng();

    // 实例名只允许 1 到 64 个字符：字母、数字、下划线、连字符。
    static bool validInstanceName(const std::string &instanceName);

    // 进程内后端。
    WriteStatus open(const Capacity &capacity);

    // 跨进程后端。宿主调用一次：建段、写布局头。
    // 同名段还有别的进程附着着（宿主重启了，前置、scada 等还在用）时不新建，接管这个段：断面、队列不动，
    // 现场数据不断，容量以现有段为准，adoptedSegment() 为真。布局对不上（只换了一部分程序）返回 kBadLayout。
    WriteStatus createShared(const std::string &instanceName, const Capacity &capacity);
    bool adoptedSegment() const;
    // 其他进程调用：只附着已有段，校验版本、容量头和布局，不创建。
    WriteStatus attachShared(const std::string &instanceName);

    // 释放本进程的映射。宿主释放后，段在最后一个附着者分离时由系统回收。
    void close();
    bool isOpen() const;
    bool isShared() const;

    // open、createShared、attachShared 成功后是共享内存字节数，close 之后为 0。
    std::uint32_t sharedBytes() const;
    // 段里的容量（点数上限、各队列深度），建段时由宿主定，附着方从容量头读。
    // 写入因容量被拒（kNoSlot、kQueueFull）时报告上限用。未打开时全为 0。
    Capacity capacity() const;

    // 共享段被接管的次数。持锁者死掉、心跳停了，等待方接管时加一，用于告警。
    std::uint32_t takeoverCount() const;

    // 配置版本（布局 14）。宿主调 publishConfigVersion：与段里记的不同，或还没发布过时写入并把 generation
    // 加一；相同时不动。各进程每轮读 configStamp，generation 变了再查库。未打开时 configStamp 全 0。
    WriteStatus publishConfigVersion(std::int64_t version);
    ConfigStamp configStamp() const;
    // 现场数据心跳（布局 14）：送现场数据的进程至少每秒写一次当前时刻（纪元毫秒）；dataBeatMs 读出最近一次，
    // 0 表示还没有谁写过（没有前置的节点，比如只开人机）。
    WriteStatus beatData(std::int64_t nowMs);
    std::int64_t dataBeatMs() const;
    // 心跳写过、又停了超过 kDataSilentMs：送数据的进程停了或崩了，断面上的值不再刷新。nowMs 用墙上时间
    // （心跳是墙上时间）。从没写过心跳时为假。
    bool dataStale(std::int64_t nowMs) const;

    // 写入遥测断面，并压入遥测队列。
    WriteStatus writeYc(const AnalogValue &value);
    // 写入遥信断面，并压入遥信队列。
    WriteStatus writeYx(const DigitalValue &value);
    // 只压入 SOE 队列，不改遥信断面。
    WriteStatus writeSoe(const SoeValue &value);
    // 只压入命令队列。
    WriteStatus writeCommand(const CommandValue &value);
    // 只写入遥脉断面，不进队列（双机同步回写断面时用）。
    WriteStatus writePower(const PowerValue &value);
    // 写入遥脉断面，并压入遥脉队列：前置收到累计量（IEC 104 的 M_IT_NA_1、M_IT_TB_1 等）时用，
    // 与 writeYc 一样，队列满时整笔拒绝（kQueueFull），断面也不改。未配置遥脉队列时同样是 kQueueFull，
    // 这时改用 writePower。scada 消费队列，历史存储照旧用 readPower 读断面。
    WriteStatus writeYm(const PowerValue &value);
    // 只压入遥控结果队列。
    WriteStatus writeControlResult(const ControlResult &value);
    // 遥控下行：scada 把通过状态机的阶段命令写进下行队列，前置取走下发。
    WriteStatus writeControlDown(const CommandValue &value);
    // 虚装置下行（布局 18）：scada 把归属 VIRTUALFLAG=1 虚装置的命令写进虚装置队列，控制引擎消费并回执。
    WriteStatus writeVirtualDown(const CommandValue &value);
    // 挂牌变更门铃（布局 18）：scada 在 HISSIGNDATA 变更时递增，控制引擎据此 100ms 内重装挂牌闭锁集。
    void bumpSignGeneration();
    std::uint32_t signGeneration() const;
    // 控制引擎心跳（布局 18）：arp_mod_agvc 周期写入纪元毫秒，供人机与监控检测控制引擎存活。
    WriteStatus beatControl(std::int64_t nowMs);
    std::int64_t controlBeatMs() const;
    // 自动遥调邮箱门铃与已占用槽数（布局 18）：无锁原子读，前置看门铃变化再扫描缓存槽号。
    std::uint32_t autoSetpointSeq() const;
    int autoSetpointCount() const;
    // 批量写入自动遥调邮箱（布局 18）：按 kBatchChunk 分块持段锁写请求半区，回填 reqSeq 并递增 autoSetpointSeq；
    // 非设点类 CONTROLTYPE（合并禁区）直接置对应 statuses[i] = kBadArgument 拒收，槽满置 kNoSlot 跳过。
    // 返回成功写入的条数。
    int writeAutoSetpoints(std::vector<AutoSetpointRequest> *requests,
                           std::vector<WriteStatus> *statuses = nullptr,
                           WriteStatus *lastStatus = nullptr);
    // 无锁查找自动遥调邮箱槽号（(targetKind, targetId) -> 槽下标，未找到或未开邮箱返回 -1）。
    int findAutoSetpointSlot(std::int64_t targetKind, std::int64_t targetId) const;
    // 邮箱槽表的总槽数（2 的幂，用于前置缓存边界检查或遍历）。未打开或关闭邮箱返回 0。
    int autoSetpointSlotTableSize() const;
    // 按槽号无锁读请求半区与响应半区（任一参数可为 nullptr）。空槽或越界返回 false。
    bool readAutoSetpointAt(int slotIndex,
                            AutoSetpointRequest *requestOut,
                            AutoSetpointResponse *responseOut,
                            WriteStatus *status = nullptr) const;
    // 按 (targetKind, targetId) 无锁读邮箱请求与响应。未找到返回 false。
    bool readAutoSetpoint(std::int64_t targetKind,
                          std::int64_t targetId,
                          AutoSetpointRequest *requestOut,
                          AutoSetpointResponse *responseOut,
                          WriteStatus *status = nullptr) const;
    // 前置按槽号回写自动遥调响应半区（不触碰请求半区缓存行，零伪共享）。
    WriteStatus ackAutoSetpointAt(int slotIndex, const AutoSetpointResponse &response);
    // 双机升主激活或降备清扫：将所有待发（ackReqSeq < reqSeq）且 issuerEpoch != currentEpoch 的槽标为 AutoStaleEpoch。
    int invalidateAutoSetpointsForEpoch(std::uint32_t currentEpoch,
                                        std::int64_t nowMonotonicMs = 0);
    // 只更新断面，不进队列。scada 把品质、越限状态、未确认标志回写到段里时用，
    // 避免自己消费自己写的数据。
    WriteStatus updateYcImage(const AnalogValue &value);
    WriteStatus updateYxImage(const DigitalValue &value);
    // 现场值队列满时的断面兜底写入：仅当点不在人工置数/封锁态时更新值、品质、时标（保留已有 BREAKLIMIT/unacked），
    // 并递增 overflowGeneration() 通知 scada 核对断面与运行库状态。
    WriteStatus updateYcImageFromField(const AnalogValue &value);
    WriteStatus updateYxImageFromField(const DigitalValue &value);
    WriteStatus updatePowerImageFromField(const PowerValue &value);
    // 成批断面兜底写入：每批按 kBatchChunk 分块加锁，仅在整批至少写入一条后递增一次 overflowGeneration()。
    int updateYcImagesFromField(const std::vector<AnalogValue> &values,
                                WriteStatus *status = nullptr);
    int updateYxImagesFromField(const std::vector<DigitalValue> &values,
                                WriteStatus *status = nullptr);
    int updatePowerImagesFromField(const std::vector<PowerValue> &values,
                                   WriteStatus *status = nullptr);
    // 记录一次队列溢出事件（递增 overflowGeneration）。
    void recordQueueOverflow();
    // 成批按顺序回写多条断面，每条的语义同 updateYcImage / updateYxImage。
    // 返回写成的条数；槽满写不进的那条跳过（*status 为 kNoSlot）。每 kBatchChunk 条放一次段锁，
    // 大批量不一直占着锁。加锁超时时停下，返回已写成的条数，*status 为 kSystemError；未打开为 kNotOpen。
    int updateYcImages(const std::vector<AnalogValue> &values, WriteStatus *status = nullptr,
                       bool clearOverflow = false);
    int updateYxImages(const std::vector<DigitalValue> &values, WriteStatus *status = nullptr,
                       bool clearOverflow = false);
    // 遥脉断面成批写，每条语义同 writePower（只写断面，不进队列）。双机同步的备机用。
    int writePowers(const std::vector<PowerValue> &values, WriteStatus *status = nullptr);
    // 前置成批写现场数据，每条的语义与背压同 writeYc / writeYx / writeYm / writeSoe：
    //   - 断面没有空槽（kNoSlot）的那条跳过，这条既不改断面也不入队，接着写后面的；
    //   - 队列满（kQueueFull）时停下，这条和后面的都不写（断面、队列都不动），scada 取走后由调用方重发；
    //   - 加锁超时（kSystemError）或未打开（kNotOpen）时停下。
    // 返回写成的条数（不含跳过的 kNoSlot）。*lastStatus 全部写成时是 kOk，否则是最后一次被拒的原因。
    // 可选的 *processed 记录本次已处理完的条数（含跳过的 kNoSlot）：提前停下时从 values[*processed]
    // 继续重发，不会把前面已写成的点重复入队。每 kBatchChunk 条放一次段锁。
    int writeYcBatch(const std::vector<AnalogValue> &values,
                     WriteStatus *lastStatus = nullptr,
                     std::size_t *processed = nullptr);
    int writeYxBatch(const std::vector<DigitalValue> &values,
                     WriteStatus *lastStatus = nullptr,
                     std::size_t *processed = nullptr);
    int writeYmBatch(const std::vector<PowerValue> &values,
                     WriteStatus *lastStatus = nullptr,
                     std::size_t *processed = nullptr);
    int writeSoeBatch(const std::vector<SoeValue> &values,
                      WriteStatus *lastStatus = nullptr,
                      std::size_t *processed = nullptr);
    // 成批写、成批回写每次持段锁处理的最多条数。一条几十纳秒，256 条十几微秒，在别的进程自旋等锁的
    // 窗口（50 微秒）以内，等锁的不会退到睡眠（Windows 上一睡就是 15.6 毫秒）。
    static const int kBatchChunk = 256;
    // 变位确认：人机写入，scada 消费。
    WriteStatus writeAck(const AckValue &value);
    // 节点角色（NodeRole）。setNodeRole 由主备节点调用；nodeRole 未打开时返回 -1。
    WriteStatus setNodeRole(int role);
    int nodeRole() const;
    // 本机跨进程一致的系统单调时钟毫秒（Windows GetTickCount64 / Linux CLOCK_MONOTONIC，恒大于 0）。
    static std::int64_t monotonicNowMs();
    // 角色租约默认有效期（毫秒）：arp_standby 每 200 ms 续写；超时未续约（如主备进程崩死）则降为备机。
    static const std::int64_t kRoleLeaseTtlMs = 2000;
    // 发布带任期与单调时钟租约的节点角色（布局 16）。redundant 为真时启用双机 fail-safe 保护。
    WriteStatus publishNodeRole(int role, std::uint32_t epoch, std::int64_t leaseMonotonicMs,
                                bool redundant = true);
    // 在段头上标记本实例是否运行在双机冗余模式（arp_rtdbmng --redundant 启动时设置，或由 arp_standby 设置）。
    WriteStatus setRedundantMode(bool enabled);
    bool redundantMode() const;
    std::int64_t roleLeaseMs() const;
    std::uint32_t roleEpoch() const;
    // 综合单双机模式与角色租约后的有效运行角色：
    //   - 未打开返回 -1；
    //   - 单机模式（!redundantMode()）返回原始 nodeRole()；
    //   - 双机模式（redundantMode()）仅当 nodeRole() == NodeRoleMaster 且租约未过期时返回 NodeRoleMaster，
    //     其余（NodeRoleUnknown、未续约、租约过期）一律 fail-safe 返回 NodeRoleStandby。
    int effectiveNodeRole(std::int64_t nowMonotonicMs = 0,
                          std::int64_t leaseTtlMs = kRoleLeaseTtlMs) const;
    // 队列溢出代次（布局 16）：每次队列满但断面仍被更新时加一，scada 可据此触发全量断面核对。
    std::uint32_t overflowGeneration() const;
    // 人工置数与封锁：人机写入命令，scada 消费并执行。
    WriteStatus writeManual(const ManualCommand &value);
    // scada 执行人工操作时用：一次加锁写断面（点不在断面里时建槽）并设人工状态（ManualState）。
    // 置数、封锁时 state 是 ManualStateSet / ManualStateBlocked；取消、解除时给恢复的值和 ManualStateNone。
    WriteStatus setManualYc(const AnalogValue &value, int state);
    WriteStatus setManualYx(const DigitalValue &value, int state);
    WriteStatus setManualPower(const PowerValue &value, int state);
    // 一个点的人工状态（ManualState）；点不在断面里、未打开或类型不对时返回 -1。
    int manualState(int pointType, std::int64_t pointId) const;
    // 列出一个点表里人工状态非 0 的点（遍历断面槽表）。ids、states 一一对应，返回点数。
    // 值、品质与时标用 readYc / readYx / readPower 读；操作人与时刻在 scada 的本机记录和 HTOPERATIONLOG 里。
    int readManualPoints(int pointType, std::vector<std::int64_t> *ids,
                         std::vector<int> *states) const;

    // 读一个点的断面，不加段锁。点在断面里返回真；不在、未打开或出错返回假，原因看 *status。
    bool readYc(std::int64_t ycSignalId, AnalogValue *out, WriteStatus *status = nullptr) const;
    bool readYx(std::int64_t yxSignalId, DigitalValue *out, WriteStatus *status = nullptr) const;
    bool readPower(std::int64_t ymSignalId, PowerValue *out, WriteStatus *status = nullptr) const;

    // 按 ID 列表批量读，不加段锁。out、found 与 ids 一一对应：found[i] 为假表示该点不在断面里，
    // out[i] 无效。返回找到的点数。ids 为空时立即返回 0。出错时全部为未找到，返回 0。
    int readYcBatch(const std::vector<std::int64_t> &ids,
                    std::vector<AnalogValue> *out,
                    std::vector<bool> *found,
                    WriteStatus *status = nullptr) const;
    // 布局 18：批量无锁读取遥测原始无死区工程值与单调时钟新鲜度（供闭环控制消除 SENSITY 回滚污染）。
    int readYcRawBatch(const std::vector<std::int64_t> &ids,
                       std::vector<AnalogRawValue> *out,
                       std::vector<bool> *found,
                       WriteStatus *status = nullptr) const;
    int readYxBatch(const std::vector<std::int64_t> &ids,
                    std::vector<DigitalValue> *out,
                    std::vector<bool> *found,
                    WriteStatus *status = nullptr) const;
    int readPowerBatch(const std::vector<std::int64_t> &ids,
                       std::vector<PowerValue> *out,
                       std::vector<bool> *found,
                       WriteStatus *status = nullptr) const;

    bool popYc(AnalogValue *out);
    bool popYx(DigitalValue *out);
    bool popSoe(SoeValue *out);
    bool popCommand(CommandValue *out);
    bool popControlResult(ControlResult *out);
    bool popControlDown(CommandValue *out);
    // 按已升序排列的 (targetKind, targetId) 归属集合过滤出队：若队首不属于本前置集合则保留在队内不误弹。
    bool popControlDownForTargets(const ControlTargetKey *sortedTargets,
                                  std::size_t targetCount,
                                  CommandValue *out);
    // 虚装置下行出队（布局 18）：控制引擎消费。
    bool popVirtualDown(CommandValue *out);
    // 按已升序排列的 (targetKind, targetId) 归属集合过滤虚装置下行队列，支持 arp_mod_agvc 与 arp_mod_seqctrl 共存。
    bool popVirtualDownForTargets(const ControlTargetKey *sortedTargets,
                                  std::size_t targetCount,
                                  CommandValue *out);
    bool popAck(AckValue *out);
    // 一次加锁最多取出 maxCount 条，按先进先出追加到 out 末尾，返回取出的条数。
    // 成批消费时比逐条 popYc / popYx 少加锁。队列空返回 0（*status 为 kOk）；出错返回 0，原因见 *status。
    int popYcBatch(std::vector<AnalogValue> *out, int maxCount, WriteStatus *status = nullptr);
    int popYxBatch(std::vector<DigitalValue> *out, int maxCount, WriteStatus *status = nullptr);
    // 遥脉队列，语义同 popYc、popYcBatch。
    bool popYm(PowerValue *out);
    int popYmBatch(std::vector<PowerValue> *out, int maxCount, WriteStatus *status = nullptr);
    // SOE 队列，语义同 popYcBatch。
    int popSoeBatch(std::vector<SoeValue> *out, int maxCount, WriteStatus *status = nullptr);
    bool popManual(ManualCommand *out);

    // 只读游标：读者各自保存 QueueCursor，读取不动 head 与 count，不影响出队。
    // cursorAtEnd 返回当前末尾：之后入队的才读得到。游标默认构造时位于最老的位置（0）。
    // read*Since 先清空 out 再最多读 maxCount 条，返回实际读到的条数；*lost 是本次因被覆盖而跳过的条数。
    // 九条队列都可以开游标。kind 不对时返回位于 0 的游标，*status 为 kBadArgument。
    QueueCursor cursorAtEnd(QueueKind kind, WriteStatus *status = nullptr) const;
    // 确认队列与命令队列的只读游标：主备节点据此把本机人机的确认、遥控请求转给主机，
    // 不影响 scada 出队。
    int readAckSince(QueueCursor *cursor, std::vector<AckValue> *out, int maxCount,
                     std::uint64_t *lost, WriteStatus *status = nullptr) const;
    int readCommandSince(QueueCursor *cursor, std::vector<CommandValue> *out, int maxCount,
                         std::uint64_t *lost, WriteStatus *status = nullptr) const;
    int readManualSince(QueueCursor *cursor, std::vector<ManualCommand> *out, int maxCount,
                        std::uint64_t *lost, WriteStatus *status = nullptr) const;
    // 结果队列的只读游标：人机、操作票读 scada 写的遥控结论（source 为 ControlResultSourceScada），
    // 不影响 scada 出队。用法见 README「遥控结果给人机」。
    int readControlResultSince(QueueCursor *cursor, std::vector<ControlResult> *out, int maxCount,
                               std::uint64_t *lost, WriteStatus *status = nullptr) const;
    // 遥控下行队列的只读游标：调试、监视用，不影响前置出队。
    int readControlDownSince(QueueCursor *cursor, std::vector<CommandValue> *out, int maxCount,
                             std::uint64_t *lost, WriteStatus *status = nullptr) const;
    // 虚装置下行队列只读游标（布局 18）。
    int readVirtualDownSince(QueueCursor *cursor, std::vector<CommandValue> *out, int maxCount,
                             std::uint64_t *lost, WriteStatus *status = nullptr) const;
    int readSoeSince(QueueCursor *cursor, std::vector<SoeValue> *out, int maxCount,
                     std::uint64_t *lost, WriteStatus *status = nullptr) const;
    int readYcSince(QueueCursor *cursor, std::vector<AnalogValue> *out, int maxCount,
                    std::uint64_t *lost, WriteStatus *status = nullptr) const;
    int readYxSince(QueueCursor *cursor, std::vector<DigitalValue> *out, int maxCount,
                    std::uint64_t *lost, WriteStatus *status = nullptr) const;
    int readYmSince(QueueCursor *cursor, std::vector<PowerValue> *out, int maxCount,
                    std::uint64_t *lost, WriteStatus *status = nullptr) const;

    int queueCount(QueueKind kind) const;
    int ycCount() const;
    int yxCount() const;
    int soeCount() const;
    int commandCount() const;
    int controlResultCount() const;
    int controlDownCount() const;
    int virtualDownCount() const;
    int ackCount() const;
    int ymCount() const;
    int manualCount() const;
    int analogCount() const;
    int digitalCount() const;
    int powerCount() const;

private:
    RtdbMng();
    RtdbMng(const RtdbMng &) = delete;
    RtdbMng &operator=(const RtdbMng &) = delete;

    // 调用方须已持有块生存期读锁或进程内互斥量（跨进程写路径还须持有段锁）。
    bool usable() const;

    struct Impl;
    Impl *m_impl;
};

} // namespace rtdb
} // namespace arp

#endif
