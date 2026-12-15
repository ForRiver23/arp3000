#ifndef ARP_FRONT_PORT_CONFIG_H
#define ARP_FRONT_PORT_CONFIG_H

#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtCore/QVector>

#include "arp/protocol/dual_net.h"
#include "arp/protocol/iec61850_session.h"
#include "arp/protocol/modbus_model.h"
#include "arp/protocol/port_link.h"
#include "arp/protocol/types.h"
#include "arp/proto_debug/frame_fields.h"

namespace arp {
namespace front {

// 前置进程能驱动的规约。PORTPROTOCOLID 决定：104 为 IEC 60870-5-104，502 为 Modbus TCP，3 为 Modbus RTU，103 为 IEC 60870-5-103，5 为 CAN。
// 3、103、5 的取值没有在仓库的 STDPROTOCOL 数据里核对过（仓库不含行数据），待与现场库核对。
// 其他规约的端口保留配置，但前置进程跳过并写日志。
// 遥控选择、执行、撤销等待对端确认的缺省时间，与 SYSINFOTABLE.OPERTIMEOUT 的库缺省一致（秒）。
// 正式取值由 arp_config 读 SYSINFOTABLE 后替换；这里只是没有装入时的兜底。
const int kDefaultOperTimeoutMs = 15000;

enum class PortKind { Unsupported, Iec104, ModbusTcp, ModbusRtu, Iec103, Can, Iec61850 };

// 调度转发的遥测上送形式：短浮点、归一化、标度化。由转发表的 SIGSUBTYPE 决定，取值约定见
// dispatch_convention.h。采集端口不用。
enum class AnalogForm { ShortFloat, Normalized, Scaled };

// Modbus 模拟量/累计量寄存器的解码数据类型。Default 表示沿用端口级的 modbusAnalogType（缺省 Uint16）。
enum class ModbusDataType {
    Default = 0,
    Uint16 = 1,
    Int16 = 2,
    Uint32 = 3,
    Int32 = 4,
    Float32 = 5,
    Mixed16 = 6,
    Mixed32 = 7,
    Double64 = 8,
    Bcd16 = 9,
    Uint64 = 10
};

inline int modbusRegisterWidth(ModbusDataType type)
{
    if (type == ModbusDataType::Double64 || type == ModbusDataType::Uint64) {
        return 4;
    }
    if (type == ModbusDataType::Uint32 || type == ModbusDataType::Int32
        || type == ModbusDataType::Float32 || type == ModbusDataType::Mixed32) {
        return 2;
    }
    return 1;
}

inline protocol::ModbusYcType toModbusYcType(ModbusDataType type)
{
    switch (type) {
    case ModbusDataType::Int16:
        return protocol::ModbusYcType::Int16;
    case ModbusDataType::Uint32:
        return protocol::ModbusYcType::Uint32;
    case ModbusDataType::Int32:
        return protocol::ModbusYcType::Int32;
    case ModbusDataType::Float32:
        return protocol::ModbusYcType::Float32;
    case ModbusDataType::Mixed16:
        return protocol::ModbusYcType::Mixed16;
    case ModbusDataType::Mixed32:
        return protocol::ModbusYcType::Mixed32;
    case ModbusDataType::Double64:
        return protocol::ModbusYcType::Double64;
    case ModbusDataType::Bcd16:
        return protocol::ModbusYcType::Bcd16;
    case ModbusDataType::Uint64:
        return protocol::ModbusYcType::Uint64;
    default:
        return protocol::ModbusYcType::Uint16;
    }
}

// 一个点的绑定：规约里的点号到实时库的信号号。
struct PointBinding {
    protocol::PointRole role;  // RoleDigital 为遥信，RoleAnalog 为遥测
    int pointId;               // IEC 104 为信息体地址 POINTID；Modbus 为通道号 SEQINNODE
    qint64 signalId;           // 遥信为 YXSIGNALID，遥测为 YCSIGNALID
    qint64 unitId;             // 所属装置 RTUNITINFO.UNITID（0 表示未关联装置）
    int unitPointNo;           // 装置内 1 基点号 POINTID（用于匹配 Modbus 保留参数规则中的装置内序号）
    // 所属装置通讯地址（RTUNITINFO.COMMADDR）。小于 0 表示沿用端口级的 slaveAddress / commonAddress。
    int deviceAddress;
    bool soeTransfer;  // 遥信是否转发 SOE（转发表 YXSOETRANSFER 为真），只对遥信有效
    // 以下四项只对调度转发的遥测有效。
    AnalogForm analogForm;
    double fullScale;    // 归一化的满度值（工程量）：满度值对应满码值；不大于 0 表示没有配置
    double scaleFactor;  // 标度化的系数：上送值 = 工程值 × 系数
    double ycDeadband;   // 遥测越死区上送阈值（CFGDIAODUSIG.YCRANGE，工程量）；不大于 0 表示不抑制
    // 以下五项只对 Modbus 采集有效：0 / Default / -1 均表示沿用端口级缺省设置。
    int modbusFunction;
    ModbusDataType modbusDataType;
    int modbusWordSwap;   // -1 沿用端口级，0 高字在前（AB CD），1 低字在前（CD AB）
    int modbusByteOrder;  // -1 沿用端口级，0..3 对应 protocol::ModbusByteOrder
    quint32 modbusSignParam;
    // 遥测/遥脉工程量换算系数（来自 RTANALOG / RTPOWER 的 SCALE、SCOPE、TIMESPARA、ADDPARA、PTORCT）。
    // 全为 0 时按原值入库（与 scada::engineerFromRaw 口径一致）。
    double analogScale;
    double analogScope;
    double analogTimesPara;
    double analogAddPara;
    double analogPtOrCt;

