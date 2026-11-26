#include "arp/front/frame_note.h"

namespace arp {
namespace front {

namespace {

using proto_debug::MessageCategory;
using proto_debug::kCatCommand;
using proto_debug::kCatProtectEvent;
using proto_debug::kCatRaw;
using proto_debug::kCatSelfCheck;
using proto_debug::kCatSoe;
using proto_debug::kCatYc;
using proto_debug::kCatYm;
using proto_debug::kCatYx;
using proto_debug::kCatYxChange;

// IEC 60870-5-104 的传送原因「突发」，IEC 60870-5-103 的「自发」。
const int kIec104CauseSpontaneous = 3;
const int kIec103CauseSpontaneous = 1;

struct TypeName {
    int id;
    const char* name;
    MessageCategory category;
};

// IEC 60870-5-101/104 的类型标识。带时标的单点、双点按 SOE 归类（前置把它们写进 SOE 队列）。
const TypeName kIec104Types[] = {
    {1, "M_SP_NA_1", kCatYx},           {2, "M_SP_TA_1", kCatSoe},
    {3, "M_DP_NA_1", kCatYx},           {4, "M_DP_TA_1", kCatSoe},
    {5, "M_ST_NA_1", kCatYc},           {6, "M_ST_TA_1", kCatYc},
    {7, "M_BO_NA_1", kCatYx},           {8, "M_BO_TA_1", kCatYx},
    {9, "M_ME_NA_1", kCatYc},           {10, "M_ME_TA_1", kCatYc},
    {11, "M_ME_NB_1", kCatYc},          {12, "M_ME_TB_1", kCatYc},
    {13, "M_ME_NC_1", kCatYc},          {14, "M_ME_TC_1", kCatYc},
    {15, "M_IT_NA_1", kCatYm},          {16, "M_IT_TA_1", kCatYm},
    {17, "M_EP_TA_1", kCatProtectEvent}, {18, "M_EP_TB_1", kCatProtectEvent},
    {19, "M_EP_TC_1", kCatProtectEvent}, {20, "M_PS_NA_1", kCatYx},
    {21, "M_ME_ND_1", kCatYc},          {30, "M_SP_TB_1", kCatSoe},
    {31, "M_DP_TB_1", kCatSoe},         {32, "M_ST_TB_1", kCatYc},
    {33, "M_BO_TB_1", kCatYx},          {34, "M_ME_TD_1", kCatYc},
    {35, "M_ME_TE_1", kCatYc},          {36, "M_ME_TF_1", kCatYc},
    {37, "M_IT_TB_1", kCatYm},          {38, "M_EP_TD_1", kCatProtectEvent},
    {39, "M_EP_TE_1", kCatProtectEvent}, {40, "M_EP_TF_1", kCatProtectEvent},
    {45, "C_SC_NA_1", kCatCommand},     {46, "C_DC_NA_1", kCatCommand},
    {47, "C_RC_NA_1", kCatCommand},     {48, "C_SE_NA_1", kCatCommand},
    {49, "C_SE_NB_1", kCatCommand},     {50, "C_SE_NC_1", kCatCommand},
    {51, "C_BO_NA_1", kCatCommand},     {58, "C_SC_TA_1", kCatCommand},
    {59, "C_DC_TA_1", kCatCommand},     {60, "C_RC_TA_1", kCatCommand},
    {61, "C_SE_TA_1", kCatCommand},     {62, "C_SE_TB_1", kCatCommand},
    {63, "C_SE_TC_1", kCatCommand},     {64, "C_BO_TA_1", kCatCommand},
    {70, "M_EI_NA_1", kCatSelfCheck},   {100, "C_IC_NA_1", kCatCommand},
    {101, "C_CI_NA_1", kCatCommand},    {102, "C_RD_NA_1", kCatCommand},
    {103, "C_CS_NA_1", kCatCommand},    {104, "C_TS_NA_1", kCatCommand},
    {105, "C_RP_NA_1", kCatCommand},    {106, "C_CD_NA_1", kCatCommand},
    {107, "C_TS_TA_1", kCatCommand},
};

int byteAt(const QByteArray& bytes, int index)
{
    return static_cast<quint8>(bytes.at(index));
}

int u16Le(const QByteArray& bytes, int index)
{
    return byteAt(bytes, index) | (byteAt(bytes, index + 1) << 8);
}

int u16Be(const QByteArray& bytes, int index)
{
    return (byteAt(bytes, index) << 8) | byteAt(bytes, index + 1);
}

const TypeName* iec104Type(int id)
{
    for (size_t i = 0; i < sizeof(kIec104Types) / sizeof(kIec104Types[0]); ++i) {
        if (kIec104Types[i].id == id) {
            return &kIec104Types[i];
        }
    }
    return nullptr;
}

// 一帧的长度：帧头不对返回 0，字节还不够返回 -1。
int iec104FrameSize(const QByteArray& bytes, int pos)
{
    if (byteAt(bytes, pos) != 0x68) {
        return 0;
    }
    return pos + 2 <= bytes.size() ? 2 + byteAt(bytes, pos + 1) : -1;
}

int modbusTcpFrameSize(const QByteArray& bytes, int pos)
{
    if (pos + 6 > bytes.size()) {
        return -1;
    }
    const int length = u16Be(bytes, pos + 4);
    return length >= 2 ? 6 + length : 0;
}

int iec103FrameSize(const QByteArray& bytes, int pos)
{
    const int start = byteAt(bytes, pos);
    if (start == 0xE5) {
        return 1;
    }
    if (start == 0x10) {
        return 5;
    }
    if (start != 0x68) {
        return 0;
    }
    return pos + 2 <= bytes.size() ? 6 + byteAt(bytes, pos + 1) : -1;
}

int canFrameSize(const QByteArray& bytes, int pos)
{
    if (byteAt(bytes, pos) != 0xCA) {
        return 0;
    }
    if (pos + 7 > bytes.size()) {
        return -1;
    }
    const int flags = byteAt(bytes, pos + 1);
    const int dlc = byteAt(bytes, pos + 6);
    if ((flags & ~0x03) != 0 || dlc > 8) {
        return 0;
    }
    return (flags & 0x02) != 0 ? 7 : 7 + dlc;
}

int iec61850FrameSize(const QByteArray& bytes, int pos)
{
    if (byteAt(bytes, pos) != 0x03) {
        return 0;
    }
    if (pos + 4 > bytes.size()) {
        return -1;
    }
    const int length = u16Be(bytes, pos + 2);
    return length >= 6 ? length : 0;
}

typedef int (*FrameSizeFn)(const QByteArray&, int);

// 从 pos 起这一段的长度：能切出整帧时是帧长，切不开时是剩下的全部字节（尾部单独成一段）。
int segmentSize(FrameSizeFn frameSize, const QByteArray& bytes, int pos)
{
    const int size = frameSize(bytes, pos);
    if (size <= 0 || pos + size > bytes.size()) {
        return bytes.size() - pos;
    }
    return size;
}

QVector<QByteArray> splitBy(FrameSizeFn frameSize, const QByteArray& bytes)
{
    QVector<QByteArray> frames;
    int pos = 0;
    while (pos < bytes.size()) {
        const int size = segmentSize(frameSize, bytes, pos);
        frames.append(bytes.mid(pos, size));
        pos += size;
    }
    return frames;
}

int countBy(FrameSizeFn frameSize, const QByteArray& bytes)
{
    int count = 0;
    for (int pos = 0; pos < bytes.size(); pos += segmentSize(frameSize, bytes, pos)) {
        ++count;
    }
    return count;
}

FrameSizeFn frameSizeOf(PortKind kind)
{
    switch (kind) {
        case PortKind::Iec104:
            return iec104FrameSize;
        case PortKind::ModbusTcp:
            return modbusTcpFrameSize;
        case PortKind::Iec103:
            return iec103FrameSize;
        case PortKind::Can:
            return canFrameSize;
        case PortKind::Iec61850:
            return iec61850FrameSize;
        default:
            return nullptr;
    }
}

QString iec104UName(int control)
{
    switch (control) {
        case 0x07:
            return QStringLiteral("STARTDT act");
        case 0x0B:
            return QStringLiteral("STARTDT con");
        case 0x13:
            return QStringLiteral("STOPDT act");
        case 0x23:
            return QStringLiteral("STOPDT con");
        case 0x43:
            return QStringLiteral("TESTFR act");
        case 0x83:
            return QStringLiteral("TESTFR con");
        default:
            return QStringLiteral("0x%1").arg(control, 2, 16, QLatin1Char('0'));
    }
}

// I 帧：序号，然后是 ASDU 的类型、传送原因、公共地址、信息体个数和第一个信息体地址。
FrameNote describeIec104Information(const QByteArray& frame)
{
    FrameNote note;
    if (frame.size() < 12) {
        return note;
    }
    const int type = byteAt(frame, 6);
    const int count = byteAt(frame, 7) & 0x7F;
    const int cause = byteAt(frame, 8) & 0x3F;
    const TypeName* known = iec104Type(type);
    QString text = QStringLiteral("104 I N(S)=%1 N(R)=%2 ")
                       .arg(u16Le(frame, 2) >> 1)
                       .arg(u16Le(frame, 4) >> 1);
    text += known != nullptr ? QLatin1String(known->name) : QStringLiteral("TI=%1").arg(type);
    text += QStringLiteral(" COT=%1").arg(cause);
    if ((byteAt(frame, 8) & 0x40) != 0) {
        text += QStringLiteral(" P/N=1");
    }
    text += QStringLiteral(" CA=%1 N=%2").arg(u16Le(frame, 10)).arg(count);
    if (frame.size() >= 15) {
        text += QStringLiteral(" IOA=%1").arg(u16Le(frame, 12) | (byteAt(frame, 14) << 16));
    }
    note.category = known != nullptr ? known->category : kCatRaw;
    if ((type == 1 || type == 3) && cause == kIec104CauseSpontaneous) {
        note.category = kCatYxChange;
    }
    note.brief = text;
    note.parsed = true;
    return note;
}

// U 帧的链路测试算自检，启停传输算命令；S 帧只是确认。
FrameNote describeIec104(const QByteArray& frame)
{
    if (frame.size() < 6 || iec104FrameSize(frame, 0) != frame.size()) {
        return FrameNote();
    }
    const int control = byteAt(frame, 2);
    if ((control & 0x01) == 0) {
        return describeIec104Information(frame);
    }
    FrameNote note;
    note.parsed = true;
    if ((control & 0x03) == 0x01) {
        note.brief = QStringLiteral("104 S N(R)=%1").arg(u16Le(frame, 4) >> 1);
        return note;
    }
    note.brief = QStringLiteral("104 U ") + iec104UName(control);
    note.category = (control & 0xC0) != 0 ? kCatSelfCheck : kCatCommand;
    return note;
}

// Modbus 的 PDU：功能码 1、2 读遥信，3、4 读遥测，5、6、15、16 写（遥控、设点）。
FrameNote describeModbusPdu(const QByteArray& frame, int at, bool request, const QString& head)
{
    FrameNote note;
    if (at >= frame.size()) {
        return note;
    }
    const int function = byteAt(frame, at);
    const bool hasAddress = at + 5 <= frame.size();
    QString text = head;
    if ((function & 0x80) != 0) {
        text += QStringLiteral("FC=%1").arg(function & 0x7F);
        if (at + 1 < frame.size()) {
            text += QStringLiteral(" EX=%1").arg(byteAt(frame, at + 1));
        }
    } else {
        text += QStringLiteral("FC=%1").arg(function);
        if (function >= 1 && function <= 4) {
            note.category = function <= 2 ? kCatYx : kCatYc;
            if (request && hasAddress) {
                text += QStringLiteral(" REG=%1 QTY=%2")
                            .arg(u16Be(frame, at + 1))
                            .arg(u16Be(frame, at + 3));
            } else if (!request && at + 1 < frame.size()) {
                text += QStringLiteral(" BYTES=%1").arg(byteAt(frame, at + 1));
            }
        } else if (function == 5 || function == 6 || function == 15 || function == 16) {
            note.category = kCatCommand;
            if (hasAddress) {
                const QString form = function <= 6 ? QStringLiteral(" REG=%1 VALUE=%2")
                                                   : QStringLiteral(" REG=%1 QTY=%2");
                text += form.arg(u16Be(frame, at + 1)).arg(u16Be(frame, at + 3));
            }
        }
    }
    note.brief = text;
    note.parsed = true;
    return note;
}

FrameNote describeModbusTcp(const QByteArray& frame, bool sent)
{
    if (frame.size() < 8 || modbusTcpFrameSize(frame, 0) != frame.size()) {
        return FrameNote();
    }
    const QString head = QStringLiteral("Modbus TCP TID=%1 UID=%2 ")
                             .arg(u16Be(frame, 0))
                             .arg(byteAt(frame, 6));
    return describeModbusPdu(frame, 7, sent, head);
}

// RTU 帧末尾两字节是 CRC，不算进 PDU。
FrameNote describeModbusRtu(const QByteArray& frame, bool sent)
{
    if (frame.size() < 4) {
        return FrameNote();
    }
    const QByteArray body = frame.left(frame.size() - 2);
    return describeModbusPdu(body, 1, sent,
                             QStringLiteral("Modbus RTU SLAVE=%1 ").arg(byteAt(frame, 0)));
}

MessageCategory iec103Category(int type, int cause)
{
    switch (type) {
        case 1:
            return cause == kIec103CauseSpontaneous ? kCatYxChange : kCatYx;
        case 2:
            return kCatProtectEvent;
        case 3:
        case 4:
        case 9:
            return kCatYc;
        case 5:
            return kCatSelfCheck;
        case 6:
        case 7:
        case 8:
        case 20:
            return kCatCommand;
        default:
            return kCatRaw;
    }
}

// FT1.2：单字符 E5，定长帧 10 C A CS 16，变长帧 68 L L 68 C A ASDU CS 16。
FrameNote describeIec103(const QByteArray& frame)
{
    FrameNote note;
    const int size = frame.isEmpty() ? 0 : iec103FrameSize(frame, 0);
    if (size != frame.size() || size == 0) {
        return note;
    }
    note.parsed = true;
    if (size == 1) {
        note.brief = QStringLiteral("103 E5");
        return note;
    }
    const int link = size == 5 ? 1 : 4;
    const int control = byteAt(frame, link);
    note.brief = QStringLiteral("103 %1 PRM=%2 FC=%3 A=%4")
                     .arg(size == 5 ? QStringLiteral("FIX") : QStringLiteral("VAR"))
                     .arg((control & 0x40) != 0 ? 1 : 0)
                     .arg(control & 0x0F)
                     .arg(byteAt(frame, link + 1));
    if (size >= 14) {
        const int type = byteAt(frame, 6);
        const int cause = byteAt(frame, 8);
        note.brief += QStringLiteral(" TI=%1 COT=%2 CA=%3 FUN=%4 INF=%5")
                          .arg(type)
                          .arg(cause)
                          .arg(byteAt(frame, 9))
                          .arg(byteAt(frame, 10))
                          .arg(byteAt(frame, 11));
        note.category = iec103Category(type, cause);
    }
    return note;
}

// CAN 帧映像：0xCA | flags(bit0=IDE, bit1=RTR) | 4 字节大端标识 | DLC | data[DLC]。
FrameNote describeCan(const QByteArray& frame, bool sent)
{
    FrameNote note;
    const int size = frame.isEmpty() ? 0 : canFrameSize(frame, 0);
    if (size != frame.size() || size < 7) {
        return note;
    }
    const int flags = byteAt(frame, 1);
    const bool extended = (flags & 0x01) != 0;
    const bool remote = (flags & 0x02) != 0;
    const quint32 id = (static_cast<quint32>(u16Be(frame, 2)) << 16)
                       | static_cast<quint32>(u16Be(frame, 4));
    const quint32 mask = extended ? 0x1FFFFFFFu : 0x7FFu;
    if (id > mask) {
        return note;
    }
    const int dlc = byteAt(frame, 6);
    note.brief = QStringLiteral("CAN %1 %2 ID=0x%3 DLC=%4")
                     .arg(extended ? QStringLiteral("EXT") : QStringLiteral("STD"),
                          remote ? QStringLiteral("RTR") : QStringLiteral("DATA"),
                          QString::number(id, 16).toUpper())
                     .arg(dlc);
    note.category = sent && !remote ? kCatCommand : kCatRaw;
    note.parsed = true;
    return note;
}

FrameNote describeIec61850(const QByteArray& frame, bool sent)
{
    FrameNote note;
    const int size = frame.isEmpty() ? 0 : iec61850FrameSize(frame, 0);
    if (size != frame.size() || size < 6) {
        return note;
    }
    const int li = byteAt(frame, 4);
    const int cotpEnd = 4 + li + 1;
    if (li < 2 || cotpEnd > size) {
        return note;
    }
    const int code = byteAt(frame, 5) & 0xF0;
    note.parsed = true;
    if (code == 0xE0) {
        note.brief = QStringLiteral("61850 COTP CR");
        note.category = kCatCommand;
        return note;
    }
    if (code == 0xD0) {
        note.brief = QStringLiteral("61850 COTP CC");
        note.category = kCatSelfCheck;
        return note;
    }
    if (code == 0x80) {
        note.brief = QStringLiteral("61850 COTP DR");
        return note;
    }
    if (code == 0xF0) {
        if (cotpEnd < size) {
            const int spdu = byteAt(frame, cotpEnd);
            if (spdu == 0x0D) {
                note.brief = QStringLiteral("61850 OSI CN/AARQ");
                note.category = kCatCommand;
                return note;
            }
            if (spdu == 0x0E) {
                note.brief = QStringLiteral("61850 OSI AC/AARE");
                note.category = kCatSelfCheck;
                return note;
            }
        }
        note.brief = QStringLiteral("61850 COTP DT LEN=%1").arg(size - cotpEnd);
        note.category = sent ? kCatCommand : kCatYx;
        return note;
    }
    note.parsed = false;
    return note;
}

}  // namespace

QVector<QByteArray> splitFrames(PortKind kind, const QByteArray& bytes)
{
    const FrameSizeFn frameSize = frameSizeOf(kind);
    if (frameSize != nullptr) {
        return splitBy(frameSize, bytes);
    }
    QVector<QByteArray> whole;
    if (!bytes.isEmpty()) {
        whole.append(bytes);
    }
    return whole;
}

int countFrames(PortKind kind, const QByteArray& bytes)
{
    const FrameSizeFn frameSize = frameSizeOf(kind);
    if (frameSize != nullptr) {
        return countBy(frameSize, bytes);
    }
    return bytes.isEmpty() ? 0 : 1;
}

FrameNote describeFrame(PortKind kind, const QByteArray& frame, bool sent)
{
    switch (kind) {
        case PortKind::Iec104:
            return describeIec104(frame);
        case PortKind::ModbusTcp:
            return describeModbusTcp(frame, sent);
        case PortKind::ModbusRtu:
            return describeModbusRtu(frame, sent);
        case PortKind::Iec103:
            return describeIec103(frame);
        case PortKind::Can:
            return describeCan(frame, sent);
        case PortKind::Iec61850:
            return describeIec61850(frame, sent);
        default:
            break;
    }
    return FrameNote();
}

}  // namespace front
}  // namespace arp
