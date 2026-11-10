#ifndef ARP_FRONT_MODBUS_TCP_PORT_CHANNEL_H
#define ARP_FRONT_MODBUS_TCP_PORT_CHANNEL_H

#include <QtCore/QTimer>

#include "arp/front/port_channel.h"

namespace arp {
namespace protocol {
class ModbusTcpSession;
struct ModbusMessage;
}  // namespace protocol

namespace front {

class ModbusTcpFrontDriver;

// Modbus TCP 主站端口。按 POLLINGINTV 轮询点表：遥信读离散输入，遥测读保持寄存器，逐点一条请求。
// 上一条请求未完成时不发下一条；响应里带着请求时记下的信号号，直接写实时库。
class ModbusTcpPortChannel : public PortChannel {
    Q_OBJECT
public:
    ModbusTcpPortChannel(const PortConfig& config, RtdbSink* sink, QObject* parent = nullptr);
    virtual ~ModbusTcpPortChannel();

protected:
    bool buildSession() override;
    void destroySession() override;

private slots:
    void onPollTimer();
    void onMessage(const arp::protocol::ModbusMessage& message);

private:
    protocol::ModbusTcpSession* m_modbus;
    ModbusTcpFrontDriver* m_modbusDriver;
    QTimer m_pollTimer;
    int m_nextPoint;
};

}  // namespace front
}  // namespace arp

#endif
