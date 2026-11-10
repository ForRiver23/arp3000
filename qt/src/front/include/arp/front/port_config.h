#ifndef ARP_FRONT_PORT_CONFIG_H
#define ARP_FRONT_PORT_CONFIG_H

#include <QtCore/QString>
#include <QtCore/QVector>

#include "arp/protocol/dual_net.h"
#include "arp/protocol/port_link.h"
#include "arp/protocol/types.h"

namespace arp {
namespace front {

// 前置进程能驱动的规约。PORTPROTOCOLID 决定：104 为 IEC 60870-5-104，502 为 Modbus TCP，3 为 Modbus RTU。
// 其他规约的端口保留配置，但前置进程跳过并写日志。
// 遥控选择、执行、撤销等待对端确认的缺省时间，与 SYSINFOTABLE.OPERTIMEOUT 的库缺省一致（秒）。
// 正式取值由 arp_config 读 SYSINFOTABLE 后替换；这里只是没有装入时的兜底。
const int kDefaultOperTimeoutMs = 15000;

enum class PortKind { Unsupported, Iec104, ModbusTcp, ModbusRtu };

// 一个点的绑定：规约里的点号到实时库的信号号。
struct PointBinding {
    protocol::PointRole role;  // RoleDigital 为遥信，RoleAnalog 为遥测
    int pointId;               // IEC 104 为信息体地址 POINTID；Modbus 为通道号 SEQINNODE
    qint64 signalId;           // 遥信为 YXSIGNALID，遥测为 YCSIGNALID

    PointBinding() : role(protocol::RoleNone), pointId(0), signalId(0) {}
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

inline PortKind portKindOf(qint64 protocolId)
{
    if (protocolId == 104) {
        return PortKind::Iec104;
    }
    if (protocolId == 502) {
        return PortKind::ModbusTcp;
    }
    if (protocolId == 3) {
        return PortKind::ModbusRtu;
    }
    return PortKind::Unsupported;
}

}  // namespace front
}  // namespace arp

#endif
