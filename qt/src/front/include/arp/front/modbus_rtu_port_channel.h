#ifndef ARP_FRONT_MODBUS_RTU_PORT_CHANNEL_H
#define ARP_FRONT_MODBUS_RTU_PORT_CHANNEL_H

#include "arp/front/port_channel.h"

#include <QtCore/QTimer>

namespace arp {
namespace protocol {
class ModbusRtuSession;
struct ModbusMessage;
}  // namespace protocol

namespace front {

class ModbusRtuFrontDriver;

// Modbus RTU 主站端口（串口）。按 POLLINGINTV 轮询点表：遥信读离散输入，遥测读保持寄存器，逐点一条请求。
// 响应里带着请求时记下的信号号，直接写实时库。
// 遥控只有执行一步：写单线圈或写单寄存器。选择和撤销在 Modbus 上没有对应动作，直接回报成功。
class ModbusRtuPortChannel : public PortChannel {
    Q_OBJECT
public:
    ModbusRtuPortChannel(const PortConfig& config, RtdbSink* sink, QObject* parent = nullptr);
    virtual ~ModbusRtuPortChannel();

    bool handleCommand(const ControlBinding& binding, const rtdb::CommandValue& command) override;

protected:
    bool buildSession() override;
    void destroySession() override;

private slots:
    void onPollTimer();
    void onMessage(const arp::protocol::ModbusMessage& message);
    void onControlTimer();

private:
    // 已发出、等待写响应的遥控。
    struct PendingControl {
        bool active;
        qint64 ctrlSignalId;
        int controlStep;
        qint64 deadlineMs;

        PendingControl() : active(false), ctrlSignalId(0), controlStep(0), deadlineMs(0) {}
    };

    void finishControl(int result);

    protocol::ModbusRtuSession* m_modbus;
    ModbusRtuFrontDriver* m_modbusDriver;
    QTimer m_pollTimer;
    QTimer m_controlTimer;
    int m_nextPoint;
    PendingControl m_pending;
};

}  // namespace front
}  // namespace arp

#endif
