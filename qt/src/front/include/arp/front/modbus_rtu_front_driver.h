#ifndef ARP_FRONT_MODBUS_RTU_FRONT_DRIVER_H
#define ARP_FRONT_MODBUS_RTU_FRONT_DRIVER_H

#include "arp/front/export.h"
#include "arp/front/session_driver.h"

namespace arp {
namespace protocol {
class ModbusRtuSession;
struct ModbusRequest;
struct ModbusMessage;
}  // namespace protocol

namespace front {

// Modbus RTU 主站驱动（串口）。与 TCP 版相同，但没有事务号，报文靠地址和 CRC 校验。
class ARP_FRONT_IO_EXPORT ModbusRtuFrontDriver : public SessionDriver {
    Q_OBJECT
public:
    ModbusRtuFrontDriver(protocol::ModbusRtuSession* session, ByteTransport* transportA,
                         ByteTransport* transportB, QObject* parent = nullptr);

    protocol::ModbusRtuSession* modbusRtu() const;

    bool sendRequest(const protocol::ModbusRequest& request);

signals:
    void messageReceived(const arp::protocol::ModbusMessage& message);

protected:
    protocol::SessionError feedSession(const QByteArray& bytes, qint64 nowMs, int netSide) override;
    void afterFeed() override;
};

}  // namespace front
}  // namespace arp

#endif
