#ifndef ARP_PROTOCOL_IEC104_SESSION_H
#define ARP_PROTOCOL_IEC104_SESSION_H

#include "arp/protocol/export.h"

#include "arp/protocol/cp56time.h"
#include "arp/protocol/iec104_asdu.h"
#include "arp/protocol/session.h"

#include <deque>

namespace arp {
namespace protocol {

enum Iec104Format {
    Iec104FormatI = 0,
    Iec104FormatS = 1,
    Iec104FormatU = 2
};

enum Iec104UControl {
    Iec104StartDtAct = 0x07,
    Iec104StartDtCon = 0x0B,
    Iec104StopDtAct = 0x13,
    Iec104StopDtCon = 0x23,
    Iec104TestFrAct = 0x43,
    Iec104TestFrCon = 0x83
};

// 收到的一个 APDU。I 帧的 objects 是 ASDU 里按 VSQ 数目与 SQ 位取出的全部信息体；
// pointId、infoByte 等单值字段是第一个信息体的拷贝，给只关心单个信息体的调用方用。
// error 只说明本帧的内容能不能用：序号已经按 APCI 记账，ASDU 解不开不影响后续帧。
// 链路方向。单向用于经电力专用正向隔离装置的链路（见 front/README.md）：发送方只发 I 帧，不发也不等
// STARTDT、S 帧、TESTFR，不用 k、t1、t2、t3；接收方只收，不检查 N(S)，从不发帧，
// 一段时间收不到帧只把链路状态置回 LinkStateDown（通信中断），不断开连接。
enum Iec104Direction { Iec104Duplex = 0, Iec104SendOnly = 1, Iec104ReceiveOnly = 2 };

struct ARP_PROTOCOL_EXPORT Iec104Apdu {
    SessionError error;
    Iec104Format format;
    int sendSeq;
    int recvSeq;
    quint8 uControl;
    int typeId;
    quint8 vsq;
    quint8 cot;
    quint8 originator;
    bool negativeConfirm;
    bool testBit;
    quint16 commonAddress;
    quint32 pointId;
    PointRole role;
    quint8 infoByte;
    bool hasInfoByte;
    qint16 integerValue;
    bool hasInteger;
    float realValue;
    bool hasReal;
    qint32 counterValue;
    bool hasCounter;
    bool hasTime;
    bool timeInvalid;
    QDateTime absoluteTime;
    QByteArray asdu;
    bool sequence;    // VSQ 的 SQ 位
    int objectCount;  // VSQ 的数目
    bool knownType;   // 类型标识本模块认识（objects 才有内容）
    QVector<Iec104Object> objects;

    Iec104Apdu();
};

inline quint8 makeSiq(bool on, bool invalid)
{
    return static_cast<quint8>((on ? 0x01 : 0x00) | (invalid ? 0x80 : 0x00));
}

inline quint8 makeDiq(quint8 dpi, bool invalid)
{
    return static_cast<quint8>((dpi & 0x03) | (invalid ? 0x80 : 0x00));
}

inline quint8 makeQds(bool overflow, bool invalid)
{
    return static_cast<quint8>((overflow ? 0x01 : 0x00) | (invalid ? 0x80 : 0x00));
}

inline quint8 makeSco(bool on, bool select)
{
    return static_cast<quint8>((on ? 0x01 : 0x00) | (select ? 0x80 : 0x00));
}

inline quint8 makeDco(quint8 dcs, bool select)
{
    return static_cast<quint8>((dcs & 0x03) | (select ? 0x80 : 0x00));
}

// IEC 60870-5-104。APCI 启动字符 0x68。公共地址 2 字节，信息体地址 3 字节，传送原因 2 字节。
// 链路规则按 IEC 60870-5-104 第 5 节：
//   - 收到 TESTFR 激活一律回确认（启动与停止状态都回），确认帧进入 pullOutgoing / onTick；
//   - 收到的 I 帧 N(S) 与 V(R) 不符、或 N(R) 不在已发未确认的范围内，属于序号错，按规约关闭连接；
//   - 发出的 I 帧或 U 帧激活在 t1 内没有确认，同样关闭连接，不重发
//     （重发同一 N(S) 对端会判序号错）；
//   - t2 内或收满 w 个 I 帧就回 S 帧；t3 内没收到任何帧就发 TESTFR。
// 关闭连接表现为链路状态 LinkStateTimeout；双网切换方式下改为切到备用侧重新 STARTDT，
// 并在 SessionTick::closeSides 里要求上层断开出故障的一侧（重连后两端序号都从 0 开始）。
// 双网切换方式下备用侧不传数据，只按 t3 发 TESTFR 监视：t1 内没有确认就判备用侧故障
// （回写该侧的通道状态遥信），并要求上层断开重连。双网并行方式（两侧同发）与 104 一条连接
// 一套序号的规则冲突，不支持，由上层按切换方式运行。
class ARP_PROTOCOL_EXPORT Iec104Session : public Session {
public:
    explicit Iec104Session(const ProtocolName& name);

