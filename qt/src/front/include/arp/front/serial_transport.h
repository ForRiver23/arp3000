#ifndef ARP_FRONT_SERIAL_TRANSPORT_H
#define ARP_FRONT_SERIAL_TRANSPORT_H

#include <QtCore/QString>
#include <QtSerialPort/QSerialPort>

#include "arp/front/byte_transport.h"
#include "arp/protocol/port_link.h"

namespace arp {
namespace front {

// 串口传输（Modbus RTU、IEC 103 用）。
// 波特率、数据位、停止位、校验取自 CFGCOMMPORT 的 PARAASYNBAUD、PARAASYNDATABIT、
// PARAASYNSTOPBIT、PARAASYNCHECKBIT（见 protocol::SerialLink）。
// 系统设备名不在这些列里：CFGCOMMPORT 只有 PORTNAME 这个库里的逻辑名，设备名由调用方单独给。
class SerialTransport : public ByteTransport {
    Q_OBJECT
public:
    explicit SerialTransport(QObject* parent = nullptr);
    virtual ~SerialTransport();

    void setDeviceName(const QString& name);
    QString deviceName() const;

    void setSerialLink(const protocol::SerialLink& link);
    const protocol::SerialLink& serialLink() const;

    void open() override;
    void close() override;
    bool isOpen() const override;
    qint64 write(const QByteArray& bytes) override;

private slots:
    void onReadyRead();
    void onError(QSerialPort::SerialPortError error);

private:
    QSerialPort* m_port;
    QString m_device;
    protocol::SerialLink m_link;
};

}  // namespace front
}  // namespace arp

#endif
