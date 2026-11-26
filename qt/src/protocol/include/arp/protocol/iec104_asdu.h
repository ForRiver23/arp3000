#ifndef ARP_PROTOCOL_IEC104_ASDU_H
#define ARP_PROTOCOL_IEC104_ASDU_H

#include "arp/protocol/export.h"

#include "arp/protocol/types.h"

#include <QtCore/QByteArray>
#include <QtCore/QDateTime>
#include <QtCore/QVector>

namespace arp {
namespace protocol {

// IEC 60870-5-101/104 的类型标识（本模块能编解码的）。信息体地址与四遥表的对应见各行注释。
enum Iec104Type {
    M_SP_NA_1 = 1,    // 单点，信息体地址 = RTDIGITAL.POINTID
    M_DP_NA_1 = 3,    // 双点，信息体地址 = RTDIGITAL.POINTID
    M_ST_NA_1 = 5,    // 步位置
    M_BO_NA_1 = 7,    // 32 位位串
    M_ME_NA_1 = 9,    // 归一化，信息体地址 = RTANALOG.POINTID 或 RTPOWER.POINTID
    M_ME_NB_1 = 11,   // 标度化
    M_ME_NC_1 = 13,   // 短浮点
    M_IT_NA_1 = 15,   // 累计量，信息体地址 = RTPOWER.POINTID
    M_ME_ND_1 = 21,   // 不带品质的归一化
    M_SP_TB_1 = 30,   // 带 CP56Time2a 的单点
    M_DP_TB_1 = 31,   // 带 CP56Time2a 的双点
    M_ST_TB_1 = 32,   // 带 CP56Time2a 的步位置
    M_BO_TB_1 = 33,   // 带 CP56Time2a 的位串
    M_ME_TD_1 = 34,   // 带 CP56Time2a 的归一化
    M_ME_TE_1 = 35,   // 带 CP56Time2a 的标度化
    M_ME_TF_1 = 36,   // 带 CP56Time2a 的短浮点
    M_IT_TB_1 = 37,   // 带 CP56Time2a 的累计量
    C_SC_NA_1 = 45,   // 单命令，信息体地址 = RTCONTROL 的 CLOSE/TRIP/STOP POINTID
    C_DC_NA_1 = 46,   // 双命令
    C_RC_NA_1 = 47,   // 升降命令
    C_SE_NA_1 = 48,   // 归一化遥设，信息体地址 = ARPSET.POINTID
    C_SE_NB_1 = 49,   // 标度化遥设
    C_SE_NC_1 = 50,   // 短浮点遥设
    C_BO_NA_1 = 51,   // 32 位位串命令
    C_SC_TA_1 = 58,   // 带时标的单命令
    C_DC_TA_1 = 59,   // 带时标的双命令
    C_RC_TA_1 = 60,   // 带时标的升降命令
    C_SE_TA_1 = 61,   // 带时标的归一化遥设
    C_SE_TB_1 = 62,   // 带时标的标度化遥设
    C_SE_TC_1 = 63,   // 带时标的短浮点遥设
    C_BO_TA_1 = 64,   // 带时标的位串命令
    M_EI_NA_1 = 70,   // 初始化结束
    C_IC_NA_1 = 100,  // 总召唤
    C_CI_NA_1 = 101,  // 计数量召唤
    C_RD_NA_1 = 102,  // 读命令
    C_CS_NA_1 = 103,  // 对时
    C_RP_NA_1 = 105,  // 复位进程
    C_TS_TA_1 = 107   // 带时标的测试命令
};

// 传送原因（COT 的低 6 位）。P/N 位与测试位另见 kIec104CotNegative、kIec104CotTest。
enum Iec104Cause {
    Iec104CotPeriodic = 1,
    Iec104CotBackground = 2,
    Iec104CotSpontaneous = 3,
    Iec104CotInitialized = 4,
    Iec104CotRequest = 5,
    Iec104CotActivation = 6,
    Iec104CotActivationCon = 7,
    Iec104CotDeactivation = 8,
    Iec104CotDeactivationCon = 9,
    Iec104CotActivationTerm = 10,
    Iec104CotInterrogated = 20,      // 响应站总召唤；21..36 为第 1..16 组
    Iec104CotCounterRequested = 37,  // 响应计数量总请求；38..41 为第 1..4 组
    Iec104CotUnknownType = 44,
    Iec104CotUnknownCause = 45,
    Iec104CotUnknownCommonAddress = 46,
    Iec104CotUnknownObjectAddress = 47
};

const quint8 kIec104CotNegative = 0x40;
const quint8 kIec104CotTest = 0x80;
// 广播公共地址（IEC 60870-5-104 两字节公共地址）。
const quint16 kIec104BroadcastAddress = 0xFFFF;
// APDU 长度字节最大 253，减去 4 字节控制域，ASDU 最长 249 字节。
const int kIec104MaxAsdu = 249;
// VSQ 的数目只有 7 位。
const int kIec104MaxObjects = 127;

// ASDU 的数据单元标识部分。
struct ARP_PROTOCOL_EXPORT Iec104AsduHeader {
    int typeId;
    quint8 vsq;
    int count;  // VSQ 低 7 位：信息体（或 SQ=1 时信息元素）个数
    bool sequence;  // VSQ 的 SQ 位：1 表示只有第一个信息体带地址，其后地址逐个加 1
    quint8 cot;         // 传送原因低 6 位
    bool negative;      // P/N 位
    bool test;          // T 位
    quint8 originator;  // 源发站地址
    quint16 commonAddress;