    void setCommonAddress(quint16 address);
    quint16 commonAddress() const;
    // 被控站（子站）角色：收到 STARTDT、STOPDT 激活时自动回确认并切换启动状态。
    // 缺省是控制站（主站）。
    void setControlledStation(bool controlled);
    bool controlledStation() const;
    // CP56Time2a 的时基，缺省 Qt::UTC。国内装置和调度多按北京时间填时标，此时设 Qt::LocalTime。
    void setTimeSpec(Qt::TimeSpec timeSpec);
    Qt::TimeSpec timeSpec() const;
    // 链路方向，缺省双向。设为只发时链路立即算启动。
    void setDirection(Iec104Direction direction);
    Iec104Direction direction() const;
    // 只收方式下多久收不到帧判通信中断，缺省 180 秒。
    void setOneWayTimeoutMs(int ms);
    // 只收方式下 N(S) 不连续的次数（只计数，不断链）。
    int sequenceGaps() const;
    SessionError setWindow(int k, int w);
    int sendWindow() const;
    int recvWindow() const;
    int sendSequence() const;
    int receiveSequence() const;

    SessionError encodeStartDt(qint64 nowMs, QByteArray* out);
    SessionError encodeStopDt(qint64 nowMs, QByteArray* out);
    SessionError encodeTestFr(qint64 nowMs, QByteArray* out);
    SessionError encodeStartDtCon(qint64 nowMs, QByteArray* out);
    SessionError encodeStopDtCon(qint64 nowMs, QByteArray* out);
    SessionError encodeTestFrCon(qint64 nowMs, QByteArray* out);

