#include "arp/wf/device_link.h"

#include "arp/wf/wf_config.h"
#include "arp/wf/wf_convention.h"

#include "arp/front/serial_transport.h"
#include "arp/front/tcp_client_transport.h"

#include <QCoreApplication>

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

front::ByteTransport *createDeviceTransport(const DeviceLink &link, QObject *parent) {
    if (link.kind == DeviceLink::Kind::Serial) {
        front::SerialTransport *serial = new front::SerialTransport(parent);
        serial->setDeviceName(link.serialDevice);
        serial->setSerialLink(link.serial);
        return serial;
    }
    front::TcpClientTransport *tcp = new front::TcpClientTransport(parent);
    tcp->setEndpoint(link.addressA, link.port);
    return tcp;
}

}  // namespace wf
}  // namespace arp
