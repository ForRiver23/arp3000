#include "arp/front/modbus_tcp_front_driver.h"

#include "arp/protocol/modbus_tcp_session.h"

namespace arp {
namespace front {

ModbusTcpFrontDriver::ModbusTcpFrontDriver(protocol::ModbusTcpSession* session,
                                           ByteTransport* transportA, ByteTransport* transportB,
                                           QObject* parent)
    : SessionDriver(session, transportA, transportB, parent)
{}

protocol::ModbusTcpSession* ModbusTcpFrontDriver::modbusTcp() const
{
    return static_cast<protocol::ModbusTcpSession*>(session());
}

bool ModbusTcpFrontDriver::sendRequest(const protocol::ModbusRequest& request)
{
    QByteArray frame;
    const protocol::SessionError error = modbusTcp()->sendRequest(request, nowMs(), &frame);
    return writeEncoded(error, frame);
}

protocol::SessionError ModbusTcpFrontDriver::feedSession(const QByteArray& bytes, qint64,
                                                         int netSide)
{
    // Modbus TCP 的会话超时由 onTick 处理，feed 不需要时间。
    return modbusTcp()->feed(bytes, netSide);
}

void ModbusTcpFrontDriver::afterFeed()
{
    protocol::ModbusMessage message;
    while (modbusTcp()->takeMessage(&message)) {
        emit messageReceived(message);
    }
}

}  // namespace front
}  // namespace arp
