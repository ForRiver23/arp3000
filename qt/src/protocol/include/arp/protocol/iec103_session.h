#ifndef ARP_PROTOCOL_IEC103_SESSION_H
#define ARP_PROTOCOL_IEC103_SESSION_H

#include "arp/protocol/export.h"

#include "arp/protocol/cp56time.h"
#include "arp/protocol/session.h"

namespace arp {
namespace protocol {

enum Iec103FrameKind {
    Iec103FrameNone = 0,
    Iec103FrameSingle = 1,
    Iec103FrameFixed = 2,
    Iec103FrameVariable = 3
};

enum Iec103Type {
    Iec103TimeTagged = 1,             // 遥信，FUN/INF = RTDIGITAL.FUN / INF
    Iec103TimeTaggedRelative = 2,     // 保护事件，FUN/INF = RTDIGITAL.FUN / INF
    Iec103MeasurandI = 3,             // 被测值 I，FUN/INF = RTANALOG.FUN / INF
    Iec103MeasurandRelative = 4,      // 带相对时间的被测值
    Iec103TimeSync = 6,               // 对时
    Iec103GeneralInterrogation = 7,   // 总召唤
    Iec103InterrogationEnd = 8,
    Iec103Measurand = 9,              // 被测值 II，FUN/INF = RTANALOG.FUN / INF
    Iec103GeneralCommand = 20         // 一般命令，FUN/INF = RTCONTROL 的 CLOSE/TRIP/STOP
};

// 主站功能码。非平衡链路，控制域 bit7 保持 0。
enum Iec103PrimaryFc {
    Iec103FcReset = 0,
    Iec103FcResetUser = 1,
    Iec103FcUserData = 3,
    Iec103FcUserDataNoReply = 4,
    Iec103FcRequestLinkStatus = 9,
    Iec103FcClass1 = 10,  // 分类数据：一级用户数据
    Iec103FcClass2 = 11   // 分类数据：二级用户数据
};

// 子站功能码。控制域 bit7 为 0。
enum Iec103SecondaryFc {
    Iec103SecAck = 0,
    Iec103SecNack = 1,
    Iec103SecUserData = 8,
    Iec103SecNoData = 9,
    Iec103SecLinkStatus = 11
};

// 一个被测值 MEA：value 是 13 位有符号码值（-4096..4095，满码对应额定值的 1.2 或 2.4 倍），
// overflow 是 OV 位，error 是 ER 位（值无效）。
struct Iec103MeasurandValue {
    int value;
    bool overflow;
    bool error;

    Iec103MeasurandValue() : value(0), overflow(false), error(false) {}
};

struct ARP_PROTOCOL_EXPORT Iec103Frame {
    SessionError error;
    Iec103FrameKind kind;
    quint8 control;
    quint8 linkAddress;
    bool prm;
    bool fcbOrAcd;
    bool fcvOrDfc;
    quint8 functionCode;
    QByteArray asdu;
    int typeId;
    quint8 vsq;
    quint8 cot;
    quint8 commonAddress;
    int fun;
    int inf;
    PointRole role;
    int dpi;
    int scn;
    int measurand;
    // 类型 4（ASDU 4）短路位置 SCL，IEEE-754 32 位短浮点；measurand 同步给出取整值以便兼容旧读取。
    float shortCircuitLocation;
    bool measurandValid;
    bool measurandOverflow;
    bool measurandError;
    // 类型 3、9 的全部被测值（个数取 VSQ），第 i 个对应 INF + i；上面三个字段是第一个。
    QVector<Iec103MeasurandValue> measurands;
    quint16 relativeTime;
    quint16 faultNumber;
    quint8 sinOrRii;
    bool hasCp32;
    bool hasCp56;
    int hour;
    int minute;
    int millisecond;
    bool timeInvalid;
    QDateTime absoluteTime;

    Iec103Frame();
};

// IEC 60870-5-103 串口会话。FT1.2 固定帧和可变帧，链路地址 1 字节，算术和校验。
class ARP_PROTOCOL_EXPORT Iec103Session : public Session {
public:
    explicit Iec103Session(const ProtocolName& name);