    SessionError encodeSinglePoint(quint32 pointId, quint8 siq, quint8 cot, qint64 nowMs, QByteArray* out);
    SessionError encodeDoublePoint(quint32 pointId, quint8 diq, quint8 cot, qint64 nowMs, QByteArray* out);
    SessionError encodeNormalized(quint32 pointId, qint16 value, quint8 qds, quint8 cot, qint64 nowMs, QByteArray* out);
    SessionError encodeScaled(quint32 pointId, qint16 value, quint8 qds, quint8 cot, qint64 nowMs, QByteArray* out);
    SessionError encodeShortFloat(quint32 pointId, float value, quint8 qds, quint8 cot, qint64 nowMs, QByteArray* out);
    SessionError encodeIntegratedTotal(quint32 pointId, qint32 value, quint8 sequenceQuality, quint8 cot, qint64 nowMs, QByteArray* out);
    SessionError encodeSinglePointTime(quint32 pointId, quint8 siq, const QDateTime& time, quint8 cot, qint64 nowMs, QByteArray* out);
    SessionError encodeSingleCommand(quint32 pointId, quint8 sco, quint8 cot, qint64 nowMs, QByteArray* out);
    SessionError encodeDoubleCommand(quint32 pointId, quint8 dco, quint8 cot, qint64 nowMs, QByteArray* out);
    SessionError encodeRegulatingStep(quint32 pointId, quint8 rco, quint8 cot, qint64 nowMs, QByteArray* out);
    SessionError encodeNormalizedSetpoint(quint32 pointId, qint16 value, quint8 qos, quint8 cot, qint64 nowMs, QByteArray* out);
    SessionError encodeScaledSetpoint(quint32 pointId, qint16 value, quint8 qos, quint8 cot, qint64 nowMs, QByteArray* out);
    SessionError encodeShortFloatSetpoint(quint32 pointId, float value, quint8 qos, quint8 cot, qint64 nowMs, QByteArray* out);
    SessionError encodeGeneralInterrogation(quint8 qoi, quint8 cot, qint64 nowMs, QByteArray* out);
    SessionError encodeCounterInterrogation(quint8 qcc, quint8 cot, qint64 nowMs, QByteArray* out);
    SessionError encodeTimeSync(const QDateTime& time, quint8 cot, qint64 nowMs, QByteArray* out);
    SessionError encodeReadCommand(quint32 pointId, qint64 nowMs, QByteArray* out);
    // 按类型编一个只含一个信息体的 ASDU 并立即发出（受 k 窗口限制）。
    SessionError encodeObject(int typeId, quint8 cot, const Iec104Object& object, qint64 nowMs,
                              QByteArray* out);
    // 指定目标公共地址（ASDU CA）发送命令、总召、电能召唤与对时（供单端口挂多 COMMADDR 网关/子站）。
    SessionError encodeObjectAt(quint16 commonAddress, int typeId, quint8 cot,
                                const Iec104Object& object, qint64 nowMs, QByteArray* out);
    SessionError encodeGeneralInterrogationAt(quint16 commonAddress, quint8 qoi, quint8 cot,
                                              qint64 nowMs, QByteArray* out);
    SessionError encodeCounterInterrogationAt(quint16 commonAddress, quint8 qcc, quint8 cot,
                                              qint64 nowMs, QByteArray* out);
    SessionError encodeTimeSyncAt(quint16 commonAddress, const QDateTime& time, quint8 cot,
                                  qint64 nowMs, QByteArray* out);

    // 排队发送一个已经组好的 ASDU（低优先级：总召/电度数据、激活终止、自发变化）：
    // 链路启动且 k 窗口有空位时按序发出，否则留在低优先级队列里，
    // 收到确认或 STARTDT 后由 feed / onTick 接着发（帧进入 pullOutgoing / onTick）。
    // 队列满返回 SessionBusy。
    SessionError queueAsdu(const QByteArray& asdu, qint64 nowMs);
    // 排队发送高优先级 ASDU（遥控确认/终止/否定、异常镜像、单点读应答、召唤激活确认）：
    // k 窗口空出时严格优先于低优先级队列发出，且拥有独立配额，不被遥测/遥信风暴挤占。
    SessionError queueHighPriorityAsdu(const QByteArray& asdu, qint64 nowMs);
    // 尝试将排队中的 ASDU 按高优先于低顺序填入当前可用的 k 窗口空位。
    void flushQueued(qint64 nowMs);
    // 按传送原因区间清理低优先级队列中尚未发出的召唤余段（供撤销总召/电能召唤使用）。
    void dropLowHeldByCotRange(quint8 cotFirst, quint8 cotLast);
    // 按类型标识与传送原因精确清理低优先级队列中已排队的激活终止等帧。
    void dropLowHeldByTypeAndCot(quint8 typeId, quint8 cot);
    int queuedAsduCount() const;
    int highPriorityQueuedCount() const;
    int lowPriorityQueuedCount() const;
    // 已发出、还没被对端确认的 I 帧数。
    int unackedCount() const;

    SessionError feed(const QByteArray& bytes, qint64 nowMs, int netSide = NetSideNone);
    bool takeApdu(Iec104Apdu* out);
    QVector<QByteArray> pullOutgoing();
    // 取走排队帧并带上网侧（双网时每帧走哪一侧），与 SessionTick 的 netSides 对齐。
    void takeOutgoing(QVector<QByteArray>* frames, QVector<int>* sides);
    SessionTick onTick(qint64 nowMs) override;
    SessionTick notePathDown(int netSide, qint64 nowMs) override;
    bool hasOutstanding() const override;
    void takeImmediateActions(QVector<YxFieldWrite>* writes, QVector<int>* closeSides) override;

private:
    struct PendingI {
        int ns;
        QByteArray asdu;
        qint64 sentAtMs;
        int attempts;
    };

