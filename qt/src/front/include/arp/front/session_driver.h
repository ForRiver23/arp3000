#ifndef ARP_FRONT_SESSION_DRIVER_H
#define ARP_FRONT_SESSION_DRIVER_H

#include <QtCore/QObject>
#include <QtCore/QTimer>
#include <QtCore/QVector>

#include "arp/front/export.h"
#include "arp/front/byte_transport.h"
#include "arp/protocol/types.h"

namespace arp {
namespace protocol {
class Session;
}

namespace front {

// 把一个规约会话和一到两条字节传输粘在一起：
//   - 定时调用 Session::onTick，把会话给出的待发帧按网侧写到对应的传输；
//   - 传输收到字节后带着网侧交给会话（feedSession），再写出会话排队的帧；
//   - 某一侧连上或断开时，按双网语义通知会话（notePathUp / notePathDown），并发 sideChanged；
//   - 链路状态变化（含所有侧都断开）发 linkStateChanged。
// 单网只给侧 A。双网时侧 A、侧 B 各一条传输，会话的 DualNetBinding 由调用方在会话上设好。
// 会话与传输都不归驱动所有，由调用方保证它们在驱动存活期间有效。所有调用都在主线程。
//
// 派生类按规约实现 feedSession，并可在 afterFeed 里取走应用层数据（APDU、Modbus 报文）。
class ARP_FRONT_IO_EXPORT SessionDriver : public QObject {
    Q_OBJECT
public:
    static const int kDefaultTickMs = 20;

    SessionDriver(protocol::Session* session, ByteTransport* transportA, ByteTransport* transportB,
                  QObject* parent = nullptr);
    virtual ~SessionDriver();

    void setTickIntervalMs(int ms);
    int tickIntervalMs() const;

    // 打开各侧传输并启动定时 onTick。传输已经打开的侧按已连上处理。
    void start();
    // 停止定时并关闭所有侧的传输。
    void stop();
    bool isRunning() const;

    protocol::Session* session() const;
    // 网侧 A 或 B 的传输。没有配置对应侧时返回空。
    ByteTransport* transport(int netSide) const;
    bool sideOpen(int netSide) const;

    // 当前对外报告的链路状态（protocol::LinkState 的原始值）。没有任何一侧连上时为 LinkStateDown。
    int linkState() const;
    // 多从站共总线整轮全无应答时主动触发主备切网；已成功切往备用侧返回 true，无法切换返回 false。
    bool failoverOnBusTimeout();

signals:
    // 参数是 protocol::LinkState 的原始值。
    void linkStateChanged(int linkState);
    // 参数是 protocol::SessionError 的原始值。SessionOk 和 SessionNeedMore 不报。
    void sessionErrorRaised(int sessionError);
    // 某一侧连上（up 为 true）或断开。
    void sideChanged(int netSide, bool up);
    // 第一侧连上、会话开始运行时发出。
    void transportOpened();
    // 所有侧都断开时发出。
    void transportDisconnected();
    void transportError(int netSide, const QString& text);
    // 双网切换时会话给出的 YC/YX 回写，由调用方写实时库。
    void yxWritesReady(const QVector<arp::protocol::YxFieldWrite>& writes);
    // 报文监视用：写出的一帧（sent 为真）或某一侧收到的一段字节。netSide 为 NetSideA 或
    // NetSideB。收到的字节是传输一次交来的，可能含多帧或半帧。
    void trafficObserved(bool sent, int netSide, const QByteArray& bytes);

protected:
    // 把收到的字节交给具体会话。netSide 是字节来自的网侧。
    virtual protocol::SessionError feedSession(const QByteArray& bytes, qint64 nowMs,
                                               int netSide) = 0;
    // 取走会话内部排队、还没发出的帧和它们的网侧。默认没有。
    virtual void takeQueued(QVector<QByteArray>* frames, QVector<int>* sides);
    // 每次 feedSession 之后调用。默认什么也不做。
    virtual void afterFeed();
    // 会话开始运行时调用，派生类可在这里启动规约（例如 IEC 104 发 STARTDT）。
    virtual void onOpened();

    // 写一帧到指定网侧。NetSideNone 写到侧 A。返回是否写出。
    bool writeFrame(const QByteArray& frame, int netSide);
    bool writeFrames(const QVector<QByteArray>& frames, const QVector<int>& sides);
    // 动作函数的公共出口：编码出错时报告会话错误并返回 false；双网时写到会话的发送侧。
    bool writeEncoded(protocol::SessionError error, const QByteArray& frame);
    void flushQueued();
    void reportSessionError(protocol::SessionError error);
    qint64 nowMs() const;
    bool dualEnabled() const;

private slots:
    void onTick();

private:
    void onBytes(int netSide, const QByteArray& bytes);
    void handleSideOpened(int netSide);
    void handleSideClosed(int netSide);
    void writeTick(const protocol::SessionTick& tick);
    bool anySideOpen() const;
    int effectiveState() const;
    void checkLinkState();

    protocol::Session* m_session;
    ByteTransport* m_transports[2];
    bool m_sideOpen[2];
    QTimer m_tickTimer;
    int m_tickMs;
    bool m_running;
    bool m_stopping;
    bool m_started;
    int m_lastState;
};

}  // namespace front
}  // namespace arp

#endif
