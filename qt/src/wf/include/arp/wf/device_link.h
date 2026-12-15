#ifndef ARP_WF_DEVICE_LINK_H
#define ARP_WF_DEVICE_LINK_H

#include "arp/wf/export.h"

#include "arp/front/byte_transport.h"
#include "arp/protocol/port_link.h"

#include <QString>
#include <QTimer>

class QObject;

namespace arp {
struct CFGWFKEYCOMMPARAM;
struct SYSINFOTABLE;
struct WFHOSTCFG;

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
    int portB = 0;                // B 网口端口（<=0 时复用 port）
};

// 电脑钥匙串口链路参数（CFGWFKEYCOMMPARAM）。
struct ARP_WF_EXPORT KeyLink {
    qint64 keyId = 0;
    qint64 keyTypeId = 0;
    QString serialDevice;
    protocol::SerialLink serial;
};

// SYSINFOTABLE 的串口参数：WFCOMMNO、WFBAUDRATE、WFDATABIT、WFSTOPBIT、WFPARITYBIT。
ARP_WF_EXPORT bool deviceLinkFromSysInfo(const arp::SYSINFOTABLE &row, DeviceLink *out, QString *error);
// WFHOSTCFG 的一行：COMMTYPE 为串口时取 COMNO（或 COMNAME）、BAUDRATE、DATABITS、STOPBITS、PARITY；
// 为网口时取 IP_A、IP_B、WFHOSTPORT。
ARP_WF_EXPORT bool deviceLinkFromHostConfig(const arp::WFHOSTCFG &row, DeviceLink *out, QString *error);
// 按 wf_convention.h 的 kDeviceLinkSource 选一条（WFHOSTCFG 取 ISWFHOSTEXIST 非 0 的第一行）。
ARP_WF_EXPORT bool deviceLinkOf(const WfConfig &config, DeviceLink *out, QString *error);

// 从 CFGWFKEYCOMMPARAM 构造电脑钥匙串口参数。
ARP_WF_EXPORT bool keyLinkFromConfig(const arp::CFGWFKEYCOMMPARAM &row, KeyLink *out,
                                     QString *error);
ARP_WF_EXPORT front::ByteTransport *createKeyTransport(const KeyLink &link, QObject *parent);

// 按链路参数建传输（arp_front_transport 的串口或 TCP 客户端）。返回的对象归 parent。
// 当网口同时配了 IP_A 与 IP_B 时，自动返回支持 A/B 双通道故障切换的 DualDeviceTransport。
ARP_WF_EXPORT front::ByteTransport *createDeviceTransport(const DeviceLink &link, QObject *parent);

// 独立五防主机 A/B 双网口自动切换传输：先连主通道 A，若建链超时或断线则自动切至备用通道 B 并交替重试。
class ARP_WF_EXPORT DualDeviceTransport : public front::ByteTransport {
    Q_OBJECT
public:
    DualDeviceTransport(const QString &hostA, int portA, const QString &hostB, int portB,
                             QObject *parent = nullptr);
    ~DualDeviceTransport() override;

    void setConnectTimeoutMs(int ms);
    int activeChannel() const { return m_activeChannel; }  // 0 = A, 1 = B

    void open() override;
    void close() override;
    bool isOpen() const override;
    qint64 write(const QByteArray &data) override;
    // 主动断开当前通道并立即切换到另一侧网口重连（供心跳失联超时等半开检测调用）。
    void failover();

signals:
    void channelSwitched(int channel);

private:
    void connectActive();
    void failoverToOther();

    QString m_hosts[2];
    int m_ports[2];
    int m_activeChannel;
    bool m_wantOpen;
    bool m_channelOpened;
    int m_connectTimeoutMs;
    front::ByteTransport *m_current;
    QTimer m_connectTimer;
    QTimer m_retryTimer;
};

}  // namespace wf
}  // namespace arp

#endif