    PointBinding()
        : role(protocol::RoleNone),
          pointId(0),
          signalId(0),
          unitId(0),
          unitPointNo(0),
          deviceAddress(-1),
          soeTransfer(false),
          analogForm(AnalogForm::ShortFloat),
          fullScale(0.0),
          scaleFactor(1.0),
          ycDeadband(0.0),
          modbusFunction(0),
          modbusDataType(ModbusDataType::Default),
          modbusWordSwap(-1),
          modbusByteOrder(-1),
          modbusSignParam(0),
          analogScale(0.0),
          analogScope(0.0),
          analogTimesPara(0.0),
          analogAddPara(0.0),
          analogPtOrCt(0.0)
    {
    }
};

// 全规约统一遥测/遥脉工程量换算（Modbus / IEC 104 / IEC 103 / IEC 61850 / CAN 共用，
// 与 scada::engineerFromRaw 口径一致）：SCALE 与 SCOPE 均非 0 时先按量程比例换算，
// 再依次应用 TIMESPARA、ADDPARA、PTORCT；系数全 0 时原值返回。
inline double applyPointEngineering(const PointBinding& pt, double raw)
{
    double value = raw;
    if (pt.analogScale != 0.0 && pt.analogScope != 0.0) {
        value = raw * pt.analogScale / pt.analogScope;
    }
    if (pt.analogTimesPara != 0.0) {
        value *= pt.analogTimesPara;
    }
    value += pt.analogAddPara;
    if (pt.analogPtOrCt != 0.0) {
        value *= pt.analogPtOrCt;
    }
    return value;
}

// 横向单向隔离方式（本机键 ISOLATION）。表里没有对应的列，见 README「IEC 104 正向隔离」。
enum class Isolation { None, Forward };

// IEC 104 端口的本机键：隔离方式、周期召唤与对时、CP56 时基。周期单位秒，0 表示不发，
// -1 表示没配、按角色取缺省（见 iec104GiPeriodSec 等）。
struct Iec104Options {
    Isolation isolation;   // ISOLATION
    int giPeriodSec;       // GIPERIOD
    int ciPeriodSec;       // CIPERIOD
    int csPeriodSec;       // CSPERIOD
    int qcc;               // QCC，电能召唤限定词
    bool cp56Local;        // CP56TIMEBASE=LOCAL
    int oneWayTimeoutSec;  // ONEWAYTIMEOUT

