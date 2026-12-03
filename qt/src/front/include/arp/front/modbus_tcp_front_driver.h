#ifndef ARP_FRONT_MODBUS_TCP_FRONT_DRIVER_H
#define ARP_FRONT_MODBUS_TCP_FRONT_DRIVER_H

#include "arp/front/export.h"
#include "arp/front/session_driver.h"

namespace arp {
namespace protocol {
class ModbusTcpSession;
struct ModbusRequest;
struct ModbusMessage;
}  // namespace protocol

namespace front {

// Modbus TCP 主站驱动。sendRequest 编码并写出一条请求；响应以 messageReceived 发出。
class ARP_FRONT_IO_EXPORT ModbusTcpFrontDriver : public SessionDriver {
    Q_OBJECT
public:
    ModbusTcpFrontDriver(protocol::ModbusTcpSession* session, ByteTransport* transportA,
                         ByteTransport* transportB, QObject* parent = nullptr);

    protocol::ModbusTcpSession* modbusTcp() const;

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