    void setLinkAddress(quint8 address);
    void setCommonAddress(quint8 address);
    quint8 linkAddress() const;
    quint8 commonAddress() const;
    // 多装置 RS485 总线轮询时供通道层保存/切换各装置独立的帧计数位 FCB。
    void setFcb(bool fcb);
    bool fcb() const;
    // CP56/CP32 的时基，缺省 Qt::UTC；国内保护装置多按北京时间填时标，可设 Qt::LocalTime。
    void setTimeSpec(Qt::TimeSpec timeSpec);
    Qt::TimeSpec timeSpec() const;

    static SessionError buildFixedFrame(quint8 linkAddress, quint8 control, QByteArray* out);
    static SessionError buildVariableFrame(quint8 linkAddress, quint8 control, const QByteArray& asdu, QByteArray* out);

    SessionError encodeRequestLinkStatus(qint64 nowMs, QByteArray* out);
    SessionError encodeResetLink(qint64 nowMs, QByteArray* out);
    // dataClass 为 1 或 2，对应一级、二级用户数据召唤。
    SessionError encodeClassPoll(int dataClass, qint64 nowMs, QByteArray* out);
    SessionError encodeGeneralInterrogation(quint8 scn, qint64 nowMs, QByteArray* out);
    SessionError encodeTimeSync(const QDateTime& time, qint64 nowMs, QByteArray* out);
    // fun/inf 取 RTCONTROL.CLOSEFUN/CLOSEINF、TRIPFUN/TRIPINF 或 STOPFUN/STOPINF。
    SessionError encodeGeneralCommand(int fun, int inf, quint8 dco, quint8 rii, qint64 nowMs, QByteArray* out);

    SessionError encodeSecondaryFixed(quint8 functionCode, bool acd, bool dfc, QByteArray* out);
    SessionError encodeDigitalStatus(int fun, int inf, quint8 dpi, const QDateTime& time, quint8 sin, quint8 cot, QByteArray* out);
    SessionError encodeProtectionEvent(int fun, int inf, quint8 dpi, quint16 relativeTime, quint16 faultNumber,
                                       const QDateTime& time, quint8 sin, quint8 cot, QByteArray* out);
    SessionError encodeAnalog(int fun, int inf, int measurand, bool errorBit, quint8 cot, QByteArray* out);
    SessionError encodeMeasurandI(int fun, int inf, int measurand, bool errorBit, quint8 cot, QByteArray* out);
    SessionError encodeMeasurandRelative(int fun, int inf, int measurand, quint16 relativeTime, quint16 faultNumber,
                                        const QDateTime& time, quint8 cot, QByteArray* out);
    SessionError encodeMeasurandRelative(int fun, int inf, float shortCircuitLocation,
                                         quint16 relativeTime, quint16 faultNumber,
                                         const QDateTime& time, quint8 cot, QByteArray* out);
    SessionError encodeInterrogationEnd(quint8 scn, quint8 cot, QByteArray* out);

    SessionError feed(const QByteArray& bytes, int netSide = NetSideNone);
    bool takeFrame(Iec103Frame* out);
    SessionTick onTick(qint64 nowMs) override;
    void cancelOutstanding() override;

private:
    SessionError requireLink() const;
    SessionError requireAsdu() const;
    SessionError sendPrimary(quint8 functionCode, bool fcv, const QByteArray& asdu, qint64 nowMs, QByteArray* out);
    SessionError sendSecondary(quint8 control, const QByteArray& asdu, QByteArray* out);
    void noteResponse(const Iec103Frame& frame);
    void decodeAsdu(Iec103Frame* frame) const;
    static void fillControl(Iec103Frame* frame);
    // 从收缓冲的 pos 处解一帧，返回用掉的字节数；0 表示是一帧的前半截，等后续字节。
    int parseFrameAt(int pos);

    quint8 m_linkAddress;
    quint8 m_commonAddress;
    bool m_linkAddressSet;
    bool m_commonAddressSet;
    bool m_fcb;
    Qt::TimeSpec m_timeSpec;
    QVector<Iec103Frame> m_frames;
    int m_frameHead;  // takeFrame 已取到的位置，不逐个从队首删除
    QByteArray m_rx;
};

}  // namespace protocol
}  // namespace arp

#endif
