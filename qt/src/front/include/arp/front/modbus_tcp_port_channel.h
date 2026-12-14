#ifndef ARP_FRONT_MODBUS_TCP_PORT_CHANNEL_H
#define ARP_FRONT_MODBUS_TCP_PORT_CHANNEL_H

#include "arp/front/export.h"
#include "arp/front/port_channel.h"
#include "arp/protocol/modbus_rtu_session.h"

#include <QtCore/QTimer>

namespace arp {
namespace protocol {
class ModbusTcpSession;
struct ModbusMessage;
}  // namespace protocol

namespace front {

class ModbusTcpFrontDriver;

// Modbus TCP 主站端口。按 POLLINGINTV 轮询点表：遥信读离散输入，遥测读保持寄存器，逐点一条请求。
// 响应里带着请求时记下的信号号，直接写实时库。
// 应答由 PortChannel::applyModbusRead 写库：遥信只在变了时入队；异常应答、格式不对的应答只置该点无效、
// 接着轮询下一个点；应答超时与重发次数取 PortConfig.timeout（用户 2026-11-23「修modebus」）。
// 遥控只有执行一步：写单线圈或写单寄存器。选择和撤销在 Modbus 上没有对应动作，直接回报成功。
class ARP_FRONT_IO_EXPORT ModbusTcpPortChannel : public PortChannel {
    Q_OBJECT
public:
    ModbusTcpPortChannel(const PortConfig& config, RtdbSink* sink, QObject* parent = nullptr);
    virtual ~ModbusTcpPortChannel();

protected:
    bool buildSession() override;
    void destroySession() override;
    bool handleLinkTimeout() override;
    bool supportsCommand(const ControlBinding& binding,
                         const rtdb::CommandValue& command) const override;
    bool isControlBusy() const override;
    bool startScheduledCommand(const ScheduledCommand& item) override;
    bool isPollDueForScheduler() const override;
    void runScheduledPoll() override;

private slots:
    void onPollTimer();
    void pollNextBlock();
    void onMessage(const arp::protocol::ModbusMessage& message);
    void onControlTimer();
    void trySendControl();

private:
    // 已接收或已发出、等待应答的遥控/遥调（支持单步写与 YKB/YTB 两步 RMW 读改写）。
    struct PendingControl {
        bool active;
        bool sent;
        qint64 deadlineMs;
        ModbusControlPlan plan;

        PendingControl() : active(false), sent(false), deadlineMs(0), plan() {}
    };

    struct SlaveBackoff {
        int failCount;
        qint64 nextRetryMonoMs;

        SlaveBackoff() : failCount(0), nextRetryMonoMs(0) {}
    };

    void finishControl(int result);
    void enqueueTimeSyncIfDue();
    bool trySendTimeSync();
    void scheduleNextPoll();
    void pollNextBlockInternal(bool allowControlYield);

    protocol::ModbusTcpSession* m_modbus;
    ModbusTcpFrontDriver* m_modbusDriver;
    QTimer m_pollTimer;
    QTimer m_controlTimer;
    QTimer m_chainTimer;
    QVector<ModbusReadBlock> m_blocks;
    QVector<ModbusUnitRuntime> m_timeSyncUnits;
    QVector<int> m_pendingTimeSync;
    bool m_timeSyncInFlight;
    int m_activeTimeSyncSlave;
    qint64 m_lastTimeSyncMs;
    int m_distinctSlaveCount;
    QSet<int> m_failedSlaves;
    QHash<int, SlaveBackoff> m_slaveBackoff;
    int m_nextBlock;
    int m_roundRemaining;
    int m_activeBlockIndex;
    ModbusReadBlock m_activeBlock;
    PendingControl m_pending;
};

}  // namespace front
}  // namespace arp

#endif
