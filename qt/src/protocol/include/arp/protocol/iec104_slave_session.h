#ifndef ARP_PROTOCOL_IEC104_SLAVE_SESSION_H
#define ARP_PROTOCOL_IEC104_SLAVE_SESSION_H

#include "arp/protocol/iec104_session.h"

#include <QtCore/QDateTime>
#include <QtCore/QVector>

namespace arp {
namespace protocol {

// 子站要上送的一个点。kind 决定编码：单点用 M_SP_NA_1，归一化用 M_ME_NA_1，短浮点用 M_ME_NC_1。
enum Iec104PointKind {
    Iec104PointSingle = 0,
    Iec104PointNormalized = 1,
    Iec104PointShortFloat = 2,
    Iec104PointIntegrated = 3
};

struct Iec104SlavePoint {
    quint32 pointId;
    Iec104PointKind kind;
    bool on;           // 单点：合为 true
    qint16 normalized; // 归一化值
    float shortFloat;  // 短浮点值
    qint32 counter;    // 累计量
    bool invalid;      // 品质无效

    Iec104SlavePoint();
};

// 主站发来的一条命令，子站不执行，交给上层。select 为 true 表示选择，否则为执行。
struct Iec104SlaveCommand {
    int typeId;              // C_SC_NA_1、C_DC_NA_1 或 C_CS_NA_1
    quint32 pointId;
    quint8 infoByte;         // SCO、DCO、RCO、QOS 或 QCC
    QDateTime absoluteTime;  // 对时命令的时间
    bool select;             // S/E 位为 1 表示选择
    bool on;                 // 合（单点 SCS 为 1，双点 DCS 为 2）
    qint16 integerValue;     // 归一化或标度化遥设
    bool hasInteger;
    float realValue;         // 短浮点遥设
    bool hasReal;

    Iec104SlaveCommand();
};

enum Iec104SlaveEventKind {
    Iec104EventNone = 0,
    Iec104EventGi = 1,
    Iec104EventCommand = 2,
    Iec104EventTimeSync = 3
};

// 子站从主站收到、需要上层处理的一件事。
struct Iec104SlaveEvent {
    Iec104SlaveEventKind kind;
    quint8 qoi;              // 总召唤的询问标识，kind 为 Iec104EventGi 时有效
    Iec104SlaveCommand command;  // 命令或对时，kind 为 Iec104EventCommand 或 Iec104EventTimeSync 时有效

    Iec104SlaveEvent();
};

// 生产用的 IEC 60870-5-104 子站会话（服务端）。编解码用 Iec104Session；本类管 STARTDT、STOPDT、TESTFR 的应答，
// 把总召唤和命令变成事件交给上层，并提供总召唤应答、变化上送、命令确认等出站编码。不碰套接字。
// 上层按 takeEvent 取事件，按事件用下面的出站函数应答；出站帧由调用方写到连接上。
class Iec104SlaveSession {
public:
    Iec104SlaveSession(const ProtocolName& name, const CommPortLink& port, quint16 commonAddress);
    ~Iec104SlaveSession();

    // 收到主站的字节。STARTDT、STOPDT、TESTFR 的应答和会话的待发帧追加到 out；总召唤和命令入事件队列。
    SessionError feed(const QByteArray& bytes, qint64 nowMs, int netSide, QVector<QByteArray>* out);
    bool takeEvent(Iec104SlaveEvent* out);

    // 总召唤的应答：确认（COT 7）、points 全部（COT 20）、结束（COT 10）。
    SessionError answerGeneralInterrogation(quint8 qoi, const QVector<Iec104SlavePoint>& points, qint64 nowMs,
                                            QVector<QByteArray>* out);
    // 变化上送，COT 3。
    SessionError sendChange(const Iec104SlavePoint& point, qint64 nowMs, QVector<QByteArray>* out);
    // 带时标的单点变位（SOE），COT 3。
    SessionError sendSinglePointTime(quint32 pointId, bool on, const QDateTime& time, qint64 nowMs,
                                     QVector<QByteArray>* out);
    // 命令的确认（positive）或否定确认，对单点、双点命令和对时都适用。
    SessionError confirmCommand(const Iec104SlaveCommand& command, bool positive, qint64 nowMs,
                                QVector<QByteArray>* out);
    // 命令的激活终止（COT 10）：设备执行完后用。positive 为 false 时是否定。
    SessionError terminateCommand(const Iec104SlaveCommand& command, bool positive, qint64 nowMs,
                                  QVector<QByteArray>* out);

    bool started() const;

private:
    SessionError encodePoint(const Iec104SlavePoint& point, quint8 cot, qint64 nowMs, QByteArray* out);
    SessionError commandReply(const Iec104SlaveCommand& command, quint8 cot, qint64 nowMs, QVector<QByteArray>* out);
    void resetSession();
    void appendOutgoing(QVector<QByteArray>* out);

    ProtocolName m_name;
    CommPortLink m_port;
    quint16 m_commonAddress;
    Iec104Session* m_session;
    bool m_started;
    QVector<Iec104SlaveEvent> m_events;

    Iec104SlaveSession(const Iec104SlaveSession&);
    Iec104SlaveSession& operator=(const Iec104SlaveSession&);
};

}  // namespace protocol
}  // namespace arp

#endif
