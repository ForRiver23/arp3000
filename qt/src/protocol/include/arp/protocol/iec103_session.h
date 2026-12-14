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
    Iec103GenericData = 10,           // 通用分类数据（控制方向写定值/参数，监视方向上送通用分类数据与写确认）
    Iec103GeneralCommand = 20,        // 一般命令，FUN/INF = RTCONTROL 的 CLOSE/TRIP/STOP
    Iec103GenericCommand = 21         // 通用分类命令（控制方向读组标题/整组条目/单条目值或属性）
};

const int kIec103FunGeneric = 254;

// 通用分类服务常用信息序号 INF（IEC 60870-5-103 7.2.5.2）。
enum Iec103GenericInf {
    Iec103InfReadGroupHeadings = 240,
    Iec103InfReadGroupValues = 241,
    Iec103InfReadEntryDirectory = 243,
    Iec103InfReadEntryValue = 244,
    Iec103InfGenericGiEnd = 245,
    Iec103InfWriteEntry = 248,
    Iec103InfWriteWithConfirm = 249,
    Iec103InfWriteWithExec = 250,
    Iec103InfWriteAbort = 251
};

// 通用分类服务传送原因 COT（IEC 60870-5-103 7.2.3）。
enum Iec103GenericCot {
    Iec103CotGenericWrite = 40,       // 控制方向：通用分类写命令；监视方向：写命令肯定确认
    Iec103CotGenericWriteNeg = 41,    // 监视方向：通用分类写命令否定确认
    Iec103CotGenericRead = 42,        // 控制方向：通用分类读命令；监视方向：有效数据响应
    Iec103CotGenericReadNeg = 43,     // 监视方向：无效数据响应
    Iec103CotGenericWriteCon = 44     // 监视方向：通用分类写确认（带确认写预置应答）
};

// 通用分类描述类别 KOD（IEC 60870-5-103 7.2.6.33）。
enum Iec103GenericKod {
    Iec103KodNone = 0,
    Iec103KodActualValue = 1,
    Iec103KodDefaultValue = 2,
    Iec103KodRange = 3,
    Iec103KodPrecision = 5,
    Iec103KodFactor = 6,
    Iec103KodReference = 7,
    Iec103KodEnumeration = 8,
    Iec103KodDimension = 9,
    Iec103KodDescription = 10
};

// 通用分类数据描述 GDD.DataType（IEC 60870-5-103 7.2.6.32）。
enum Iec103GenericDataType {
    Iec103GddNoData = 0,
    Iec103GddAscii = 1,       // OS8ASCII
    Iec103GddBitString = 2,   // BS1 成组位串
    Iec103GddUint = 3,        // UI 无符号整数（小端）
    Iec103GddInt = 4,         // I 有符号补码整数（小端）
    Iec103GddUFixed = 5,      // UF 无符号定点数
    Iec103GddFixed = 6,       // F 有符号定点数
    Iec103GddFloat32 = 7,     // R32.23 IEEE 754 短浮点（4 字节小端）
    Iec103GddFloat64 = 8,     // R64.53 IEEE 754 双精度（8 字节小端）
    Iec103GddDpi = 9,         // 双点信息 DPI（1 字节：1=分，2=合）
    Iec103GddSpi = 10,        // 单点信息 SPI（1 字节：0=分，1=合）
    Iec103GddTeDpi = 11,      // 带瞬变/错误双点（1 字节）
    Iec103GddMea = 12,        // 带品质描述词的被测值 MEA（2 字节小端）
    Iec103GddTimeCp56 = 14,   // 7 字节二进制时间 CP56Time2a
    Iec103GddGin = 15,        // 通用分类标识号 GIN（2 字节）
    Iec103GddRet = 16,        // 相对时间 RET（2 字节）
    Iec103GddDpiTime = 18,    // 带时标报文：DPI(1) + CP32(4) + SIN(1) = 6 字节
    Iec103GddDpiRetTime = 19, // 带相对时间时标报文：DPI(1)+RET(2)+FAN(2)+CP32(4)+SIN(1) = 10 字节
    Iec103GddReplyCode = 22   // 通用分类回答码 GRC（1 字节无符号）
};