    Iec104Options()
        : isolation(Isolation::None),
          giPeriodSec(-1),
          ciPeriodSec(-1),
          csPeriodSec(-1),
          qcc(5),
          cp56Local(true),
          oneWayTimeoutSec(180)
    {
    }
};

// 缺省周期：主站总召 15 分钟、电能召唤 15 分钟、对时默认关闭（需现场显式配 CSPERIOD 开启，避免改偏站内装置时钟）；正向子站全数据 60 秒。
inline int iec104GiPeriodSec(const Iec104Options& options, bool forwardSender)
{
    if (options.giPeriodSec >= 0) {
        return options.giPeriodSec;
    }
    return forwardSender ? 60 : 900;
}

inline int iec104CiPeriodSec(const Iec104Options& options)
{
    return options.ciPeriodSec >= 0 ? options.ciPeriodSec : 900;
}

inline int iec104CsPeriodSec(const Iec104Options& options)
{
    return options.csPeriodSec >= 0 ? options.csPeriodSec : 0;
}

// Modbus 应答超时与重发次数的缺省（用户 2026-11-23「修modebus」）。以前 Modbus 端口一律用会话的缺省
// TimeoutConfig（15 秒、重发 3 次），装置不答要 60 秒才判中断。CFGCOMMPORT 没有应答超时的列，
// 可在端口保留信息列 RESINFO 或本机 front.ini 用键 RESPONSETIMEOUT（毫秒）、RETRYCOUNT 覆盖，见 README。
// Modbus TCP：1000 毫秒。Modbus RTU：按波特率算（请求 8 字节加最长应答 256 字节、每字节 11 位的线路时间，
// 再加装置处理余量 200 毫秒），不少于 500 毫秒；9600 波特约 503 毫秒。重发 3 次（共发 4 次）。
const int kModbusTcpResponseTimeoutMs = 1000;
const int kModbusRtuMinResponseTimeoutMs = 500;
const int kModbusDeviceMarginMs = 200;
const int kModbusRetryLimit = 3;

inline int modbusRtuResponseTimeoutMs(int baud)
{
    if (baud <= 0) {
        return kModbusRtuMinResponseTimeoutMs;
    }
    const qint64 bits = static_cast<qint64>(8 + 256) * 11 * 1000;
    const qint64 ms = (bits + baud - 1) / baud + kModbusDeviceMarginMs;
    if (ms < kModbusRtuMinResponseTimeoutMs) {
        return kModbusRtuMinResponseTimeoutMs;
    }
    return static_cast<int>(ms);
}

inline bool isModbusKind(PortKind kind)
{
    return kind == PortKind::ModbusTcp || kind == PortKind::ModbusRtu;
}

// 轮询型端口（Modbus / IEC 103 / CAN）的缺省应答超时与重发次数；IEC 104 / 61850 返回会话缺省。
inline protocol::TimeoutConfig modbusTimeoutConfig(PortKind kind, int baud)
{
    protocol::TimeoutConfig timeout;
    if (isModbusKind(kind)) {
        timeout.ackTimeoutMs = kind == PortKind::ModbusRtu ? modbusRtuResponseTimeoutMs(baud)
                                                           : kModbusTcpResponseTimeoutMs;
        timeout.retryLimit = kModbusRetryLimit;
        return timeout;
    }
    if (kind == PortKind::Iec103) {
        timeout.ackTimeoutMs = modbusRtuResponseTimeoutMs(baud);
        timeout.retryLimit = kModbusRetryLimit;
        return timeout;
    }
    if (kind == PortKind::Can) {
        timeout.ackTimeoutMs = kModbusTcpResponseTimeoutMs;
        timeout.retryLimit = kModbusRetryLimit;
        return timeout;
    }
    return timeout;
}

// Modbus 下行控制/遥调编码方式：Legacy 沿用点号直接写 FC05/FC06；其余对应装置保留参数 YK/YKB/YT/YTB。
enum class ModbusControlKind {
    Legacy = 0,
    Yk = 1,
    Ykb = 2,
    Yt = 3,
    Ytb = 4
};

// 控制/遥设复合键：(目标表种类, 信号号)。targetKind 取值同 arp::rtdb::SetpointTargetKind（0=RTCONTROL，1=ARPSET）。
struct ControlKey {
    int targetKind;
    qint64 id;

    ControlKey() : targetKind(0), id(0) {}
    ControlKey(int kind, qint64 signalId) : targetKind(kind), id(signalId) {}

    bool operator==(const ControlKey& other) const
    {
        return targetKind == other.targetKind && id == other.id;
    }

