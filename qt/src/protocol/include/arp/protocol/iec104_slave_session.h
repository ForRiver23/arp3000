#ifndef ARP_PROTOCOL_IEC104_SLAVE_SESSION_H
#define ARP_PROTOCOL_IEC104_SLAVE_SESSION_H

#include "arp/protocol/export.h"

#include "arp/protocol/iec104_session.h"

#include <QtCore/QDateTime>
#include <QtCore/QVector>

#include <deque>

namespace arp {
namespace protocol {

// 子站要上送的一个点。kind 决定类型标识；
// hasTime 为真时用对应的带 CP56Time2a 的类型（SOE、带时标的变化）。
enum Iec104PointKind {
    Iec104PointSingle = 0,      // M_SP_NA_1 / M_SP_TB_1
    Iec104PointNormalized = 1,  // M_ME_NA_1 / M_ME_TD_1
    Iec104PointShortFloat = 2,  // M_ME_NC_1 / M_ME_TF_1
    Iec104PointIntegrated = 3,  // M_IT_NA_1 / M_IT_TB_1
    Iec104PointDouble = 4,      // M_DP_NA_1 / M_DP_TB_1
    Iec104PointScaled = 5       // M_ME_NB_1 / M_ME_TE_1
};

struct ARP_PROTOCOL_EXPORT Iec104SlavePoint {
    quint32 pointId;
    Iec104PointKind kind;
    bool on;             // 单点：合为 true
    quint8 doublePoint;  // 双点 DPI：1 分，2 合，0、3 中间或不定
    qint16 normalized;   // 归一化值
    qint16 scaled;       // 标度化值
    float shortFloat;    // 短浮点值
    qint32 counter;      // 累计量
    bool invalid;        // 品质无效（IV）
    // 其余品质位，原样并入 SIQ/DIQ/QDS：BL 0x10、SB 0x20、NT 0x40，QDS 另有 OV 0x01。
    quint8 quality;
    bool hasTime;  // 带时标上送
    QDateTime time;

    Iec104SlavePoint();
};

// 主站发来的一条命令，子站不执行，交给上层。
struct ARP_PROTOCOL_EXPORT Iec104SlaveCommand {
    // C_SC_NA_1、C_DC_NA_1、C_RC_NA_1、C_SE_NA_1..C_SE_NC_1、带时标的命令、C_CS_NA_1 等。
    int typeId;
    quint32 pointId;
    quint8 infoByte;         // SCO、DCO、RCO、QOS 或 QCC
    QDateTime absoluteTime;  // 对时命令的时间，或带时标命令的时标
    bool select;             // S/E 位为 1 表示选择
    bool on;                 // 合（单点 SCS 为 1，双点 DCS 为 2）
    qint16 integerValue;     // 归一化或标度化遥设
    bool hasInteger;
    float realValue;         // 短浮点遥设
    bool hasReal;
    bool deactivate;         // 传送原因为 8（撤销），回复用 9（撤销确认）
    quint8 originator;       // 主站报文的源发站地址（OA）
    bool hasTime;            // 带时标命令的 CP56Time2a 是否合法
    bool timeInvalid;        // 带时标命令的 CP56Time2a 是否置了 IV 或字段非法
    QByteArray asdu;         // 收到的原始 ASDU，确认和否定都按它镜像回送，只改传送原因

    Iec104SlaveCommand();
};

enum Iec104SlaveEventKind {
    Iec104EventNone = 0,
    Iec104EventGi = 1,
    Iec104EventCommand = 2,
    Iec104EventTimeSync = 3,
    Iec104EventCounterInterrogation = 4,
    Iec104EventRead = 5
};

// 子站从主站收到、需要上层处理的一件事。
struct ARP_PROTOCOL_EXPORT Iec104SlaveEvent {
    Iec104SlaveEventKind kind;
    quint8 qoi;  // 总召唤的询问标识（20 站召唤，21..36 组召唤），kind 为 Iec104EventGi 时有效
    Iec104SlaveCommand command;  // 命令、对时、计数量召唤（infoByte 为 QCC）、读命令时有效

    Iec104SlaveEvent();
};

// 生产用的 IEC 60870-5-104 子站会话（被控站，服务端一个连接一个会话）。不碰套接字。
//   - 链路层由 Iec104Session 按被控站角色处理：STARTDT、STOPDT、TESTFR 的应答，t1/t2/t3，k/w；
//     STARTDT 不复位序号（序号只随新连接从 0 开始）；
//   - 上送的 ASDU 进发送队列，k 窗口满或未启动时排队，收到确认后接着发，不丢；
//   - 总召唤、计数量召唤、对时、读命令、遥控和遥设变成事件交给上层；公共地址不对回 COT 46、
//     类型不认识回 COT 44、传送原因不对回 COT 45，都是镜像原 ASDU、置 P/N 位；
//   - 总召唤应答按类型分组、地址连续的用 SQ=1 压缩，其余合成多信息体的 SQ=0 ASDU。
// 每个出站函数先清空 out，再放进这次应发出的全部帧（含会话排队的 S、U 帧）；调用方按序写到连接上。
// onTick 要按几十毫秒的间隔调用；返回 SessionRetryExceeded 或 SessionUnexpected 时连接必须关闭。
class ARP_PROTOCOL_EXPORT Iec104SlaveSession {
public:
    Iec104SlaveSession(const ProtocolName& name, const CommPortLink& port, quint16 commonAddress);
    ~Iec104SlaveSession();