// ASDU 21 通用分类读请求条目：GIN(组号, 条目号) + KOD。
struct ARP_PROTOCOL_EXPORT Iec103GenericQuery {
    quint8 group;
    quint8 entry;
    quint8 kod;

    Iec103GenericQuery() : group(0), entry(0), kod(Iec103KodActualValue) {}
    Iec103GenericQuery(quint8 g, quint8 e, quint8 k = Iec103KodActualValue)
        : group(g), entry(e), kod(k)
    {
    }
};

// ASDU 10 通用分类数据集条目：GIN(2B) + KOD(1B) + GDD(3B) + GID(dataSize * number 字节)。
struct ARP_PROTOCOL_EXPORT Iec103GenericItem {
    quint8 group;
    quint8 entry;
    quint8 kod;
    quint8 dataType;
    quint8 dataSize;
    quint8 number;
    bool moreFollows;
    QByteArray rawData;
    // 解码派生字段（首个元素），便于通道层直接映射到四遥。
    bool hasNumeric;
    double numericValue;
    bool numericOverflow;
    bool numericError;
    bool hasDigital;
    int dpi;  // 统一规整为 1=分、2=合、0/3=无效（SPI 0/1 自动映为 1/2）
    bool hasText;
    QString textValue;
    bool hasCp32;
    int hour;
    int minute;
    int millisecond;
    bool timeInvalid;
    quint16 relativeTime;
    quint16 faultNumber;
    quint8 sin;

    Iec103GenericItem();

    static Iec103GenericItem makeFloat32(quint8 group, quint8 entry, float value,
                                         quint8 kod = Iec103KodActualValue);
    static Iec103GenericItem makeInt16(quint8 group, quint8 entry, qint16 value,
                                       quint8 kod = Iec103KodActualValue);
    static Iec103GenericItem makeUint(quint8 group, quint8 entry, quint32 value, quint8 byteWidth,
                                      quint8 kod = Iec103KodActualValue);
    static Iec103GenericItem makeDpi(quint8 group, quint8 entry, quint8 dpiValue,
                                     quint8 kod = Iec103KodActualValue);
    static Iec103GenericItem makeAscii(quint8 group, quint8 entry, const QByteArray& text,
                                       quint8 kod = Iec103KodDescription);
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
    // ASDU 10 / 21 通用分类服务字段：NGD 低 6 位条数、COUNT 位、CONT 后续位，以及数据集/读条目列表。
    quint8 ngdCount;
    bool ngdCounter;
    bool ngdMoreFollows;
    QVector<Iec103GenericItem> genericItems;
    QVector<Iec103GenericQuery> genericQueries;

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
    // 通用分类读命令（ASDU 21，COT=42，FUN=254）：读整组值用 INF=241、entry=0，读单条目用 INF=244。
    SessionError encodeGenericRead(int inf, quint8 rii, const QVector<Iec103GenericQuery>& queries,
                                   qint64 nowMs, QByteArray* out);
    SessionError encodeGenericReadSingle(quint8 group, quint8 entry, quint8 kod, quint8 rii,
                                         qint64 nowMs, QByteArray* out);
    // 通用分类写命令（ASDU 10，PRM=1，COT=40，FUN=254）：INF=248 直接写、249 带确认写(预置)、250 带执行写、251 撤销写。
    SessionError encodeGenericWrite(int inf, quint8 rii, const QVector<Iec103GenericItem>& items,
                                    qint64 nowMs, QByteArray* out, bool countBit = false,
                                    bool contBit = false);

    SessionError encodeSecondaryFixed(quint8 functionCode, bool acd, bool dfc, QByteArray* out);
    // 监视方向通用分类数据响应/突发上送/写确认（ASDU 10，PRM=0，FUN=254）。
    SessionError encodeGenericData(int inf, quint8 cot, quint8 rii,
                                   const QVector<Iec103GenericItem>& items, QByteArray* out,
                                   bool countBit = false, bool contBit = false);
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
