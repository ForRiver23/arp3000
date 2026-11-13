#ifndef ARP_PROTOCOL_IEC104_SESSION_H
#define ARP_PROTOCOL_IEC104_SESSION_H

#include "arp/protocol/cp56time.h"
#include "arp/protocol/session.h"

namespace arp {
namespace protocol {

enum Iec104Format {
    Iec104FormatI = 0,
    Iec104FormatS = 1,
    Iec104FormatU = 2
};

enum Iec104Type {
    M_SP_NA_1 = 1,    // 单点，信息体地址 = RTDIGITAL.POINTID
    M_DP_NA_1 = 3,    // 双点，信息体地址 = RTDIGITAL.POINTID
    M_ME_NA_1 = 9,    // 归一化，信息体地址 = RTANALOG.POINTID 或 RTPOWER.POINTID
    M_ME_NB_1 = 11,   // 标度化
    M_ME_NC_1 = 13,   // 短浮点
    M_IT_NA_1 = 15,   // 累计量，信息体地址 = RTPOWER.POINTID
    M_SP_TB_1 = 30,   // 带时标单点
    C_SC_NA_1 = 45,   // 单命令，信息体地址 = RTCONTROL 的 CLOSE/TRIP/STOP POINTID
    C_DC_NA_1 = 46,   // 双命令
    C_RC_NA_1 = 47,   // 升降命令
    C_SE_NA_1 = 48,   // 归一化遥设，信息体地址 = ARPSET.POINTID
    C_SE_NB_1 = 49,   // 标度化遥设
    C_SE_NC_1 = 50,   // 短浮点遥设
    C_IC_NA_1 = 100,  // 总召唤
    C_CI_NA_1 = 101,  // 计数量召唤
    C_CS_NA_1 = 103   // 对时
};

enum Iec104UControl {
    Iec104StartDtAct = 0x07,
    Iec104StartDtCon = 0x0B,
    Iec104StopDtAct = 0x13,
    Iec104StopDtCon = 0x23,
    Iec104TestFrAct = 0x43,
    Iec104TestFrCon = 0x83
};

struct Iec104Apdu {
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
    QDateTime absoluteTime;
    QByteArray asdu;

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
// 收到 TESTFR 激活且链路已启动时，确认帧进入 pullOutgoing / onTick。
class Iec104Session : public Session {
public:
    explicit Iec104Session(const ProtocolName& name);

    void setCommonAddress(quint16 address);
    quint16 commonAddress() const;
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

    SessionError feed(const QByteArray& bytes, qint64 nowMs, int netSide = NetSideNone);
    bool takeApdu(Iec104Apdu* out);
    QVector<QByteArray> pullOutgoing();
    // 取走排队帧并带上网侧（双网时每帧走哪一侧），与 SessionTick 的 netSides 对齐。
    void takeOutgoing(QVector<QByteArray>* frames, QVector<int>* sides);
    SessionTick onTick(qint64 nowMs) override;
    SessionTick notePathDown(int netSide, qint64 nowMs) override;
    bool hasOutstanding() const override;

private:
    struct PendingI {
        int ns;
        QByteArray asdu;
        qint64 sentAtMs;
        int attempts;
    };

    SessionError encodeU(quint8 control, bool activation, qint64 nowMs, QByteArray* out);
    SessionError encodeInformation(const QByteArray& asdu, qint64 nowMs, QByteArray* out);
    SessionError checkPoint(quint32 pointId) const;
    void touch(qint64 nowMs);
    void queueS(qint64 nowMs);
    void ackThrough(int recvSeq);
    void parseApdu(const QByteArray& frame, qint64 nowMs);
    void queueFrame(const QByteArray& frame);
    void drainOutgoing(QVector<QByteArray>* frames, QVector<int>* sides);
    bool failover(qint64 nowMs, QVector<YxFieldWrite>* writes);
    void flushHeld(qint64 nowMs);
    static SessionError buildU(quint8 control, QByteArray* out);
    static SessionError buildS(int recvSeq, QByteArray* out);
    static SessionError buildI(int sendSeq, int recvSeq, const QByteArray& asdu, QByteArray* out);

    quint16 m_commonAddress;
    bool m_commonSet;
    int m_k;
    int m_w;
    int m_vs;
    int m_vr;
    int m_recvSinceAck;
    bool m_t2Armed;
    qint64 m_t2StartMs;
    bool m_activityKnown;
    qint64 m_lastActivityMs;
    bool m_uWait;
    quint8 m_uControl;
    QByteArray m_uFrame;
    qint64 m_uSentAtMs;
    int m_uAttempts;
    QVector<PendingI> m_pendingI;
    QVector<QByteArray> m_heldAsdu;
    QVector<Iec104Apdu> m_apdus;
    QVector<QByteArray> m_outgoing;
    QVector<int> m_outgoingSides;
    QByteArray m_rx;
};

}  // namespace protocol
}  // namespace arp

#endif
