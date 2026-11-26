#ifndef ARP_WF_DEVICE_LINK_H
#define ARP_WF_DEVICE_LINK_H

#include "arp/wf/export.h"

#include "arp/protocol/port_link.h"

#include <QString>

class QObject;

namespace arp {
struct SYSINFOTABLE;
struct WFHOSTCFG;

namespace front {
class ByteTransport;
}

namespace wf {

class WfConfig;

// 独立五防装置的链路参数。
struct ARP_WF_EXPORT DeviceLink {
    enum class Kind { Serial, Network };

    Kind kind = Kind::Serial;
    QString serialDevice;         // 系统串口名（COM3、ttyS2 等）
    protocol::SerialLink serial;  // 波特率、数据位、停止位、校验位
    QString addressA;             // WFHOSTCFG.IP_A
    QString addressB;             // WFHOSTCFG.IP_B，可为空
    int port = 0;                 // WFHOSTCFG.WFHOSTPORT
};

// SYSINFOTABLE 的串口参数：WFCOMMNO、WFBAUDRATE、WFDATABIT、WFSTOPBIT、WFPARITYBIT。
ARP_WF_EXPORT bool deviceLinkFromSysInfo(const arp::SYSINFOTABLE &row, DeviceLink *out, QString *error);
// WFHOSTCFG 的一行：COMMTYPE 为串口时取 COMNO（或 COMNAME）、BAUDRATE、DATABITS、STOPBITS、PARITY；
// 为网口时取 IP_A、IP_B、WFHOSTPORT。
ARP_WF_EXPORT bool deviceLinkFromHostConfig(const arp::WFHOSTCFG &row, DeviceLink *out, QString *error);
// 按 wf_convention.h 的 kDeviceLinkSource 选一条（WFHOSTCFG 取 ISWFHOSTEXIST 非 0 的第一行）。
ARP_WF_EXPORT bool deviceLinkOf(const WfConfig &config, DeviceLink *out, QString *error);

// 按链路参数建传输（arp_front_transport 的串口或 TCP 客户端）。网口先连 A 地址；
// A、B 双地址的切换等真实规约接入时按厂家要求再做。返回的对象归 parent。
ARP_WF_EXPORT front::ByteTransport *createDeviceTransport(const DeviceLink &link, QObject *parent);

}  // namespace wf
}  // namespace arp

#endif