    bool operator<(const ControlKey& other) const
    {
        if (targetKind != other.targetKind) {
            return targetKind < other.targetKind;
        }
        return id < other.id;
    }
};

inline uint qHash(const ControlKey& key, uint seed = 0)
{
    uint h = seed;
    h ^= static_cast<uint>(key.targetKind) * 2654435761u;
    h ^= ::qHash(key.id, 0x9e3779b9u) + 0x9e3779b9u + (h << 6) + (h >> 2);
    return h;
}

// 端口级控制调度缺省参数（可通过端口 RESINFO 或本机 front.ini 覆盖）。
const int kDefaultCtrlBurst = 4;
const int kDefaultPollGuardMs = 1000;
const int kDefaultManualHoldMs = 60000;
const int kDefaultCtrlQueueLimit = 64;

// 一个遥控/遥设的绑定：RTCONTROL.CTRLSIGNALID（targetKind=0）或 ARPSET.YSSIGNALID（targetKind=1）到本端口的点号。
// pointId 为合闸/缺省点号；tripPointId、stopPointId 小于 0 表示与 pointId 相同；
// deviceAddress 小于 0 表示沿用端口级的 slaveAddress / commonAddress。
struct ControlBinding {
    qint64 ctrlSignalId;
    int targetKind;       // 0=RTCONTROL, 1=ARPSET（arp::rtdb::SetpointTargetKind）
    int pointId;
    int tripPointId;
    int stopPointId;
    int deviceAddress;
    qint64 unitId;
    int unitPointNo;
    int controlType;
    bool needCheckValue;      // ARPSET.NEEDCHECKVALUE != 0
    bool virtualDevice;       // CFGUNITMODEL.VIRTUALFLAG != 0（虚装置，不上采集端口）
    qint64 linkAnalogId;      // 关联遥测 RTANALOG.YCSIGNALID（经 LINKCTRLID / LINKYSID 关联）
    int parallelControlNum;   // RTUNITINFO.PARALLELCONTROLNUM（缺省 1）
    int parallelSetNum;       // RTUNITINFO.PARALLELSETNUM（缺省 1）
    int setpointType;         // ARPSET 默认遥调类型：4=归一化 / 5=标度化 / 6=短浮点（缺省 6）
    bool setpointSbo;         // ARPSET 是否先选择后执行（缺省 false 直控，可配 SETPOINTSBO=1）
    double dispatchFullScale;    // 调度转发 C_SE_NA_1 归一化满度值（CFGDIAODUSIG.YCSCOPE / YCDDSCOPEMODEL，<=0 原值透传）
    double dispatchScaleFactor;  // 调度转发 C_SE_NB_1 标度化系数（CFGDIAODUSIG.SCALE，0 或 1 原值透传）
    double analogScale;
    double analogScope;
    double analogTimesPara;
    double analogAddPara;
    double analogPtOrCt;
    ModbusControlKind modbusKind;
    protocol::ModbusYkRule ykRule;
    protocol::ModbusYkbRule ykbRule;
    protocol::ModbusYtRule ytRule;
    protocol::ModbusYtbRule ytbRule;

    ControlBinding()
        : ctrlSignalId(0),
          targetKind(0),
          pointId(0),
          tripPointId(-1),
          stopPointId(-1),
          deviceAddress(-1),
          unitId(0),
          unitPointNo(0),
          controlType(0),
          needCheckValue(false),
          virtualDevice(false),
          linkAnalogId(0),
          parallelControlNum(1),
          parallelSetNum(1),
          setpointType(6),
          setpointSbo(false),
          dispatchFullScale(0.0),
          dispatchScaleFactor(0.0),
          analogScale(0.0),
          analogScope(0.0),
          analogTimesPara(0.0),
          analogAddPara(0.0),
          analogPtOrCt(0.0),
          modbusKind(ModbusControlKind::Legacy),
          ykRule(),
          ykbRule(),
          ytRule(),
          ytbRule()
    {
    }

    ControlKey key() const
    {
        return ControlKey(targetKind, ctrlSignalId);
    }

