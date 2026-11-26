#ifndef ARP_FRONT_SERIAL_TRANSPORT_H
#define ARP_FRONT_SERIAL_TRANSPORT_H

#include "arp/front/export.h"

#include <QtCore/QString>
#include <QtCore/QTimer>
#include <QtSerialPort/QSerialPort>

#include "arp/front/byte_transport.h"
#include "arp/protocol/port_link.h"

namespace arp {
namespace front {

// 串口传输（Modbus RTU、IEC 103 用）。
// 波特率、数据位、停止位、校验取自 CFGCOMMPORT 的 PARAASYNBAUD、PARAASYNDATABIT、
// PARAASYNSTOPBIT、PARAASYNCHECKBIT（见 protocol::SerialLink）。
// 系统设备名不在这些列里：CFGCOMMPORT 只有 PORTNAME 这个库里的逻辑名，设备名由调用方单独给。
// open() 后保持打开意图：初次打开失败或 USB 串口拔出报 ResourceError 后按重连间隔自动重试，直到 close()。
class ARP_FRONT_TRANSPORT_EXPORT SerialTransport : public ByteTransport {
    Q_OBJECT
public:
    static const int kDefaultReconnectMs = 1000;

    explicit SerialTransport(QObject* parent = nullptr);
    virtual ~SerialTransport();

    void setDeviceName(const QString& name);
    QString deviceName() const;

    void setSerialLink(const protocol::SerialLink& link);
    const protocol::SerialLink& serialLink() const;

    // 自动重连间隔（毫秒）。小于等于 0 表示打开失败或设备拔出后不自动重试。
    void setReconnectIntervalMs(int ms);
    int reconnectIntervalMs() const;

    void open() override;
    void close() override;
    bool isOpen() const override;
    qint64 write(const QByteArray& bytes) override;

private slots:
    void onReadyRead();
    void onError(QSerialPort::SerialPortError error);
    void onReconnectTimer();

private:
    void openNow();
    void scheduleReconnect();

    QSerialPort* m_port;
    QTimer m_reconnectTimer;
    QString m_device;
    protocol::SerialLink m_link;
    int m_reconnectMs;
    bool m_wanted;
};

}  // namespace front
}  // namespace arp

#endif
