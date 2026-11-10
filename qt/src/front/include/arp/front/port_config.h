#ifndef ARP_FRONT_PORT_CONFIG_H
#define ARP_FRONT_PORT_CONFIG_H

#include <QtCore/QString>
#include <QtCore/QVector>

#include "arp/protocol/dual_net.h"
#include "arp/protocol/port_link.h"
#include "arp/protocol/types.h"

namespace arp {
namespace front {

// 前置进程能驱动的规约。PORTPROTOCOLID 决定：104 为 IEC 60870-5-104，502 为 Modbus TCP，3 为 Modbus RTU，103 为 IEC 60870-5-103。
// 3 和 103 的取值没有在仓库的 STDPROTOCOL 数据里核对过（仓库不含行数据），待与现场库核对。
// 其他规约的端口保留配置，但前置进程跳过并写日志。
// 遥控选择、执行、撤销等待对端确认的缺省时间，与 SYSINFOTABLE.OPERTIMEOUT 的库缺省一致（秒）。
// 正式取值由 arp_config 读 SYSINFOTABLE 后替换；这里只是没有装入时的兜底。
const int kDefaultOperTimeoutMs = 15000;

enum class PortKind { Unsupported, Iec104, ModbusTcp, ModbusRtu, Iec103 };

// 一个点的绑定：规约里的点号到实时库的信号号。
struct PointBinding {
    protocol::PointRole role;  // RoleDigital 为遥信，RoleAnalog 为遥测
    int pointId;               // IEC 104 为信息体地址 POINTID；Modbus 为通道号 SEQINNODE
    qint64 signalId;           // 遥信为 YXSIGNALID，遥测为 YCSIGNALID
    bool soeTransfer;          // 遥信是否转发 SOE（转发表 YXSOETRANSFER 为真），只对遥信有效

    PointBinding() : role(protocol::RoleNone), pointId(0), signalId(0), soeTransfer(false) {}
};

// 一个遥控的绑定：遥控信号号（RTCONTROL.CTRLSIGNALID）到本端口的点号。
struct ControlBinding {
    qint64 ctrlSignalId;
    int pointId;

    ControlBinding() : ctrlSignalId(0), pointId(0) {}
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
    protocol::TimeoutConfig timeout;  // 应答超时与重发次数，规约会话使用
    int controlTimeoutMs;  // 选择、执行、撤销等待对端确认的时间
    PortKind kind;

    PortConfig()
        : commonAddress(0), slaveAddress(0), controlTimeoutMs(kDefaultOperTimeoutMs), kind(PortKind::Unsupported) {}
};

// 待现场确认：串口规约的 PORTPROTOCOLID 取值。仓库不含 STDPROTOCOL 行数据（NS3000 的 oradbupdate.xml 只有建表），
// 这两个值是假定的。与现场库核对后只改这里。104 和 502 已确认，不在此列。
const qint64 kProtocolIdModbusRtu = 3;  // 待现场确认
const qint64 kProtocolIdIec103 = 103;   // 待现场确认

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
    if (protocolId == 104) {
        return PortKind::Iec104;
    }
    if (protocolId == 502) {
        return PortKind::ModbusTcp;
    }
    if (protocolId == kProtocolIdModbusRtu) {
        return PortKind::ModbusRtu;
    }
    if (protocolId == kProtocolIdIec103) {
        return PortKind::Iec103;
    }
    return PortKind::Unsupported;
}

}  // namespace front
}  // namespace arp

#endif
