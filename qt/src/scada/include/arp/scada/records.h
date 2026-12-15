#ifndef ARP_SCADA_RECORDS_H
#define ARP_SCADA_RECORDS_H

#include <QByteArray>
#include <QString>
#include <QVector>
#include <QtGlobal>

#include <cmath>

namespace arp {
namespace scada {

// 写入已有列的取值。不是新列。
namespace break_limit {
enum Value {
    Normal = 0,
    Top = 1,
    Bottom = 2,
    HiTop = 3,
    LowBottom = 4,
    Change = 5
};
}

// RTANALOG.ALARMAVAILBLE：5 位独立允许掩码（每位独立控制对应限值，不把 0.0 当未配置）。
namespace analog_alarm_mask {
enum Value {
    Top = 0x01,        // 越上限
    Bottom = 0x02,     // 越下限
    HiTop = 0x04,      // 越上上限
    LowBottom = 0x08,  // 越下下限
    Change = 0x10      // 变化越限
};
}

// RTDIGITAL.PROPERTY / RTANALOG.PROPERTY 属性位掩码。
namespace signal_property {
enum Value {
    Reverse = 0x20  // 极性取反（单点遥信原始采集值 0/1 反转；人工置数不反转）
};
}

namespace oper_type {
enum Value {
    Trip = 0,
    Close = 1,
    Stop = 2
};
}

namespace yx_value {
enum Value {
    Open = 0,
    Close = 1
};
}

// 控制阶段，写入实时库命令记录的 controlStep。进程间消息字段，不是数据库列。
namespace control_phase {
enum Value {
    Idle = 0,
    Selected = 1,
    Executing = 2,
    Cancel = 3
};
}

// 控制类型，对应 RTCONTROL.CONTROLTYPE。导出和已有代码里都没有现成取值，
// 这里是 L2 定的约定，待 L1 与前置确认后不再变动。
//
// 4 到 7 是 IEC 104 的设点与步调节。设点、步调节都在 RTCONTROL 里配一行（CONTROLTYPE 取下面的值），
// 走与遥控相同的选择、执行、撤销、超时和 HTOPERATIONLOG；命令记录（rtdb::CommandValue）的约定：
//   SetpointNormalized(4)  C_SE_NA_1(48) 归一化设定值：SETTINGVALUE 在 [-1, 1 - 2^-15] 内。
//   SetpointScaled(5)      C_SE_NB_1(49) 标度化设定值：SETTINGVALUE 是 [-32768, 32767] 内的整数。
//   SetpointFloat(6)       C_SE_NC_1(50) 短浮点设定值：SETTINGVALUE 是有限值，绝对值不超过 float 的最大值。
//   RegulatingStep(7)      C_RC_NA_1(47) 步调节：OPERTYPE 合(1) 升一档（RCS=2），分(0) 降一档（RCS=1）；
//                          急停(2) 与遥控一样要 YKALLOWSTOP。SETTINGVALUE 不用。
// 设点命令的 OPERTYPE 一律写合(1)，设定值放 SETTINGVALUE（RTCONTROL 同名列）。选择与执行要带同一个值，
// 执行时值变了拒绝。设点、步调节不查位置遥信（NEEDCHECKSTATE 只管开关的合分状态）。
// 请求与 RTCONTROL 行之一是设点或步调节时，两边的 CONTROLTYPE 必须相同；scada 把请求原样下发给前置，
// 前置按 CONTROLTYPE 选 ASDU，信息体地址按前置自己的绑定（CLOSEPOINTID 等）。
namespace control_type {
enum Value {
    SinglePoint = 0,
    DoublePoint = 1,
    ModbusCoil = 2,
    ModbusRegister = 3,
    SetpointNormalized = 4,
    SetpointScaled = 5,
    SetpointFloat = 6,
    RegulatingStep = 7
};

inline bool isSetpoint(qint64 type)
{
    return type == SetpointNormalized || type == SetpointScaled || type == SetpointFloat;
}

// 设点或步调节：不按开关处理的控制类型。
inline bool isRegulating(qint64 type)
{
    return isSetpoint(type) || type == RegulatingStep;
}

// 仅绝对值设点类型允许进入自动遥调邮箱（车道 A）按目标合并；遥控、步调节、旧写寄存器永不合并。
inline bool isAutoMergeAllowed(qint64 type)
{
    return isSetpoint(type);
}

// 设定值在该设点类型的取值范围内。非设点类型返回真。
inline bool settingInRange(qint64 type, double value)
{
    if (!std::isfinite(value)) {
        return !isSetpoint(type);
    }
    switch (type) {
    case SetpointNormalized:
        return value >= -1.0 && value <= 1.0 - 1.0 / 32768.0;
    case SetpointScaled:
        return value >= -32768.0 && value <= 32767.0 && std::floor(value) == value;
    case SetpointFloat:
        return std::fabs(value) <= 3.4028234663852886e38;
    default:
        return true;
    }
}
}

// 遥控结果码，写入遥控结果队列的 resultCode。写 HTOPERATIONLOG 时按这里翻译成文字。
namespace control_result {
enum Value {
    Success = 0,
    Rejected = 1,
    Timeout = 2,
    NotSelected = 3
};
}

// 人机随遥控命令带来的五防结果（取值与实时库命令记录的 WfResult 相同，scada_process.cpp 里核对）。
namespace wf_result {
enum Value {
    Unchecked = 0,   // 未经五防：没有五防，或该遥控免校验
    Passed = 1,
    Rejected = 2,    // 不通过，违反的规则在 wfRuleId
    Unavailable = 3  // 五防机超时、断线
};
}

// 控制目标表种类（与实时库 SetpointTargetKind 一致，消除 RTCONTROL.CTRLSIGNALID 与 ARPSET.YSSIGNALID 撞号）。
namespace control_target {
enum Value {
    Control = 0,  // RTCONTROL
    ArpSet = 1    // ARPSET
};
}

// 遥控、遥调的来源（取值与实时库命令记录的 CommandSource 相同，scada_process.cpp 里核对）。
namespace command_source {
enum Value {
    Unknown = 0,     // 没填：按本站处理
    LocalHmi = 1,    // 本站人机
    Ticket = 2,      // 本站操作票
    Dispatch = 3,    // 调度转发
    Auto = 4,        // 自动控制（AGVC/EMS 离散动作：过五防与操作日志，不受站级远方/就地约束）
    MaintDebug = 5   // 维护调试对点（维护账户单人诊断操作：经五防与挂牌校验，豁免双人异名监护）
};
}

// 远方/就地位置：SYSINFOTABLE.REMOTELOCALYXID 指的遥信，合（1）为远方、分（0）为就地。
// 待现场确认这个取值约定，只在 runtime.cpp 的 remoteLocalPosition 一处换算。
namespace remote_local {
enum Value {
    Unknown = 0,  // 没配信号、断面没有这个点、品质无效或不是 0、1
    Remote = 1,
    Local = 2
};
}

// 人工置数与封锁。取值与实时库的 ManualPointType、ManualAction、ManualState 相同
// （arp/rtdb/rtdb_mng.h，scada 进程里有编译期核对）；运行库不依赖实时库，所以在这里另写一份。
namespace manual_point {
enum Value {
    Analog = 1,
    Digital = 2,
    Power = 3
};
}

namespace manual_action {
enum Value {
    Set = 1,
    Cancel = 2,
    Block = 3,
    Unblock = 4
};
}

namespace manual_state {
enum Value {
    None = 0,
    Set = 1,
    Blocked = 2
};
}

// 挂牌禁止类型（对应 CFGSIGNMODEL.BANTYPE，与 arp_wf 约定一致，scada_process.cpp 编译期核对）。
namespace sign_ban_type {
enum Value {
    None = 0,
    Close = 1,
    Open = 2,
    All = 3
};
}

// 挂牌禁止对象（对应 CFGSIGNMODEL.BANOBJECT，与 arp_wf 约定一致）。
namespace sign_ban_object {
enum Value {
    Equip = 0,
    Bay = 1,
    Site = 2
};
}

// 人工操作写 HTOPERATIONLOG 时的 CTRLTYPE：基数加点表类型（101 遥测、102 遥信、103 遥脉），
// OPERTYPE 是动作（manual_action）。与遥控的 control_type（0 到 7）不重叠。
// NS3000 原取值未知，待现场确认。
namespace manual_log {
const qint64 CtrlTypeBase = 100;
}

// ARPSET 遥设写 HTOPERATIONLOG 时的 CTRLTYPE：基数 200 加 control_type（204 归一化、205 标度化、206 短浮点）。
// 与遥控（0..7）及人工操作（101..103）不重叠。本程序约定，待现场确认。
namespace arpset_log {
const qint64 CtrlTypeBase = 200;
}

// ANALOGLINKVIEW 中 HTDayStore.SigType = 1 表示遥测。
namespace sig_type {
enum Value {
    Analog = 1
};
}

// 列与 oracle_structure.sql 中同名表一致。数值 0、空字符串表示未置或 SQL NULL。
struct RtAnalog {
    qint64 YCSIGNALID = 0;
    QString YCSIGNALNAME;
    qint64 SITEID = 0;
    qint64 BAYID = 0;
    qint64 EQUIPID = 0;
    qint64 PROPERTY = 0;
    qint64 SIGNALGRADE = 0;
    qint64 TYPE = 0;
    qint64 NODEALIAID = 0;
    qint64 UNITID = 0;
    qint64 UNITMODELID = 0;
    qint64 POINTID = 0;
    qint64 ALARMAVAILBLE = 0;
    double ALARMTOP = 0;
    double ALARMTOPDEATH = 0;
    double ALARMBOTTOM = 0;
    double ALARMBOTTOMDEATH = 0;
    qint64 ALARMGRADE = 0;
    double ALARMHITOP = 0;
    double ALARMHITOPDEATH = 0;
    double ALARMLOWBOTTOM = 0;
    double ALARMLOWBOTTOMDEATH = 0;
    double ALARMCHANGEVALUE = 0;
    qint64 ALARMPICID = 0;
    qint64 ALARMFLASHFLAG = 0;
    double PTORCT = 0;
    double TIMESPARA = 0;
    double ADDPARA = 0;
    qint64 SIGUNITNAMEID = 0;
    double SENSITY = 0;
    qint64 CALCID = 0;
    qint64 STOREMODE = 0;
    qint64 STOREPERIOD = 0;
    qint64 SEQINNODE = 0;
    double VALUEOLD = 0;
    double REALVALUE = 0;
    double DVALUE = 0;
    qint64 STATUS = 0;
    qint64 BREAKLIMIT = 0;
    qint64 ABNORMALTIMES = 0;
    qint64 CURRENTTIMETAG = 0;
    qint64 LINKCTRLID = 0;
    double SCALE = 0;
    double SCOPE = 0;
    double YCMAXVALUE = 0;
    QString YCPROPERTYNAME;
    qint64 ALARMDELAYTIMER = 0;
    double LOWVOLTRATING = 0;
    qint64 CHANGELESSONFLAG = 0;
    QString MMSVARNAME;
    qint64 UNITLOGICID = 0;
    qint64 FUN = 0;
    qint64 INF = 0;
    QString YCSN;
    qint64 CPUADR = 0;
    qint64 LINKYSID = 0;
    QString SHORTADDR61850;
};
struct RtControl {
    qint64 CTRLSIGNALID = 0;
    QString CTRLSIGNALNAME;
    qint64 SITEID = 0;
    qint64 BAYID = 0;
    qint64 EQUIPID = 0;
    qint64 NODEALIAID = 0;
    qint64 UNITID = 0;
    qint64 UNITMODELID = 0;
    qint64 CLOSEPOINTID = 0;
    qint64 TRIPPOINTID = 0;
    qint64 STOPPOINTID = 0;
    qint64 CONTROLTYPE = 0;
    qint64 OPERTYPE = 0;
    qint64 CONDITIONEXPID = 0;
    QString CLOSEDESCRIPTION;
    QString TRIPDESCRIPTION;
    double SETTINGVALUE = 0;
    qint64 CLOSESEQINNODE = 0;
    qint64 TRIPSEQINNODE = 0;
    qint64 STOPSEQINNODE = 0;
    qint64 NEEDCHECKSTATE = 0;
    qint64 NEEDWFCHECK = 0;
    qint64 YKALLOWSTOP = 0;
    qint64 WFINVALIDYK = 0;
    QString MMSVARNAME;
    qint64 CHANNELTYPE = 0;
    qint64 UNITLOGICID = 0;
    qint64 CLOSEFUN = 0;
    qint64 CLOSEINF = 0;
    qint64 TRIPFUN = 0;
    qint64 TRIPINF = 0;
    qint64 STOPFUN = 0;
    qint64 STOPINF = 0;
    qint64 CLOSECPUADR = 0;
    qint64 TRIPCPUADR = 0;
    qint64 STOPCPUADR = 0;
    QString SHORTADDR61850;
    qint64 CLOSERULEID = 0;
    qint64 TRIPRULEID = 0;
    QString YTSTOPMMSVARNAME;
};
struct ArpSet {
    qint64 YSSIGNALID = 0;
    QString YSSIGNALNAME;
    qint64 SITEID = 0;
    qint64 BAYID = 0;
    qint64 EQUIPID = 0;
    qint64 CHANNELTYPE = 0;
    qint64 NODEALIAID = 0;
    qint64 UNITLOGICID = 0;
    qint64 UNITID = 0;
    qint64 UNITMODELID = 0;
    qint64 CPUADR = 0;
    QString MMSVARNAME;
    qint64 SEQINNODE = 0;
    qint64 POINTID = 0;
    QString SHORTADDR61850;
    qint64 NEEDCHECKVALUE = 0;
};
struct CfgUnitModel {
    qint64 UNITMODELID = 0;
    qint64 VIRTUALFLAG = 0;
};
struct RtUnit {
    qint64 UNITID = 0;
    qint64 UNITMODELID = 0;
    qint64 SITEID = 0;
    qint64 BAYID = 0;
};
struct RtDigital {
    qint64 YXSIGNALID = 0;
    QString YXSIGNALNAME;
    qint64 SITEID = 0;
    qint64 BAYID = 0;
    qint64 EQUIPID = 0;
    qint64 PROPERTY = 0;
    qint64 TYPE = 0;
    qint64 NODEALIAID = 0;
    qint64 UNITID = 0;
    qint64 UNITMODELID = 0;
    qint64 POINTTYPE = 0;
    qint64 POINTID = 0;
    qint64 CLOSEPOINTID = 0;
    qint64 OPENPOINTID = 0;
    qint64 CTRLBYTE = 0;
    qint64 ALARMFLAGOPEN = 0;
    qint64 ALARMFLAGCLOSE = 0;
    qint64 ALARMOPENPICID = 0;
    qint64 ALARMCLOSEPICID = 0;
    QString ALARMOPENMSG;
    QString ALARMCLOSEMSG;
    qint64 LINKCTRLID = 0;
    qint64 CALCID = 0;
    qint64 SEQINNODE = 0;
    qint64 CLOSESEQINNODE = 0;
    qint64 OPENSEQINNODE = 0;
    qint64 VALUEOLD = 0;
    qint64 REALVALUE = 0;
    qint64 DVALUE = 0;
    qint64 STATUS = 0;
    qint64 ABNORMALTIMES = 0;
    qint64 CURRENTTIMETAG = 0;
    qint64 ALWAYSONOFF = 0;
    qint64 OPENALWAYSONOFF = 0;
    qint64 CLOSEALWAYSONOFF = 0;
    QString ALARMCLOSECLOSEMSG;
    QString ALARMOPENOPENMSG;
    qint64 FILTERCOS = 0;
    qint64 FILTERSOE = 0;
    qint64 REALARMFLAG = 0;
    qint64 SMSSENDFLAG = 0;
    qint64 KEEPFROMCLOSETOOTHER = 0;
    qint64 KEEPFROMOPENTOOTHER = 0;
    qint64 SETVALUE = 0;
    qint64 WFSTATUS = 0;
    qint64 ALARMSIGNALTYPE = 0;
    qint64 ALARMDELAYTIMER = 0;
    qint64 ALARMTRIGGER = 0;
    qint64 NOFILTERSETTINGCOUNT = 0;
    qint64 COUNTSHOWLINKYCID = 0;
    qint64 DELAYALARMONFLAG = 0;
    qint64 FILTERALARMONFLAG = 0;
    qint64 RELATIONFAULTYX = 0;
    qint64 SPECCOMPSIGID = 0;
    QString MMSVARNAME;
    qint64 UNITLOGICID = 0;
    qint64 FUN = 0;
    qint64 INF = 0;
    qint64 CLOSEFUN = 0;
    qint64 CLOSEINF = 0;
    qint64 OPENFUN = 0;
    qint64 OPENINF = 0;
    qint64 CPUADR = 0;
    qint64 CLOSECPUADR = 0;
    qint64 OPENCPUADR = 0;
    QString SHORTADDR61850;
};

// 调用方把原始码换到与限值相同的工程量。applyAnalog 不再次换算。
// SCALE 与 SCOPE 都不为 0 时先做量程换算；TIMESPARA、PTORCT 为 0 时跳过相乘。
inline double engineerFromRaw(const RtAnalog& row, double raw)
{
    double value = raw;
    if (row.SCALE != 0.0 && row.SCOPE != 0.0) {
        value = raw * row.SCALE / row.SCOPE;
    }
    if (row.TIMESPARA != 0.0) {
        value *= row.TIMESPARA;
    }
    value += row.ADDPARA;
    if (row.PTORCT != 0.0) {
        value *= row.PTORCT;
    }
    return value;
}

// 本运行逻辑读取的 SYSINFOTABLE 列。OPERTIMEOUT 单位是秒，库默认 15。
struct SysInfo {
    qint64 OPERTIMEOUT = 15;
    // 远方/就地闭锁（REMOTELOCALLOCK）：非 0 为投入，按位置信号（REMOTELOCALYXID）和命令来源放行；0 为退出，不拦。
    qint64 REMOTELOCALLOCK = 0;
    qint64 REMOTELOCALYXID = 0;
    // 是否有五防（ISWFEXIST）、五防方式（WFTYPE：1=一体化、2=独立五防）与五防闭锁总开关（WFLOCK）：0 为没有、退出。
    qint64 ISWFEXIST = 0;
    qint64 WFTYPE = 0;
    qint64 WFLOCK = 0;
    qint64 YKOPERCHECK = 0;
    qint64 YKMON = 0;
    qint64 YTYKOPERPERSONCHECK = 1;
    qint64 YTYKMONPERSONCHECK = 1;
    qint64 FORCEOPENORCLOSECHECK = 1;
};

// CFGBAY：间隔厂站归属与间隔五防闭锁遥信（BAYWFLOCKYXID，库缺省 -1）。
struct CfgBay {
    qint64 BAYID = 0;
    qint64 SITEID = 0;
    QString BAYNAME;
    qint64 BAYWFLOCKYXID = -1;
};

// CFGEQUIP：一次设备与间隔归属（用于挂牌按设备/间隔/厂站三级闭锁）。
struct CfgEquip {
    qint64 EQUIPID = 0;
    qint64 BAYID = 0;
    QString EQUIPNAME;
};

// CFGSIGNMODEL：标志牌模板中参与遥控硬闭锁判定的列。
struct CfgSignModel {
    qint64 SIGNID = 0;
    QString SIGNNAME;
    qint64 BANOBJECT = 0;
    qint64 BANTYPE = 0;
};

// HISSIGNDATA：当前在线未摘牌的挂牌记录（SIGNONLINE 非 0 且 OVERTIME 为空）。
struct ActiveSign {
    qint64 ID = 0;
    qint64 MODELID = 0;
    qint64 EQUIPID = 0;
    QString CREATEPERSON;
    qint64 SIGNONLINE = 1;
};

struct DigitalSample {
    bool hasValue = false;
    qint64 REALVALUE = 0;
    bool hasStatus = false;
    qint64 STATUS = 0;
    qint64 timeMs = 0;
    bool soe = false;
};

struct AnalogSample {
    bool hasValue = false;
    double REALVALUE = 0;
    bool hasStatus = false;
    qint64 STATUS = 0;
    qint64 timeMs = 0;
};

struct ControlCommand {
    qint64 CTRLSIGNALID = 0;
    // 目标表种类（control_target）：0=RTCONTROL，1=ARPSET。缺省为 RTCONTROL，兼容既有调用方。
    qint64 targetKind = control_target::Control;
    // 请求里的控制类型（control_type）。-1 表示没给，按 RTCONTROL 行处理。
    qint64 CONTROLTYPE = -1;
    qint64 OPERTYPE = oper_type::Close;
    bool hasOperValue = false;
    double OPERVALUE = 0;
    bool hasDigital = false;
    qint64 REALVALUE = 0;
    // 关联位置遥信品质（quality 掩码），与 hasDigital / REALVALUE 一起用于 NEEDCHECKSTATE 核验。
    qint64 digitalStatus = 0;
    bool conditionPassed = false;
    // RTCONTROL.CONDITIONEXPID 闭锁条件未通过时的详细原因，写进 HTOPERATIONLOG.OPERATIONMSG。
    QString conditionDetail;
    bool operatorChecked = false;
    bool supervisorChecked = false;
    bool force = false;
    // 五防结果（wf_result）与不通过时违反的规则（CFGWFRULE.RULEID）。要经五防的遥控（有五防、闭锁投入、
    // RTCONTROL.NEEDWFCHECK 非 0）按它放行，规则见 runtime.cpp 的 wfVerdict。
    qint64 wfResult = wf_result::Unchecked;
    qint64 wfRuleId = 0;
    // 违反的规则的提示文字（CFGWFRULEWARNINGTYPE.WARNINGINFO），scada 进程按规则号求出；取不到时为空，只记规则号。
    QString wfHint;
    // 操作人、监护人与操作票（人机随命令带来，scada 只照写 HTOPERATIONLOG）。单项遥控票号、项号为 0。
    QString OPERATORNAME;
    QString SUPERVISORNAME;
    qint64 ticketId = 0;
    qint64 ticketItem = 0;
    // 请求编号（实时库命令记录的 requestId），scada 写这条请求的结论时带回；0 表示没有编号。
    qint64 requestId = 0;
    // 来源（command_source）与调度来源的通道号（CFGDIAODU.DIAODUID）、名称（实时库布局 13）。
    // 远方/就地按来源放行；执行、撤销要与选择同一来源；写进 HTOPERATIONLOG.ORIGSTATION。
    qint64 source = command_source::Unknown;
    qint64 sourceChannel = 0;
    QString sourceName;
    // 发令端网络端点/源发地址（如调度 "ip:port OA=n"、工作站 IP）与入站原始控制帧摘要（实时库布局 19）。
    QString peerEndpoint;
    QByteArray rawFrame;
};

// 一个遥控点当前会话（选择到执行结束）的请求信息：给前置回执的结论、装置拒绝选择的记录用。
// requestId 是开会话的选择请求的编号，执行被接受后换成执行请求的编号。
struct ControlSessionInfo {
    int phase = 0;
    qint64 targetKind = control_target::Control;
    qint64 OPERTYPE = 0;
    // 开会话的命令的来源，装置拒绝选择时撤销会话要用同一来源。
    qint64 source = 0;
    qint64 sourceChannel = 0;
    QString sourceName;
    QString peerEndpoint;
    QString OPERATORNAME;
    QString SUPERVISORNAME;
    qint64 ticketId = 0;
    qint64 ticketItem = 0;
    qint64 requestId = 0;
};

// 输出沿 HTCOSLOG 已有列。不携带站名、间隔名、设备名。
struct HtCosLog {
    qint64 LOCALID = 0;
    qint64 REMOTEID = 0;
    qint64 YXID = 0;
    QString YXNAME;
    qint64 OLDVALUE = 0;
    qint64 NEWVALUE = 0;
    qint64 STARTTIME = 0;
    qint64 MSEC = 0;
    qint64 SITEID = 0;
    qint64 BAYID = 0;
    qint64 EQUIPID = 0;
    qint64 FLAGACK = 0;
};

// 输出沿 HTSOELOG 已有列。
struct HtSoeLog {
    qint64 LOCALID = 0;
    qint64 REMOTEID = 0;
    qint64 YXID = 0;
    QString YXNAME;
    qint64 VALUETYPE = 0;
    QString EVENTNAME;
    qint64 STARTTIME = 0;
    qint64 STARTMS = 0;
    qint64 FLAGACK = 0;
    qint64 SITEID = 0;
    qint64 BAYID = 0;
    qint64 EQUIPID = 0;
};

// 输出沿 HTBREAKLIMITLOG 已有列。RECOVERD 保持库中的拼写。
// RECOVERD 为 0 且 ENDTIME 为 0 时，ENDTIME 表示 SQL NULL。
struct HtBreakLimitLog {
    qint64 LOCALID = 0;
    qint64 REMOTEID = 0;
    qint64 SIGTYPE = sig_type::Analog;
    qint64 SIGNALID = 0;
    QString SIGNALNAME;
    qint64 BREAKLIMITTYPE = break_limit::Normal;
    qint64 STARTTIME = 0;
    qint64 ENDTIME = 0;
    double LIMITVALUE = 0;
    double BREAKVALUE = 0;
    qint64 RECOVERD = 0;
    qint64 FLAGACK = 0;
    qint64 SITEID = 0;
    qint64 BAYID = 0;
    qint64 EQUIPID = 0;
    double RECOVERVALUE = 0;
};

// 一次操作的返回，字段沿 HTOPERATIONLOG。ok 只表示本次调用是否接受，不是表列。
struct HtOperationLog {
    bool ok = false;
    qint64 LOCALID = 0;
    qint64 REMOTEID = 0;
    qint64 CTRLSIGID = 0;
    QString CTRLSIGNAME;
    // 发令来源：本站人机、操作票（带工作站名）或「调度：通道名」，见 runtime.cpp 的 origStationOf。
    QString ORIGSTATION;
    qint64 CTRLTYPE = 0;
    qint64 OPERTYPE = 0;
    double OPERVALUE = 0;
    qint64 STARTTIME = 0;
    // 操作人、监护人与说明，为空时写 SQL NULL。遥控取命令里的人名，票内遥控时 OPERATIONMSG 记票号与项号；
    // 人工置数、封锁时 OPERATIONMSG 记操作前断面上的值。
    QString OPERATORNAME;
    QString SUPERVISORNAME;
    QString OPERATIONMSG;
    QString OPERATIONRESULT;
    qint64 FLAGACK = 0;
    // 以下不是表列：scada 把遥控结论写进实时库结果队列给人机读时用。
    // controlStep 是这条记录对应的阶段（control_phase），运行库能确定时填（回执、超时），否则为 0；
    // ticketId、ticketItem、requestId 取自命令（回执、超时取自会话）；timedOut 表示这是超时结算。
    qint64 controlStep = 0;
    qint64 targetKind = control_target::Control;
    qint64 ticketId = 0;
    qint64 ticketItem = 0;
    qint64 requestId = 0;
    bool timedOut = false;
    QString peerEndpoint;
    QByteArray txFrame;
    QByteArray rxFrame;
};

struct DigitalUpdateResult {
    bool found = false;
    bool valueChanged = false;
    RtDigital row;
    QVector<HtCosLog> cos;
    QVector<HtSoeLog> soe;
};

struct AnalogUpdateResult {
    bool found = false;
    bool valueChanged = false;
    RtAnalog row;
    QVector<HtBreakLimitLog> limits;
};

struct ScadaEvents {
    QVector<HtCosLog> cos;
    QVector<HtSoeLog> soe;
    QVector<HtBreakLimitLog> limits;
    QVector<HtOperationLog> controls;
    QVector<qint64> updatedDigitals;
    QVector<qint64> updatedAnalogs;
};

}  // namespace scada
}  // namespace arp

#endif
