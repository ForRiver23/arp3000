#include "arp/front/modbus_rtu_front_driver.h"

#include "arp/protocol/modbus_rtu_session.h"

namespace arp {
namespace front {

ModbusRtuFrontDriver::ModbusRtuFrontDriver(protocol::ModbusRtuSession* session,
                                           ByteTransport* transport, QObject* parent)
    : SessionDriver(session, transport, parent)
{
}

protocol::ModbusRtuSession* ModbusRtuFrontDriver::modbusRtu() const
{
    return static_cast<protocol::ModbusRtuSession*>(session());
}

bool ModbusRtuFrontDriver::sendRequest(const protocol::ModbusRequest& request)
{
    QByteArray frame;
    const protocol::SessionError error = modbusRtu()->sendRequest(request, nowMs(), &frame);
    return writeEncoded(error, frame);
}

protocol::SessionError ModbusRtuFrontDriver::feedSession(const QByteArray& bytes, qint64)
{
    return modbusRtu()->feed(bytes);
}

void ModbusRtuFrontDriver::afterFeed()
{
    protocol::ModbusMessage message;
    while (modbusRtu()->takeMessage(&message)) {
        emit messageReceived(message);
    }
}

}  // namespace front
}  // namespace arp
