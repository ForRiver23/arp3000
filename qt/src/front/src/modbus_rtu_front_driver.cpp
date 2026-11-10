#include "arp/front/modbus_rtu_front_driver.h"

#include "arp/protocol/modbus_rtu_session.h"

namespace arp {
namespace front {

ModbusRtuFrontDriver::ModbusRtuFrontDriver(protocol::ModbusRtuSession* session,
                                           ByteTransport* transportA, ByteTransport* transportB,
                                           QObject* parent)
    : SessionDriver(session, transportA, transportB, parent)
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

protocol::SessionError ModbusRtuFrontDriver::feedSession(const QByteArray& bytes, qint64, int)
{
    // 串口只有一条链路，网侧不参与报文判断。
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
