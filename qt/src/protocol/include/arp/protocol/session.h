#ifndef ARP_PROTOCOL_SESSION_H
#define ARP_PROTOCOL_SESSION_H

#include "arp/protocol/export.h"

#include "arp/protocol/dual_net.h"
#include "arp/protocol/port_link.h"
#include "arp/protocol/types.h"

namespace arp {
namespace protocol {

// 前置规约会话：编码、解码、超时、重发、链路状态。不负责套接字和串口驱动。
class ARP_PROTOCOL_EXPORT Session {
public:
    virtual ~Session();
    virtual SessionTick onTick(qint64 nowMs) = 0;
    virtual bool hasOutstanding() const;
    // 上层主动放弃当前在途请求（如遥控超时）时调用，停止后续重发。
    virtual void cancelOutstanding();
    // 帧编码完成后底层写传输失败（报文实际未送出）时调用，撤销刚布防的重发槽与在途状态。
    virtual void cancelUnsent();
    // 取出 feed() 中产生的立即动作（如双网切换后的通道遥信回写和断链侧），免得等到下一次 onTick。
    virtual void takeImmediateActions(QVector<YxFieldWrite>* writes, QVector<int>* closeSides);

    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    LinkState linkState() const;
    SessionError lastError() const;
    const TimeoutConfig& timeoutConfig() const;
    void setTimeoutConfig(const TimeoutConfig& config);
    const ProtocolName& protocolName() const;
    void setProtocolName(const ProtocolName& name);
    const CommPortLink& commPort() const;
    void setCommPort(const CommPortLink& port);
    int sendAttempts() const;

    // 绑定已有端口的 A/B 和已有卡、通道遥信。不新建规约。
    void setDualNet(const DualNetBinding& binding);
    // 串口双侧（A、B 两个串口）：两侧没有网址，可用性由传输决定。等同 setDualNet，但两侧按串口处理。
    void setSerialDualNet(const DualNetBinding& binding);
    const DualNetPath& dualNet() const;
    DualNetPath& dualNet();
    QVector<int> transmitSides() const;
    // 多从站共总线模式：单从站超时时由上层通道隔离该从站，不立即触发整口双网切换。
    void setMultiSlaveBus(bool multi);
    bool multiSlaveBus() const;
    // 多从站单机超时隔离后复位超时状态，让会话继续轮询同总线上的其余健康从站。
    void clearSlaveTimeout();

    virtual SessionTick notePathDown(int netSide, qint64 nowMs);
    virtual SessionTick notePathUp(int netSide, qint64 nowMs);

protected:
    enum WaitPoll {
        WaitNone = 0,
        WaitHold = 1,
        WaitResend = 2,
        WaitExhausted = 3
    };

    explicit Session(const ProtocolName& name);

    void setLinkState(LinkState state);
    void setLastError(SessionError error);
    void armRetransmit(const QByteArray& frame, qint64 nowMs);
    void clearRetransmit();
    WaitPoll pollOutstanding(qint64 nowMs, QByteArray* frame);
    SessionTick tickRetransmit(qint64 nowMs);
    const QByteArray& outstandingFrame() const;
    // 最近一次发出（首发或重发）在等应答的请求的时刻；没有在等时为 0。
    qint64 lastSendMs() const;
    bool transportReady() const;
    bool acceptSide(int netSide) const;
    DualNetPath& dualNetPath();
    void appendTransmit(SessionTick* tick, const QByteArray& frame) const;
    bool recoverFromTimeout(const QByteArray& frame, qint64 nowMs, SessionTick* tick);

    bool portIsOpen() const
    {
        return commPortOpen(m_port);
    }
    bool serialReady() const
    {
        return portIsOpen() && serialLinkUsable(m_port.serial);
    }
    bool netReady() const
    {
        return portIsOpen() && netLinkUsable(m_port.net);
    }
    bool canReady() const
    {
        return portIsOpen() && canLinkUsable(m_port.can);
    }

private:
    ProtocolName m_name;
    CommPortLink m_port;
    TimeoutConfig m_timeout;
    LinkState m_state;
    SessionError m_lastError;
    QByteArray m_outstanding;
    qint64 m_sentAtMs;
    int m_attempts;
    bool m_waiting;
    bool m_multiSlaveBus;
    bool m_dualBound;
    DualNetBinding m_dualBinding;
    DualNetPath m_dual;
};

}  // namespace protocol
}  // namespace arp

#endif
