#ifndef ARP_FRONT_PORT_CONFIG_H
#define ARP_FRONT_PORT_CONFIG_H

#include <QtCore/QString>
#include <QtCore/QVector>

#include "arp/protocol/dual_net.h"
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

enum class PortKind { Unsupported, Iec104, ModbusTcp, ModbusRtu, Iec103, Can };

// 调度转发的遥测上送形式：短浮点、归一化、标度化。由转发表的 SIGSUBTYPE 决定，取值约定见
// dispatch_convention.h。采集端口不用。
enum class AnalogForm { ShortFloat, Normalized, Scaled };

// 一个点的绑定：规约里的点号到实时库的信号号。
struct PointBinding {
    protocol::PointRole role;  // RoleDigital 为遥信，RoleAnalog 为遥测
    int pointId;               // IEC 104 为信息体地址 POINTID；Modbus 为通道号 SEQINNODE
    qint64 signalId;           // 遥信为 YXSIGNALID，遥测为 YCSIGNALID
    // 所属装置通讯地址（RTUNITINFO.COMMADDR）。小于 0 表示沿用端口级的 slaveAddress / commonAddress。
    int deviceAddress;
    bool soeTransfer;  // 遥信是否转发 SOE（转发表 YXSOETRANSFER 为真），只对遥信有效
    // 以下三项只对调度转发的遥测有效。
    AnalogForm analogForm;
    double fullScale;    // 归一化的满度值（工程量）：满度值对应满码值；不大于 0 表示没有配置
    double scaleFactor;  // 标度化的系数：上送值 = 工程值 × 系数

    PointBinding()
        : role(protocol::RoleNone),
          pointId(0),
          signalId(0),
          deviceAddress(-1),
          soeTransfer(false),
          analogForm(AnalogForm::ShortFloat),
          fullScale(0.0),
          scaleFactor(1.0)
    {
    }
};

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
          cp56Local(false),
          oneWayTimeoutSec(180)
    {
    }
};

// 缺省周期（用户确认的现场常值）：主站总召 15 分钟、电能召唤 15 分钟、对时 1 小时；正向子站全数据 60 秒。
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
    return options.csPeriodSec >= 0 ? options.csPeriodSec : 3600;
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

// Modbus 端口的缺省应答超时与重发次数；其他规约返回会话缺省（不改原来的行为）。
inline protocol::TimeoutConfig modbusTimeoutConfig(PortKind kind, int baud)
{
    protocol::TimeoutConfig timeout;
    if (!isModbusKind(kind)) {
        return timeout;
    }
    timeout.ackTimeoutMs = kind == PortKind::ModbusRtu ? modbusRtuResponseTimeoutMs(baud)
                                                       : kModbusTcpResponseTimeoutMs;
    timeout.retryLimit = kModbusRetryLimit;
    return timeout;
}

// 一个遥控的绑定：遥控信号号（RTCONTROL.CTRLSIGNALID）到本端口的点号。
// pointId 为合闸/缺省点号；tripPointId、stopPointId 小于 0 表示与 pointId 相同；
// deviceAddress 小于 0 表示沿用端口级的 slaveAddress / commonAddress。
struct ControlBinding {
    qint64 ctrlSignalId;
    int pointId;
    int tripPointId;
    int stopPointId;
    int deviceAddress;

    ControlBinding()
        : ctrlSignalId(0), pointId(0), tripPointId(-1), stopPointId(-1), deviceAddress(-1)
    {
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

// 一个端口的全部配置。port 是 CFGCOMMPORT 的一行，binding 是 RTUNITINFO 的双网列。
// deviceName 是串口设备名，属于本机配置，不进数据库。
struct PortConfig {
    protocol::CommPortLink port;
    protocol::DualNetBinding binding;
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
    // 调度转发通道（Iec104ForwardChannel）才有：调度通道 CFGDIAODU.DIAODUID，采集端口为 0。
    qint64 DIAODUID;
    // 调度转发：人工置数的点上送时是否带置数标识（品质描述的 SB 位）。本机键 SBFLAG，缺省带。
    bool forwardSubstituted;
    // 调度转发：调度通道的名字，取挂接端口的 CFGCOMMPORT.PORTNAME。
    // 调度遥控的操作人写成「调度：名字」。
    QString channelName;

    PortConfig()
        : commonAddress(0),
          slaveAddress(0),
          controlTimeoutMs(kDefaultOperTimeoutMs),
          kind(PortKind::Unsupported),
          DIAODUID(0),
          forwardSubstituted(true)
    {
    }
};

// 待现场确认：串口与 CAN 规约的 PORTPROTOCOLID 取值。仓库不含 STDPROTOCOL 行数据（NS3000 的 oradbupdate.xml 只有建表），
// 这三个值是假定的。104 和 502 已确认，不在此列。取值只写在 proto_debug 的 frame_fields.h 一处
// （报文监视页按它选逐字段解析的规约），与现场库核对后只改那里。
const qint64 kProtocolIdModbusRtu = proto_debug::kProtocolIdModbusRtu;  // 待现场确认
const qint64 kProtocolIdIec103 = proto_debug::kProtocolIdIec103;        // 待现场确认
const qint64 kProtocolIdCan = proto_debug::kProtocolIdCan;              // 待现场确认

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
    return PortKind::Unsupported;
}

}  // namespace front
}  // namespace arp

#endif