    // 按操作类型（scada::oper_type：Trip=0、Close=1、Stop=2）选取对应点号。
    int pointIdForOper(qint64 operType) const
    {
        if (operType == 0 && tripPointId >= 0) {
            return tripPointId;
        }
        if (operType == 2 && stopPointId >= 0) {
            return stopPointId;
        }
        return pointId;
    }
};

// 是否配置了关联遥测反工程量换算系数。全为 0 时保持原值透传，兼容既有无系数点表与自检。
inline bool hasControlEngineering(const ControlBinding& cb)
{
    return (cb.analogScale != 0.0 && cb.analogScope != 0.0) || cb.analogTimesPara != 0.0
           || cb.analogAddPara != 0.0 || cb.analogPtOrCt != 0.0;
}

// 遥调反工程量换算（与 applyPointEngineering 严格互逆）：有关联遥测系数时将工程设定值换回装置码值。
inline double reverseControlEngineering(const ControlBinding& cb, double eng)
{
    double value = eng;
    if (cb.analogPtOrCt != 0.0) {
        value /= cb.analogPtOrCt;
    }
    value -= cb.analogAddPara;
    if (cb.analogTimesPara != 0.0) {
        value /= cb.analogTimesPara;
    }
    if (cb.analogScale != 0.0 && cb.analogScope != 0.0) {
        value = value * cb.analogScope / cb.analogScale;
    }
    return value;
}

// 一台 Modbus 装置（来自 CFGUNITMODEL / RTUNITINFO 保留参数）的运行期规则绑定。
struct ModbusUnitRuntime {
    qint64 unitId;
    int slaveAddress;
    protocol::ModbusUnitModel model;

    ModbusUnitRuntime() : unitId(0), slaveAddress(1), model() {}
};

// IEC 61850 变量关联（VARASSOCTABLE61850）：APPDATATYPE 1=遥测(RTANALOG)、2=遥信(RTDIGITAL)、3=遥脉(RTPOWER)。
struct Iec61850VarBinding {
    qint64 scadaLinkId;
    int appDataType;
    int mmsDataType;
    QString mmsVarName;
    QString dataSetName;
    QString mmsLevel;

    Iec61850VarBinding()
        : scadaLinkId(0), appDataType(0), mmsDataType(0)
    {
    }
};

// IEC 61850 SOE 关联（SOEASSOCTABLE61850）：显式指定状态值/品质/时标的层级路径。
struct Iec61850SoeBinding {
    qint64 scadaLinkId;
    QString dataSetName;
    int stateIdx;
    QString stValLevel;
    QString qLevel;
    QString tLevel;

    Iec61850SoeBinding()
        : scadaLinkId(0), stateIdx(0)
    {
    }
};

// IEC 61850 遥控/遥设绑定（RTCONTROL.MMSVARNAME / YTSTOPMMSVARNAME 及 ARPSET.MMSVARNAME）。
struct Iec61850ControlBinding {
    qint64 ctrlSignalId;
    int targetKind;  // 0=RTCONTROL, 1=ARPSET
    QString mmsVarName;
    QString stopMmsVarName;
    int controlType;
    int checkBits;   // -1 表示继承装置级 controlCheckBits，0..3 表示按对象显式指定 Check 位掩码

    Iec61850ControlBinding()
        : ctrlSignalId(0), targetKind(0), controlType(0), checkBits(-1)
    {
    }

    ControlKey key() const
    {
        return ControlKey(targetKind, ctrlSignalId);
    }
};

// IEC 61850 装置级运行配置（来自 RTUNITINFO + CFGUNITMODEL + 6 张 *61850 表）。
struct Iec61850UnitConfig {
    qint64 unitId;
    qint64 modelId;
    QString iedName;
    QString serverName;
    int aRcbNo;
    int bRcbNo;
    int keepaliveIntervalMs;
    int requestTimeoutMs;
    int rcbSilentTimeoutMs;
    bool awaitCommandTermination;
    quint8 controlCheckBits;  // IEC 61850 控制 Check 2 位掩码（bit1/0x02=synchrocheck, bit0/0x01=interlock-check，缺省 0x00）
    QString entryIdDir;
    protocol::OsiAddressParams osi;
    QVector<protocol::Iec61850RcbConfig> rcbs;
    QVector<Iec61850VarBinding> vars;
    QVector<Iec61850SoeBinding> soes;
    QVector<Iec61850ControlBinding> controls;

