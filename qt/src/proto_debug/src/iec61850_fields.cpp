#include "field_writer.h"

#include <limits>

// IEC 61850 MMS over ISO 9506 / COTP (ISO 8073) / TPKT (RFC 1006)：
// TPKT(4 字节: 0x03 0x00 lenHi lenLo) | COTP(LI + TPDU 码 + 参数) | OSI 会话/表示/ACSE/MMS。

namespace arp {
namespace proto_debug {
namespace {

typedef FieldWriter W;

const int kTpktVersion = 0x03;
const int kTpktHeaderSize = 4;

const int kCotpCr = 0xE0;
const int kCotpCc = 0xD0;
const int kCotpDr = 0x80;
const int kCotpDt = 0xF0;

const int kMaxBerTagContinuationBytes = 8;
const int kMaxBerLengthBytes = 8;
const int kMaxBerDepth = 16;

QString mmsPduName(int tag) {
    switch (tag) {
        case 0xA0:
            return W::tr("Confirmed-RequestPDU");
        case 0xA1:
            return W::tr("Confirmed-ResponsePDU");
        case 0xA2:
            return W::tr("Confirmed-ErrorPDU");
        case 0xA3:
            return W::tr("Unconfirmed-PDU（报告/通知）");
        case 0xA4:
            return W::tr("RejectPDU");
        case 0xA8:
            return W::tr("Initiate-RequestPDU");
        case 0xA9:
            return W::tr("Initiate-ResponsePDU");
        case 0xAA:
            return W::tr("Initiate-ErrorPDU");
        case 0x8B:
            return W::tr("Conclude-RequestPDU");
        case 0x8C:
            return W::tr("Conclude-ResponsePDU");
        default:
            return QString();
    }
}

// 读取一个 BER TLV 头部（标签与长度），成功时输出标签、内容起始偏移与内容字节数。
bool readBerHeader(const QByteArray& frame, int offset, int end, int* tag, int* contentOffset,
                   int* contentLength) {
    if (tag == nullptr || contentOffset == nullptr || contentLength == nullptr || offset < 0 ||
        end < 0 || end > frame.size() || offset >= end) {
        return false;
    }
    int pos = offset;
    const int first = static_cast<quint8>(frame.at(pos++));
    if ((first & 0x1F) == 0x1F) {
        int extraBytes = 0;
        while (pos < end && (static_cast<quint8>(frame.at(pos)) & 0x80) != 0) {
            ++pos;
            if (++extraBytes >= kMaxBerTagContinuationBytes) {
                return false;
            }
        }
        if (pos >= end) {
            return false;
        }
        ++pos;
    }
    if (pos >= end) {
        return false;
    }
    const int lenByte = static_cast<quint8>(frame.at(pos++));
    if (lenByte == 0x80) {
        // BER 不定长编码仅允许出现在构造类型（bit 5 = 1）上。
        if ((first & 0x20) == 0) {
            return false;
        }
        *tag = first;
        *contentOffset = pos;
        *contentLength = end - pos;
        return true;
    }
    if ((lenByte & 0x80) == 0) {
        if (lenByte > end - pos) {
            return false;
        }
        *tag = first;
        *contentOffset = pos;
        *contentLength = lenByte;
        return true;
    }
    const int count = lenByte & 0x7F;
    if (count == 0 || count > kMaxBerLengthBytes || count > end - pos) {
        return false;
    }
    quint64 len = 0;
    for (int i = 0; i < count; ++i) {
        if (len > (std::numeric_limits<quint64>::max() >> 8)) {
            return false;
        }
        len = (len << 8) | static_cast<quint64>(static_cast<quint8>(frame.at(pos++)));
    }
    const quint64 remaining = static_cast<quint64>(end - pos);
    if (len > remaining) {
        return false;
    }
    *tag = first;
    *contentOffset = pos;
    *contentLength = static_cast<int>(len);
    return true;
}

// 在 OSI 表示层 PDV 容器内按深度上限安全查找 0xA0 (single-ASN1-type) 中的 MMS PDU 标签。
bool parsePdvContainer(FieldWriter* w, int start, int end, int depth) {
    if (depth >= kMaxBerDepth || start < 0 || end < start || end > w->size()) {
        return false;
    }
    int cursor = start;
    while (cursor < end) {
        int childTag = 0;
        int childContent = 0;
        int childLen = 0;
        if (!readBerHeader(w->frame(), cursor, end, &childTag, &childContent, &childLen)) {
            return false;
        }
        if (childContent < cursor || childLen < 0 || childLen > end - childContent) {
            return false;
        }
        const int nextCursor = childContent + childLen;
        if (nextCursor <= cursor) {
            return false;
        }
        if (depth > 0 && childTag == 0xA0 && childLen > 0) {
            const int mmsTag = w->byteAt(childContent);
            const QString name = mmsPduName(mmsTag);
            w->add(1, childContent, childLen, W::tr("MMS PDU"),
                   name.isEmpty() ? W::hexByte(mmsTag)
                                  : W::tr("%1（%2）").arg(name, W::hexByte(mmsTag)));
            return true;
        }
        if (childTag == 0x30 && childLen > 0) {
            if (parsePdvContainer(w, childContent, nextCursor, depth + 1)) {
                return true;
            }
        }
        cursor = nextCursor;
    }
    return false;
}

// 从 COTP DT 载荷里定位外层 OSI/MMS 摘要（会话 CN/AC/DT、表示/ACSE、MMS PDU）。
void parseOsiPayload(FieldWriter* w, int offset, int length) {
    if (offset < 0 || length <= 0 || length > w->size() - offset) {
        return;
    }
    const int end = offset + length;
    const int first = w->byteAt(offset);
    if (first == 0x0D || first == 0x0E) {
        const QString spduName =
            (first == 0x0D) ? W::tr("OSI 会话连接请求（CN / AARQ）")
                            : W::tr("OSI 会话连接接受（AC / AARE）");
        w->add(0, offset, length, W::tr("OSI 关联"), spduName);
        return;
    }
    if (length >= 4 && first == 0x01 && w->byteAt(offset + 1) == 0x00 &&
        w->byteAt(offset + 2) == 0x01 && w->byteAt(offset + 3) == 0x00) {
        w->add(0, offset, 4, W::tr("OSI 会话"), W::tr("GT + DT（数据传送）"));
        const int presOffset = offset + 4;
        const int presLen = end - presOffset;
        if (presLen <= 0) {
            return;
        }
        int presTag = 0;
        int presContent = 0;
        int presContentLen = 0;
        if (readBerHeader(w->frame(), presOffset, end, &presTag, &presContent, &presContentLen) &&
            presTag == 0x61) {
            w->add(0, presOffset, end - presOffset, W::tr("OSI 表示 / MMS"),
                   W::tr("Fully-encoded-data，%1 字节").arg(presLen));
            // 深入一层找到 0xA0 (single-ASN1-type) 中的 MMS PDU 标签。
            parsePdvContainer(w, presContent, presContent + presContentLen, 0);
            return;
        }
        w->add(0, presOffset, presLen, W::tr("OSI 载荷"), W::tr("%1 字节").arg(presLen));
        return;
    }

    const QString directMms = mmsPduName(first);
    if (!directMms.isEmpty()) {
        w->add(0, offset, length, W::tr("MMS PDU"),
               W::tr("%1（%2）").arg(directMms, W::hexByte(first)));
    } else {
        w->add(0, offset, length, W::tr("TPDU 载荷"), W::tr("%1 字节").arg(length));
    }
}

}  // namespace

void parseIec61850Fields(FieldWriter* w) {
    if (!w->need(0, kTpktHeaderSize, W::tr("TPKT 帧头"))) {
        return;
    }
    const int version = w->byteAt(0);
    if (version != kTpktVersion) {
        w->fail(0, W::tr("TPKT 版本应为 03H，收到 %1").arg(W::hexByte(version)));
        return;
    }
    const int reserved = w->byteAt(1);
    const int tpktLen = w->u16be(2);
    w->add(0, 0, kTpktHeaderSize, W::tr("TPKT 帧头"),
           W::tr("版本 %1，总长 %2 字节").arg(version).arg(tpktLen));
    w->add(1, 0, 1, W::tr("版本"), W::hexByte(version));
    w->add(1, 1, 1, W::tr("保留"), W::hexByte(reserved));
    w->add(1, 2, 2, W::tr("报文长度"), W::tr("%1 字节").arg(tpktLen));

    if (tpktLen < kTpktHeaderSize + 2) {
        w->fail(2, W::tr("TPKT 长度 %1 过短").arg(tpktLen));
        return;
    }
    if (tpktLen != w->size()) {
        w->fail(2, W::tr("TPKT 长度 %1 与报文长度 %2 对不上").arg(tpktLen).arg(w->size()));
        return;
    }

    const int cotpLi = w->byteAt(4);
    const int cotpHeaderLen = cotpLi + 1;
    if (cotpLi < 2 || cotpHeaderLen > w->size() - kTpktHeaderSize) {
        w->fail(4, W::tr("COTP 头部长度 LI=%1 非法或超出报文范围").arg(cotpLi));
        return;
    }
    const int tpduCode = w->byteAt(5) & 0xF0;
    QString tpduText;
    if (tpduCode == kCotpCr) {
        tpduText = W::tr("CR 连接请求");
    } else if (tpduCode == kCotpCc) {
        tpduText = W::tr("CC 连接确认");
    } else if (tpduCode == kCotpDr) {
        tpduText = W::tr("DR 断开请求");
    } else if (tpduCode == kCotpDt) {
        const bool eot = (w->byteAt(6) & 0x80) != 0;
        tpduText = eot ? W::tr("DT 数据（EOT=1 末片）") : W::tr("DT 数据（EOT=0 分片）");
    } else {
        w->fail(5, W::tr("不认识的 COTP TPDU 类型：%1").arg(W::hexByte(w->byteAt(5))));
        return;
    }

    w->add(0, kTpktHeaderSize, cotpHeaderLen, W::tr("COTP"), tpduText);
    w->add(1, 4, 1, W::tr("长度指示 LI"), W::tr("%1 字节").arg(cotpLi));
    w->add(1, 5, 1, W::tr("TPDU 类型"), W::hexByte(w->byteAt(5)));
    if (tpduCode == kCotpDt) {
        const int nrEot = w->byteAt(6);
        w->add(1, 6, 1, W::tr("TPDU-NR / EOT"),
               W::tr("%1（EOT=%2）").arg(W::hexByte(nrEot)).arg((nrEot & 0x80) != 0 ? 1 : 0));
        const int payloadOffset = kTpktHeaderSize + cotpHeaderLen;
        const int payloadLen = w->size() - payloadOffset;
        parseOsiPayload(w, payloadOffset, payloadLen);
    }
}

}  // namespace proto_debug
}  // namespace arp