    SessionError encodeU(quint8 control, bool activation, qint64 nowMs, QByteArray* out);
    SessionError encodeInformation(const QByteArray& asdu, qint64 nowMs, QByteArray* out);
    SessionError enqueueAsdu(const QByteArray& asdu, bool highPriority, qint64 nowMs);
    void touch(qint64 nowMs);
    void queueS(qint64 nowMs);
    bool ackValid(int recvSeq) const;
    void ackThrough(int recvSeq);
    void parseApdu(const quint8* frame, int size, qint64 nowMs);
    void parseI(const quint8* frame, int size, qint64 nowMs, Iec104Apdu* apdu);
    void parseU(quint8 control, qint64 nowMs, Iec104Apdu* apdu);
    void parseOneWayI(const quint8* frame, int size, Iec104Apdu* apdu);
    void decodeAsdu(const quint8* frame, int size, Iec104Apdu* apdu);
    void pushApdu(Iec104Apdu* apdu);
    void queueFrame(const QByteArray& frame);
    void drainOutgoing(QVector<QByteArray>* frames, QVector<int>* sides);
    bool failover(qint64 nowMs, QVector<YxFieldWrite>* writes);
    void failLink(qint64 nowMs, SessionError reason);
    void dropLink(SessionError reason);
    void flushHeld(qint64 nowMs);
    void completeStopDtIfReady();
    bool switchingDual() const;
    void feedStandby(const QByteArray& bytes, qint64 nowMs, int netSide);
    void superviseStandby(qint64 nowMs);
    static SessionError buildU(quint8 control, QByteArray* out);
    static SessionError buildS(int recvSeq, QByteArray* out);
    static SessionError buildI(int sendSeq, int recvSeq, const QByteArray& asdu, QByteArray* out);

    quint16 m_commonAddress;
    bool m_commonSet;
    bool m_controlled;
    bool m_stopDtPending;
    Qt::TimeSpec m_timeSpec;
    Iec104Direction m_direction;
    int m_oneWayTimeoutMs;
    int m_sequenceGaps;
    int m_k;
    int m_w;
    int m_vs;
    int m_vr;
    int m_recvSinceAck;
    bool m_t2Armed;
    qint64 m_t2StartMs;
    bool m_activityKnown;
    qint64 m_lastActivityMs;  // 最近一次收到帧的时间，t3 从这里算
    bool m_uWait;
    quint8 m_uControl;
    QByteArray m_uFrame;
    qint64 m_uSentAtMs;
    int m_uAttempts;
    QVector<PendingI> m_pendingI;
    std::deque<QByteArray> m_highHeldAsdu;  // 高优先级待发 ASDU（控制回执/镜像/读应答/激活确认）
    std::deque<QByteArray> m_lowHeldAsdu;   // 低优先级待发 ASDU（总召数据/激活终止/自发变化）
    QVector<Iec104Apdu> m_apdus;
    int m_apduHead;  // takeApdu 已取到的位置，避免逐个从队首删除
    QVector<QByteArray> m_outgoing;
    QVector<int> m_outgoingSides;
    QVector<YxFieldWrite> m_pendingWrites;  // feed 里发生切网时的回写，下一次 onTick 带出
    QVector<int> m_closeSides;  // 要求上层断开重连的网侧，下一次 onTick 带出
    int m_failCount;  // 链路判故障的次数，feed 用它发现本帧导致了断开或切网
    // 双网切换方式下备用侧的 TESTFR 监视。
    QByteArray m_standbyRx;
    bool m_standbyKnown;
    bool m_standbyWait;
    qint64 m_standbySentMs;
    qint64 m_standbyLastMs;
    QByteArray m_rx;
};

}  // namespace protocol
}  // namespace arp

#endif