    Iec104AsduHeader();
};

// 一个信息体。按类型只有部分字段有效，由 has* 标出。
struct ARP_PROTOCOL_EXPORT Iec104Object {
    quint32 pointId;  // 信息体地址
    quint8 infoByte;  // SIQ、DIQ、QDS、BCR 的顺序号字节、SCO、DCO、RCO、QOS、QOI、QCC、COI、QRP
    bool hasInfoByte;
    qint16 integerValue;  // NVA、SVA；步位置 VTI 的值（-64..63）
    bool hasInteger;
    float realValue;  // 短浮点
    bool hasReal;
    qint32 counterValue;  // BCR 的计数值；BSI 的 32 位
    bool hasCounter;
    bool transient;    // VTI 的瞬变位
    bool hasTime;      // CP56Time2a 字段合法，absoluteTime 可用
    bool timeInvalid;  // CP56Time2a 的 IV 位，或时标字段不合法
    QDateTime absoluteTime;

    Iec104Object();
};

// 类型的信息元素长度（不含 3 字节信息体地址）。不认识的类型返回 -1。
ARP_PROTOCOL_EXPORT int iec104ElementSize(int typeId);
// 类型的信息元素里是否带 CP56Time2a。
ARP_PROTOCOL_EXPORT bool iec104HasCp56(int typeId);
// 控制方向的命令类型（45..64）。
ARP_PROTOCOL_EXPORT bool iec104IsCommand(int typeId);

// 解码一个 ASDU 的全部信息体：按 VSQ 的数目与 SQ 位逐个取出。timeSpec 指定 CP56Time2a 的时基
// （Qt::UTC 或 Qt::LocalTime）。header 总会尽量填好。返回 SessionOk；长度与数目不符时为
// SessionBadLength，类型不认识时为 SessionUnexpected（此时 objects 为空）。时标字段不合法不算错，
// 只把该信息体的 hasTime 置假、timeInvalid 置真，值照常给出。
ARP_PROTOCOL_EXPORT SessionError decodeIec104Asdu(const quint8* data, int size, Qt::TimeSpec timeSpec,
                              Iec104AsduHeader* header, QVector<Iec104Object>* objects);

// 按类型把一个信息体的信息元素（不含地址）追加到 out。
ARP_PROTOCOL_EXPORT SessionError appendIec104Element(int typeId, const Iec104Object& object, Qt::TimeSpec timeSpec,
                                 QByteArray* out);

// 组一个多信息体的 ASDU。SQ=0 时每个信息体带地址；SQ=1 时只写第一个地址，之后的地址必须逐个加 1。
class ARP_PROTOCOL_EXPORT Iec104AsduBuilder {
public:
    Iec104AsduBuilder(int typeId, quint8 cot, quint16 commonAddress, bool sequence,
                      Qt::TimeSpec timeSpec, quint8 originator = 0);

    // 再放一个信息体是否放得下（长度与数目），SQ=1 时还要求地址连续且类型不带时标。
    bool fits(const Iec104Object& object) const;
    // 追加一个信息体。放不下或编码失败返回假，ASDU 不变。
    bool append(const Iec104Object& object);
    int count() const;
    // 组好的 ASDU。没有信息体时为空。
    QByteArray asdu() const;

private:
    int m_typeId;
    quint8 m_cot;
    quint8 m_originator;
    quint16 m_commonAddress;
    bool m_sequence;
    Qt::TimeSpec m_timeSpec;
    int m_count;
    quint32 m_lastPoint;
    QByteArray m_body;
};

}  // namespace protocol
}  // namespace arp

#endif