    Iec104SlaveSession(const Iec104SlaveSession&) = delete;
    Iec104SlaveSession& operator=(const Iec104SlaveSession&) = delete;

    void setTimeoutConfig(const TimeoutConfig& config);
    SessionError setWindow(int k, int w);
    void setTimeSpec(Qt::TimeSpec timeSpec);
    // 正向隔离的发送方设为 Iec104SendOnly：只发，连上即算启动，不等确认（见 Iec104Direction）。
    void setDirection(Iec104Direction direction);

    // 收到主站的字节。应答帧追加到 out；需要上层处理的进事件队列。
    SessionError feed(const QByteArray& bytes, qint64 nowMs, int netSide, QVector<QByteArray>* out);
    bool takeEvent(Iec104SlaveEvent* out);
    // t1/t2/t3 与排队上送。返回 SessionOk，或连接必须关闭时的原因。
    SessionError onTick(qint64 nowMs, QVector<QByteArray>* out);

    // 总召唤的应答：确认（COT 7）、points 全部（站召唤 COT 20，组召唤 COT 21..36）、
    // 结束（COT 10）。originator 填对应主站请求的源发站地址（缺省 0）。
    SessionError answerGeneralInterrogation(quint8 qoi, const QVector<Iec104SlavePoint>& points, qint64 nowMs,
                                            QVector<QByteArray>* out, quint8 originator = 0);
    // 计数量召唤的应答：确认、counters（COT 37..41）、结束。
    SessionError answerCounterInterrogation(quint8 qcc, const QVector<Iec104SlavePoint>& counters,
                                            qint64 nowMs, QVector<QByteArray>* out,
                                            quint8 originator = 0);
    // 读命令的应答：该点的当前值，COT 5。
    SessionError answerRead(const Iec104SlavePoint& point, qint64 nowMs, QVector<QByteArray>* out,
                            quint8 originator = 0);
    // 变化上送，COT 3。hasTime 的点用带时标的类型。
    SessionError sendChange(const Iec104SlavePoint& point, qint64 nowMs, QVector<QByteArray>* out);
    // 一批变化合并上送（同类型合成多信息体 ASDU），COT 3。
    SessionError sendChanges(const QVector<Iec104SlavePoint>& points, qint64 nowMs,
                             QVector<QByteArray>* out);
    // 多主站扇出优化：先按一次公共地址与时基把变化打包为 COT 3 ASDU，再直接喂给各路已启动会话，避免 N 路重复排序编码。
    static void packChanges(const QVector<Iec104SlavePoint>& points, quint16 commonAddress,
                            Qt::TimeSpec timeSpec, qint64 nowMs, QVector<QByteArray>* asdus);
    SessionError sendPrepackedAsdus(const QVector<QByteArray>& asdus, qint64 nowMs,
                                    QVector<QByteArray>* out);
    // 带时标的单点变位（SOE），COT 3。
    SessionError sendSinglePointTime(quint32 pointId, bool on, const QDateTime& time, qint64 nowMs,
                                     QVector<QByteArray>* out);
    // 命令的确认或否定：激活回 COT 7，撤销回 COT 9；对时、计数量召唤也用它。
    SessionError confirmCommand(const Iec104SlaveCommand& command, bool positive, qint64 nowMs,
                                QVector<QByteArray>* out);
    // 命令的激活终止（COT 10）：设备执行完后用。positive 为 false 时是否定。
    SessionError terminateCommand(const Iec104SlaveCommand& command, bool positive, qint64 nowMs,
                                  QVector<QByteArray>* out);
    // 以指定传送原因否定一条命令，如 COT 47（信息体地址不认识）。
    SessionError rejectCommand(const Iec104SlaveCommand& command, quint8 cause, qint64 nowMs,
                               QVector<QByteArray>* out);

    bool started() const;
    // 连接已判断开（t1 超时、序号错），上层应关闭连接。
    bool connectionLost() const;
    int queuedCount() const;
    int highPriorityQueuedCount() const;
    int lowPriorityQueuedCount() const;
    const Iec104Session& session() const;

private:
    // 大点数总召/电度召唤的分批流式推送状态：按低优先级队列水位逐步灌入并确保末帧 COT 10 激活终止不丢。
    struct PendingStream {
        int typeId;
        QVector<QByteArray> asdus;
        int nextIndex;

        PendingStream() : typeId(0), asdus(), nextIndex(0) {}
    };

    void handleInformation(const Iec104Apdu& apdu, qint64 nowMs);
    SessionError mirror(const QByteArray& asdu, quint8 cause, bool negative, qint64 nowMs);
    SessionError queuePoints(const QVector<Iec104SlavePoint>& points, quint8 cot, qint64 nowMs,
                             quint8 originator = 0, bool highPriority = false);
    SessionError queueActivation(int typeId, quint8 qualifier, quint8 cot, qint64 nowMs,
                                 quint8 originator = 0, bool highPriority = false);
    SessionError commandReply(const Iec104SlaveCommand& command, quint8 cot, qint64 nowMs,
                              QVector<QByteArray>* out);
    void enqueueStream(int typeId, const QVector<QByteArray>& asdus, qint64 nowMs);
    void cancelStreamsOfType(int typeId);
    void drainStreams(qint64 nowMs);
    int pendingStreamCount() const;
    void appendOutgoing(QVector<QByteArray>* out);

    quint16 m_commonAddress;
    Iec104Session m_session;
    QVector<Iec104SlaveEvent> m_events;
    std::deque<PendingStream> m_streams;
};

}  // namespace protocol
}  // namespace arp

#endif
