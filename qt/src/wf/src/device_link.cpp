#include "arp/wf/device_link.h"

#include "arp/wf/wf_config.h"
#include "arp/wf/wf_convention.h"

#include "arp/front/serial_transport.h"
#include "arp/front/tcp_client_transport.h"

#include <QCoreApplication>
#include <QPointer>

namespace arp {
namespace wf {

namespace {

QString linkText(const char *source) {
    return QCoreApplication::translate("arp::wf::DeviceLink", source);
}

bool serialFrom(qint64 comNo, const QString &comName, qint64 baud, qint64 dataBits, qint64 stopBits,
                qint64 parity, DeviceLink *out, QString *error) {
    DeviceLink link;
    link.kind = DeviceLink::Kind::Serial;
    link.serialDevice = comName.trimmed().isEmpty()
                            ? (comNo > 0 ? serialDeviceNameOf(comNo) : QString())
                            : comName.trimmed();
    link.serial.PARAASYNBAUD = static_cast<int>(baud);
    link.serial.PARAASYNDATABIT = static_cast<int>(dataBits);
    link.serial.PARAASYNSTOPBIT = static_cast<int>(stopBits);
    link.serial.PARAASYNCHECKBIT = static_cast<int>(parity);
    if (link.serialDevice.isEmpty()) {
        *error = linkText(QT_TRANSLATE_NOOP("arp::wf::DeviceLink", "五防装置的串口号没有设置"));
        return false;
    }
    if (!protocol::serialLinkUsable(link.serial)) {
        *error = linkText(
            QT_TRANSLATE_NOOP("arp::wf::DeviceLink", "五防装置的波特率、数据位或停止位设置有误"));
        return false;
    }
    *out = link;
    return true;
}

}  // namespace

bool deviceLinkFromSysInfo(const arp::SYSINFOTABLE &row, DeviceLink *out, QString *error) {
    return serialFrom(row.WFCOMMNO, QString(), row.WFBAUDRATE, row.WFDATABIT, row.WFSTOPBIT,
                      row.WFPARITYBIT, out, error);
}

bool deviceLinkFromHostConfig(const arp::WFHOSTCFG &row, DeviceLink *out, QString *error) {
    if (row.COMMTYPE == kHostCommSerial) {
        return serialFrom(row.COMNO, row.COMNAME, row.BAUDRATE, row.DATABITS, row.STOPBITS,
                          row.PARITY, out, error);
    }
    if (row.COMMTYPE != kHostCommNet) {
        *error = linkText(QT_TRANSLATE_NOOP("arp::wf::DeviceLink", "五防主机的通讯方式设置有误"));
        return false;
    }
    DeviceLink link;
    link.kind = DeviceLink::Kind::Network;
    link.addressA = row.IP_A.trimmed();
    link.addressB = row.IP_B.trimmed();
    link.port = static_cast<int>(row.WFHOSTPORT);
    if (link.addressA.isEmpty() || link.port <= 0 || link.port > 65535) {
        *error =
            linkText(QT_TRANSLATE_NOOP("arp::wf::DeviceLink", "五防主机的网络地址或端口设置有误"));
        return false;
    }
    *out = link;
    return true;
}

bool deviceLinkOf(const WfConfig &config, DeviceLink *out, QString *error) {
    if (kDeviceLinkSource == DeviceLinkSource::SysInfoSerial) {
        return deviceLinkFromSysInfo(config.sysInfo(), out, error);
    }
    for (const arp::WFHOSTCFG &row : config.tables().hosts) {
        if (row.ISWFHOSTEXIST != 0) {
            return deviceLinkFromHostConfig(row, out, error);
        }
    }
    *error = linkText(QT_TRANSLATE_NOOP("arp::wf::DeviceLink", "没有设置五防主机"));
    return false;
}

bool keyLinkFromConfig(const arp::CFGWFKEYCOMMPARAM &row, KeyLink *out, QString *error) {
    KeyLink link;
    link.keyId = row.KEYID;
    link.keyTypeId = row.KEYTYPEID;
    link.serialDevice = row.SERIALPORTNAME.trimmed();
    link.serial.PARAASYNBAUD = static_cast<int>(row.BAUDRATE);
    link.serial.PARAASYNDATABIT = static_cast<int>(row.DATABIT);
    link.serial.PARAASYNSTOPBIT = static_cast<int>(row.STOPBIT);
    link.serial.PARAASYNCHECKBIT = static_cast<int>(row.CHECKBIT);
    if (link.serialDevice.isEmpty()) {
        *error = linkText(QT_TRANSLATE_NOOP("arp::wf::DeviceLink", "电脑钥匙串口名未设置"));
        return false;
    }
    if (!protocol::serialLinkUsable(link.serial)) {
        *error =
            linkText(QT_TRANSLATE_NOOP("arp::wf::DeviceLink", "电脑钥匙串口参数设置有误"));
        return false;
    }
    *out = link;
    return true;
}

front::ByteTransport *createKeyTransport(const KeyLink &link, QObject *parent) {
    front::SerialTransport *serial = new front::SerialTransport(parent);
    serial->setDeviceName(link.serialDevice);
    serial->setSerialLink(link.serial);
    return serial;
}

front::ByteTransport *createDeviceTransport(const DeviceLink &link, QObject *parent) {
    if (link.kind == DeviceLink::Kind::Serial) {
        front::SerialTransport *serial = new front::SerialTransport(parent);
        serial->setDeviceName(link.serialDevice);
        serial->setSerialLink(link.serial);
        return serial;
    }
    if (!link.addressB.trimmed().isEmpty()) {
        const int portB = link.portB > 0 ? link.portB : link.port;
        return new DualDeviceTransport(link.addressA, link.port, link.addressB, portB, parent);
    }
    front::TcpClientTransport *tcp = new front::TcpClientTransport(parent);
    tcp->setEndpoint(link.addressA, link.port);
    return tcp;
}

DualDeviceTransport::DualDeviceTransport(const QString &hostA, int portA,
                                                   const QString &hostB, int portB,
                                                   QObject *parent)
    : front::ByteTransport(parent),
      m_activeChannel(0),
      m_wantOpen(false),
      m_channelOpened(false),
      m_connectTimeoutMs(1500),
      m_current(nullptr) {
    m_hosts[0] = hostA.trimmed();
    m_ports[0] = portA;
    m_hosts[1] = hostB.trimmed();
    m_ports[1] = portB > 0 ? portB : portA;
    m_connectTimer.setSingleShot(true);
    connect(&m_connectTimer, &QTimer::timeout, this, &DualDeviceTransport::failoverToOther);
    m_retryTimer.setSingleShot(true);
    connect(&m_retryTimer, &QTimer::timeout, this, &DualDeviceTransport::connectActive);
}

DualDeviceTransport::~DualDeviceTransport() {
    m_wantOpen = false;
    m_channelOpened = false;
    m_connectTimer.stop();
    m_retryTimer.stop();
    if (m_current != nullptr) {
        m_current->disconnect(this);
        m_current->close();
        m_current = nullptr;
    }
}

void DualDeviceTransport::setConnectTimeoutMs(int ms) {
    m_connectTimeoutMs = ms > 0 ? ms : 1500;
}

void DualDeviceTransport::open() {
    m_wantOpen = true;
    m_activeChannel = 0;
    connectActive();
}

void DualDeviceTransport::close() {
    const bool wasOpen = m_channelOpened || isOpen();
    m_channelOpened = false;
    m_wantOpen = false;
    m_connectTimer.stop();
    m_retryTimer.stop();
    if (m_current != nullptr) {
        m_current->disconnect(this);
        m_current->close();
        m_current->deleteLater();
        m_current = nullptr;
    }
    if (wasOpen) {
        emit disconnected();
    }
}

bool DualDeviceTransport::isOpen() const {
    return m_current != nullptr && m_current->isOpen();
}

qint64 DualDeviceTransport::write(const QByteArray &data) {
    if (m_current == nullptr || !m_current->isOpen()) {
        setErrorText(tr("独立五防双网口链路尚未建立"));
        return -1;
    }
    const qint64 n = m_current->write(data);
    if (n < 0) {
        setErrorText(m_current->errorText());
    }
    return n;
}

void DualDeviceTransport::failover() {
    failoverToOther();
}

void DualDeviceTransport::connectActive() {
    m_connectTimer.stop();
    m_retryTimer.stop();
    m_channelOpened = false;
    if (m_current != nullptr) {
        m_current->disconnect(this);
        m_current->close();
        m_current->deleteLater();
        m_current = nullptr;
    }
    if (!m_wantOpen) {
        return;
    }
    front::TcpClientTransport *tcp = new front::TcpClientTransport(this);
    tcp->setEndpoint(m_hosts[m_activeChannel], m_ports[m_activeChannel]);
    tcp->setReconnectIntervalMs(0);
    tcp->setConnectTimeoutMs(m_connectTimeoutMs);
    m_current = tcp;
    connect(tcp, &front::ByteTransport::opened, this, [this]() {
        m_connectTimer.stop();
        m_channelOpened = true;
        emit opened();
    });
    connect(tcp, &front::ByteTransport::bytesReceived, this,
            &front::ByteTransport::bytesReceived);
    connect(tcp, &front::ByteTransport::disconnected, this, [this]() {
        const bool wasOpen = m_channelOpened;
        m_channelOpened = false;
        if (wasOpen) {
            emit disconnected();
        }
        if (m_wantOpen) {
            failoverToOther();
        }
    });
    connect(tcp, &front::ByteTransport::errorOccurred, this, [this](const QString &msg) {
        // ByteTransport::setErrorText 内部已发一次 errorOccurred，切勿重复 emit。
        setErrorText(msg);
        if (m_wantOpen) {
            failoverToOther();
        }
    });
    m_connectTimer.start(m_connectTimeoutMs);
    tcp->open();
}

void DualDeviceTransport::failoverToOther() {
    if (!m_wantOpen) {
        return;
    }
    const bool wasOpen = m_channelOpened || (m_current != nullptr && m_current->isOpen());
    m_channelOpened = false;
    m_connectTimer.stop();
    m_retryTimer.stop();
    if (m_current != nullptr) {
        m_current->disconnect(this);
        m_current->close();
        m_current->deleteLater();
        m_current = nullptr;
    }
    if (wasOpen) {
        emit disconnected();
    }
    m_activeChannel = (m_activeChannel == 0 && !m_hosts[1].isEmpty()) ? 1 : 0;
    emit channelSwitched(m_activeChannel);
    m_retryTimer.start(50);
}

}  // namespace wf
}  // namespace arp