    Iec61850UnitConfig()
        : unitId(0),
          modelId(0),
          aRcbNo(1),
          bRcbNo(2),
          keepaliveIntervalMs(20000),
          requestTimeoutMs(5000),
          rcbSilentTimeoutMs(120000),
          awaitCommandTermination(false),
          controlCheckBits(0)
    {
    }
};

// 一个端口的全部配置。port 是 CFGCOMMPORT 的一行，binding 是 RTUNITINFO 的双网列。
// deviceName 是串口设备名，属于本机配置，不进数据库。
struct PortConfig {
    protocol::CommPortLink port;
    protocol::DualNetBinding binding;
    // 同口挂接第 2..N 台装置的双网通道遥信绑定，用于同步更新全部装置的 AYXID/BYXID 并在全断时豁免置 IV。
    QVector<protocol::DualNetBinding> extraBindings;
    // 所属通讯节点 RTNODEINFO.ABFLAG（-1 表示未配置/未知，用于报文监视上报主备标志）。
    qint64 nodeAbFlag;
    QVector<PointBinding> points;
    QVector<ControlBinding> controls;
    QString deviceName;
    QString deviceNameB;  // 双串口时 B 侧设备名，本机键 DEVICENAMEB
    int commonAddress;  // IEC 104 公共地址
    int slaveAddress;   // Modbus 从站地址
    // 应答超时与重发次数，规约会话使用。Modbus 端口由配置来源按 modbusTimeoutConfig 取缺省，
    // 再按键 RESPONSETIMEOUT、RETRYCOUNT 覆盖；直接构造的 PortConfig（自检）是会话缺省。
    protocol::TimeoutConfig timeout;
    int controlTimeoutMs;  // 选择、执行、撤销等待对端确认的时间
    PortKind kind;
    Iec104Options iec104;  // IEC 104 端口的本机键
    Iec61850UnitConfig iec61850;  // IEC 61850 装置级配置
    // 对上转发通道（Iec104ForwardChannel）才有：主机转发通道 CFGHOST.ID，采集端口为 0。
    qint64 hostId;
    // 关联的转发表号 CFGHOST.DDNO（多条 CFGHOST 通道可共享同一张 CFGDIAODU/CFGDIAODUSIG 转发表）。
    qint64 forwardTableNo;
    // 归一化满码值（CFGHOST.FULLSCALE，不大于 0 时缺省 32767）。
    int fullScaleCode;
    // 允许接入的主站 IP 白名单（来自 CFGHOST.NETPORTPARAM）；restrictMasterIps 为真且列表为空时 fail-closed 拒连。
    QStringList allowedMasterIps;
    bool restrictMasterIps;
    // 遥控总投入允许遥信（CFGHOST.FILTERYX 信号 ID，0 表示不校验；CFGHOST.FILTERYXSTATE 为允许值，缺省 1）。
    qint64 controlEnableYxId;
    int controlEnableYxState;
    // 信息体地址基数（RESINFO 或本机 ini 的 YX/YC/YM/YKADDRBASE），用于本机覆盖时先扣旧基数再加新基数。
    int yxAddrBase;
    int ycAddrBase;
    int ymAddrBase;
    int ykAddrBase;
    // 对上转发：人工置数的点上送时是否带置数标识（品质描述的 SB 位）。RESINFO 或本机键 SBFLAG，缺省带。
    bool forwardSubstituted;
    // 对上转发：单点/双点开关类遥控是否强制先选择后执行（SBO），禁止直接发 S/E=0 直控。键 REQUIRESWITCHSBO / SWITCHSBO，缺省 false。
    bool forwardRequireSwitchSbo;
    // 对上转发：通道名称，优先取 CFGHOST.HOSTPORTDESCRIPTION，为空时取挂接端口 CFGCOMMPORT.PORTNAME。
    // 调度遥控的操作人写成「调度：名字」。
    QString channelName;
    // Modbus 端口级读取参数（RESINFO 或本机 ini 覆盖）：功能码、默认数据类型、字节序、帧间隔与连续块读开关。
    int modbusDigitalFunction;   // 0 表示默认 FC02（离散输入），可配 1（FC01 线圈）或 2（FC02）
    int modbusAnalogFunction;    // 0 表示默认 FC03（保持寄存器），可配 3（FC03）或 4（FC04 输入寄存器）
    ModbusDataType modbusAnalogType;
    bool modbusWordSwap;         // 兼容旧配置：32 位类型是否低字在前（CD AB）
    protocol::ModbusByteOrder modbusByteOrder;  // 0=ABCD, 1=DCBA, 2=BADC, 3=CDAB
    bool modbusBlockRead;        // 是否将连续点合并为多寄存器/多线圈块读，缺省开启
    int modbusFrameIntervalMs;   // 帧间额外等待毫秒（键 FRAMEINTV / MODBUSFRAMEINTV，0 表示按规约最小静默）
    int modbusCsPeriodSec;       // Modbus 校时周期（秒，键 CSPERIOD；-1 表示装置配了校时规则时默认 300 秒，0 表示禁用）
    QVector<ModbusUnitRuntime> modbusUnits;  // 挂接装置的保留参数模型列表
    // 端口级控制调度与 ARPSET 缺省参数（RESINFO / front.ini：CTRLBURST、POLLGUARDMS、MANUALHOLDMS、CTRLQUEUE、SETPOINTTYPE、SETPOINTSBO）。
    int ctrlBurst;
    int pollGuardMs;
    int manualHoldMs;
    int ctrlQueueLimit;
    int defaultSetpointType;
    bool defaultSetpointSbo;

