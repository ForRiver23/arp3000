#ifndef ARP_FRONT_SESSION_DRIVER_H
#define ARP_FRONT_SESSION_DRIVER_H

#include "arp/front/byte_transport.h"
#include "arp/protocol/types.h"

#include <QtCore/QObject>
#include <QtCore/QTimer>
#include <QtCore/QVector>

namespace arp {
namespace protocol {
class Session;
}

namespace front {

// 把一个规约会话和一个字节传输粘在一起：
//   - 定时调用 Session::onTick，把会话给出的待发帧写到传输；
//   - 传输收到字节后交给会话（feedSession），再写出会话排队的帧；
//   - 链路状态变化（含传输断开）发 linkStateChanged。
// 会话与传输都不归驱动所有，由调用方保证它们在驱动存活期间有效。
// 所有调用都在同一线程（主线程）里进行。
//
// 派生类按规约实现 feedSession，并可在 afterFeed 里取走应用层数据（APDU、Modbus 报文）。
// 目前只支持一条传输：会话给出的网侧（NetSide）被忽略，双网需要每侧一条传输，待 L1-2 接入。
class SessionDriver : public QObject {
    Q_OBJECT
public:
    static const int kDefaultTickMs = 20;

    SessionDriver(protocol::Session* session, ByteTransport* transport, QObject* parent = nullptr);
    virtual ~SessionDriver();

    void setTickIntervalMs(int ms);
    int tickIntervalMs() const;

    // 打开传输并启动定时 onTick。传输同步打开时，opened 相关回调在 start 内同步发生。
    void start();
    // 停止定时并关闭传输。
    void stop();
    bool isRunning() const;

    protocol::Session* session() const;
    ByteTransport* transport() const;

    // 当前对外报告的链路状态（protocol::LinkState 的原始值）。传输未连上时为 LinkStateDown。
    int linkState() const;

signals:
    // 参数是 protocol::LinkState 的原始值。
    void linkStateChanged(int linkState);
    // 参数是 protocol::SessionError 的原始值。SessionOk 和 SessionNeedMore 不报。
    void sessionErrorRaised(int sessionError);
    void transportOpened();
    void transportDisconnected();
    void transportError(const QString& text);
    // 双网切换时会话给出的 YC/YX 回写。单传输时不会出现。
    void yxWritesReady(const QVector<arp::protocol::YxFieldWrite>& writes);

protected:
    // 把收到的字节交给具体会话。
    virtual protocol::SessionError feedSession(const QByteArray& bytes, qint64 nowMs) = 0;
    // 取走会话内部排队、还没发出的帧。默认没有。
    virtual void takeQueued(QVector<QByteArray>* frames);
    // 每次 feedSession 之后调用。默认什么也不做。
    virtual void afterFeed();
    // 传输刚打开时调用，派生类可在这里启动规约（例如 IEC 104 发 STARTDT）。
    virtual void onOpened();

    // 写一帧到传输。返回是否写出。
    bool writeFrame(const QByteArray& frame);
    // 写一组帧。
    bool writeFrames(const QVector<QByteArray>& frames);
    // 动作函数的公共出口：编码出错时报告会话错误并返回 false，否则把帧写出去。
    bool writeEncoded(protocol::SessionError error, const QByteArray& frame);
    // 把会话排队的帧写出去。
    void flushQueued();
    // 报告一个会话错误（SessionOk 与 SessionNeedMore 不报）。
    void reportSessionError(protocol::SessionError error);
    qint64 nowMs() const;

private slots:
    void onTick();
    void onBytes(const QByteArray& bytes);
    void onTransportOpened();
    void onTransportDisconnected();
    void onTransportError(const QString& text);

private:
    int effectiveState() const;
    void checkLinkState();

    protocol::Session* m_session;
    ByteTransport* m_transport;
    QTimer m_tickTimer;
    int m_tickMs;
    bool m_running;
    bool m_transportUp;
    int m_lastState;
};

}  // namespace front
}  // namespace arp

#endif