    PortConfig()
        : nodeAbFlag(-1),
          commonAddress(0),
          slaveAddress(0),
          controlTimeoutMs(kDefaultOperTimeoutMs),
          kind(PortKind::Unsupported),
          hostId(0),
          forwardTableNo(0),
          fullScaleCode(32767),
          restrictMasterIps(false),
          controlEnableYxId(0),
          controlEnableYxState(1),
          yxAddrBase(0),
          ycAddrBase(0),
          ymAddrBase(0),
          ykAddrBase(0),
          forwardSubstituted(true),
          forwardRequireSwitchSbo(false),
          modbusDigitalFunction(0),
          modbusAnalogFunction(0),
          modbusAnalogType(ModbusDataType::Uint16),
          modbusWordSwap(false),
          modbusByteOrder(protocol::ModbusByteOrder::Normal),
          modbusBlockRead(true),
          modbusFrameIntervalMs(0),
          modbusCsPeriodSec(-1),
          modbusUnits(),
          ctrlBurst(kDefaultCtrlBurst),
          pollGuardMs(kDefaultPollGuardMs),
          manualHoldMs(kDefaultManualHoldMs),
          ctrlQueueLimit(kDefaultCtrlQueueLimit),
          defaultSetpointType(6),
          defaultSetpointSbo(false)
    {
    }
};

// 待现场确认：串口与 CAN 规约的 PORTPROTOCOLID 取值。仓库不含 STDPROTOCOL 行数据（NS3000 的 oradbupdate.xml 只有建表），
// 这三个值是假定的。104 和 502 已确认，不在此列。取值只写在 proto_debug 的 frame_fields.h 一处
// （报文监视页按它选逐字段解析的规约），与现场库核对后只改那里。
const qint64 kProtocolIdModbusRtu = proto_debug::kProtocolIdModbusRtu;  // 待现场确认
const qint64 kProtocolIdIec103 = proto_debug::kProtocolIdIec103;        // 待现场确认
const qint64 kProtocolIdCan = proto_debug::kProtocolIdCan;              // 待现场确认
const qint64 kProtocolIdIec61850 = proto_debug::kProtocolIdIec61850;

// IEC 103 的点号：FUN*256+INF。FUN、INF 各一字节，合成后在点表里唯一定位。
inline int iec103PointKey(qint64 fun, qint64 inf)
{
    return static_cast<int>(fun * 256 + inf);
}

// 一个点的绑定：点号按规约取。IEC 104 为 POINTID，IEC 103 为 FUN、INF 合成的 iec103PointKey，其余规约为 SEQINNODE。
inline PointBinding pointBindingOf(protocol::PointRole role, PortKind kind, qint64 pointId, qint64 seqInNode,
                                   qint64 fun, qint64 inf, qint64 signalId)
{
    PointBinding point;
    point.role = role;
    point.unitPointNo = static_cast<int>(pointId);
    if (kind == PortKind::Iec104) {
        point.pointId = static_cast<int>(pointId);
    } else if (kind == PortKind::Iec103) {
        point.pointId = iec103PointKey(fun, inf);
    } else {
        point.pointId = static_cast<int>(seqInNode);
    }
    point.signalId = signalId;
    return point;
}

inline PortKind portKindOf(qint64 protocolId)
{
    if (protocolId == proto_debug::kProtocolIdIec104) {
        return PortKind::Iec104;
    }
    if (protocolId == proto_debug::kProtocolIdModbusTcp) {
        return PortKind::ModbusTcp;
    }
    if (protocolId == kProtocolIdModbusRtu) {
        return PortKind::ModbusRtu;
    }
    if (protocolId == kProtocolIdIec103) {
        return PortKind::Iec103;
    }
    if (protocolId == kProtocolIdCan) {
        return PortKind::Can;
    }
    if (protocolId == kProtocolIdIec61850) {
        return PortKind::Iec61850;
    }
    return PortKind::Unsupported;
}

}  // namespace front
}  // namespace arp

#endif
