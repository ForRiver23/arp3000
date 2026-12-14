#include "arp/protocol/ber_codec.h"

#include <cstring>

namespace arp {
namespace protocol {

namespace {

bool decodeAt(const char* data, int size, int offset, int depth, BerNode* out, int* nextOffset)
{
    if (out == nullptr || nextOffset == nullptr || depth > kBerMaxDepth || offset >= size) {
        return false;
    }
    int pos = offset;
    const quint8 first = static_cast<quint8>(data[pos++]);
    out->rawFirstTag = first;
    out->tagClass = static_cast<quint8>((first >> 6) & 0x03);
    out->constructed = (first & 0x20) != 0;
    quint32 tagNum = static_cast<quint32>(first & 0x1F);
    if (tagNum == 0x1F) {
        quint64 accTag = 0;
        int octets = 0;
        bool finished = false;
        while (pos < size && octets < 5) {
            const quint8 b = static_cast<quint8>(data[pos++]);
            accTag = (accTag << 7) | static_cast<quint64>(b & 0x7F);
            if (accTag > 0xFFFFFFFFULL) {
                return false;
            }
            ++octets;
            if ((b & 0x80) == 0) {
                finished = true;
                break;
            }
        }
        if (!finished || octets == 0) {
            return false;
        }
        tagNum = static_cast<quint32>(accTag);
    }
    out->tagNumber = tagNum;
    if (pos >= size) {
        return false;
    }

    const quint8 lenOctet = static_cast<quint8>(data[pos++]);
    out->children.clear();
    if (lenOctet == 0x80) {
        // 不定长只允许用于构造类型，结束标记为 0x00 0x00。
        if (!out->constructed) {
            return false;
        }
        const int contentStart = pos;
        while (pos + 1 < size) {
            if (static_cast<quint8>(data[pos]) == 0x00
                && static_cast<quint8>(data[pos + 1]) == 0x00) {
                out->rawValue = QByteArray(data + contentStart, pos - contentStart);
                *nextOffset = pos + 2;
                return true;
            }
            BerNode child;
            int childEnd = 0;
            if (!decodeAt(data, size, pos, depth + 1, &child, &childEnd)) {
                return false;
            }
            out->children.append(child);
            pos = childEnd;
        }
        return false;
    }

    int contentLen = 0;
    if ((lenOctet & 0x80) == 0) {
        contentLen = static_cast<int>(lenOctet);
    } else {
        const int count = static_cast<int>(lenOctet & 0x7F);
        if (count == 0 || count > 4 || pos + count > size) {
            return false;
        }
        quint32 acc = 0;
        for (int i = 0; i < count; ++i) {
            acc = (acc << 8) | static_cast<quint8>(data[pos++]);
        }
        if (acc > static_cast<quint32>(size - pos)) {
            return false;
        }
        contentLen = static_cast<int>(acc);
    }

    if (pos + contentLen > size) {
        return false;
    }
    out->rawValue = QByteArray(data + pos, contentLen);
    if (out->constructed) {
        int cursor = pos;
        const int end = pos + contentLen;
        while (cursor < end) {
            BerNode child;
            int childEnd = 0;
            if (!decodeAt(data, end, cursor, depth + 1, &child, &childEnd)) {
                return false;
            }
            out->children.append(child);
            cursor = childEnd;
        }
    }
    *nextOffset = pos + contentLen;
    return true;
}

}  // namespace

bool BerNode::asBool(bool* out) const
{
    if (out == nullptr || rawValue.isEmpty()) {
        return false;
    }
    *out = static_cast<quint8>(rawValue.at(0)) != 0;
    return true;
}

bool BerNode::asInt64(qint64* out) const
{
    if (out == nullptr || rawValue.isEmpty() || rawValue.size() > 8) {
        return false;
    }
    const quint8 first = static_cast<quint8>(rawValue.at(0));
    quint64 acc = (first & 0x80) != 0 ? ~static_cast<quint64>(0) : static_cast<quint64>(0);
    for (int i = 0; i < rawValue.size(); ++i) {
        acc = (acc << 8) | static_cast<quint8>(rawValue.at(i));
    }
    *out = static_cast<qint64>(acc);
    return true;
}

bool BerNode::asUint64(quint64* out) const
{
    if (out == nullptr || rawValue.isEmpty()) {
        return false;
    }
    int start = 0;
    if (rawValue.size() > 1 && static_cast<quint8>(rawValue.at(0)) == 0x00) {
        start = 1;
    }
    if (rawValue.size() - start > 8) {
        return false;
    }
    quint64 acc = 0;
    for (int i = start; i < rawValue.size(); ++i) {
        acc = (acc << 8) | static_cast<quint8>(rawValue.at(i));
    }
    *out = acc;
    return true;
}

bool BerNode::asFloat32(double* out) const
{
    if (out == nullptr) {
        return false;
    }
    if (rawValue.size() == 5 && static_cast<quint8>(rawValue.at(0)) == 0x08) {
        const quint32 bits = (static_cast<quint32>(static_cast<quint8>(rawValue.at(1))) << 24)
                             | (static_cast<quint32>(static_cast<quint8>(rawValue.at(2))) << 16)
                             | (static_cast<quint32>(static_cast<quint8>(rawValue.at(3))) << 8)
                             | static_cast<quint32>(static_cast<quint8>(rawValue.at(4)));
        float val = 0.0f;
        std::memcpy(&val, &bits, sizeof(val));
        *out = static_cast<double>(val);
        return true;
    }
    if (rawValue.size() == 9 && static_cast<quint8>(rawValue.at(0)) == 0x0B) {
        quint64 bits = 0;
        for (int i = 1; i <= 8; ++i) {
            bits = (bits << 8) | static_cast<quint8>(rawValue.at(i));
        }
        double val = 0.0;
        std::memcpy(&val, &bits, sizeof(val));
        *out = val;
        return true;
    }
    if (rawValue.size() == 4) {
        const quint32 bits = (static_cast<quint32>(static_cast<quint8>(rawValue.at(0))) << 24)
                             | (static_cast<quint32>(static_cast<quint8>(rawValue.at(1))) << 16)
                             | (static_cast<quint32>(static_cast<quint8>(rawValue.at(2))) << 8)
                             | static_cast<quint32>(static_cast<quint8>(rawValue.at(3)));
        float val = 0.0f;
        std::memcpy(&val, &bits, sizeof(val));
        *out = static_cast<double>(val);
        return true;
    }
    return false;
}

QString BerNode::asVisibleString() const
{
    return QString::fromUtf8(rawValue);
}

bool BerNode::asBitString(QByteArray* bits, int* unusedBits) const
{
    if (bits == nullptr || unusedBits == nullptr || rawValue.isEmpty()) {
        return false;
    }
    const int unused = static_cast<quint8>(rawValue.at(0));
    if (unused > 7 || (rawValue.size() == 1 && unused != 0)) {
        return false;
    }
    *unusedBits = unused;
    *bits = rawValue.mid(1);
    return true;
}

bool BerNode::bitAt(int bitIndex) const
{
    if (bitIndex < 0 || rawValue.size() < 2) {
        return false;
    }
    const int unused = static_cast<quint8>(rawValue.at(0));
    if (unused > 7) {
        return false;
    }
    const int totalBits = (rawValue.size() - 1) * 8 - unused;
    if (bitIndex >= totalBits) {
        return false;
    }
    const int byteIdx = 1 + (bitIndex / 8);
    const int bitOffset = 7 - (bitIndex % 8);
    return (static_cast<quint8>(rawValue.at(byteIdx)) & (1u << bitOffset)) != 0;
}

bool BerNode::asUtcTimeMs(qint64* outMs) const
{
    if (outMs == nullptr || rawValue.size() != 8) {
        return false;
    }
    // IEC 61850-8-1 TimeQuality 字节（第 8 字节）：bit 1（0x40）ClockFailure 表示装置硬件时钟故障不可信。
    if ((static_cast<quint8>(rawValue.at(7)) & 0x40) != 0) {
        return false;
    }
    const quint32 sec = (static_cast<quint32>(static_cast<quint8>(rawValue.at(0))) << 24)
                        | (static_cast<quint32>(static_cast<quint8>(rawValue.at(1))) << 16)
                        | (static_cast<quint32>(static_cast<quint8>(rawValue.at(2))) << 8)
                        | static_cast<quint32>(static_cast<quint8>(rawValue.at(3)));
    const quint32 frac = (static_cast<quint32>(static_cast<quint8>(rawValue.at(4))) << 16)
                         | (static_cast<quint32>(static_cast<quint8>(rawValue.at(5))) << 8)
                         | static_cast<quint32>(static_cast<quint8>(rawValue.at(6)));
    quint64 ms = (static_cast<quint64>(frac) * 1000u + 8388608u) >> 24;
    if (ms > 999u) {
        ms = 999u;
    }
    *outMs = static_cast<qint64>(sec) * 1000 + static_cast<qint64>(ms);
    return true;
}

const BerNode* BerNode::findContext(quint32 number) const
{
    return findChild(BerContext, number);
}

const BerNode* BerNode::findChild(quint8 cls, quint32 number) const
{
    for (int i = 0; i < children.size(); ++i) {
        if (children.at(i).tagClass == cls && children.at(i).tagNumber == number) {
            return &children.at(i);
        }
    }
    return nullptr;
}

const BerNode* BerNode::nodeAtPath(const QVector<int>& oneBasedPath) const
{
    const BerNode* cur = this;
    for (int i = 0; i < oneBasedPath.size(); ++i) {
        const int idx = oneBasedPath.at(i) - 1;
        if (idx < 0 || idx >= cur->children.size()) {
            return nullptr;
        }
        cur = &cur->children.at(idx);
    }
    return cur;
}

bool BerReader::decode(const QByteArray& bytes, BerNode* out, int* consumed)
{
    int next = 0;
    if (!decodeAt(bytes.constData(), bytes.size(), 0, 0, out, &next)) {
        return false;
    }
    if (consumed != nullptr) {
        *consumed = next;
    }
    return true;
}

bool BerReader::decodeAll(const QByteArray& bytes, QVector<BerNode>* out)
{
    if (out == nullptr) {
        return false;
    }
    out->clear();
    int offset = 0;
    while (offset < bytes.size()) {
        BerNode node;
        int next = 0;
        if (!decodeAt(bytes.constData(), bytes.size(), offset, 0, &node, &next)) {
            return false;
        }
        out->append(node);
        offset = next;
    }
    return true;
}

QByteArray BerWriter::encodeTag(quint8 tagClass, bool constructed, quint32 tagNumber)
{
    QByteArray out;
    const quint8 prefix = static_cast<quint8>(((tagClass & 0x03) << 6) | (constructed ? 0x20 : 0));
    if (tagNumber < 31) {
        out.append(static_cast<char>(prefix | static_cast<quint8>(tagNumber)));
        return out;
    }
    out.append(static_cast<char>(prefix | 0x1F));
    quint8 tmp[5];
    int count = 0;
    quint32 v = tagNumber;
    do {
        tmp[count++] = static_cast<quint8>(v & 0x7F);
        v >>= 7;
    } while (v != 0 && count < 5);
    for (int i = count - 1; i >= 0; --i) {
        const quint8 b = static_cast<quint8>(tmp[i] | (i > 0 ? 0x80 : 0));
        out.append(static_cast<char>(b));
    }
    return out;
}

QByteArray BerWriter::encodeLength(int length)
{
    QByteArray out;
    if (length < 0) {
        length = 0;
    }
    if (length < 128) {
        out.append(static_cast<char>(length));
        return out;
    }
    quint8 buf[4];
    int count = 0;
    quint32 v = static_cast<quint32>(length);
    while (v > 0 && count < 4) {
        buf[count++] = static_cast<quint8>(v & 0xFF);
        v >>= 8;
    }
    out.append(static_cast<char>(0x80 | count));
    for (int i = count - 1; i >= 0; --i) {
        out.append(static_cast<char>(buf[i]));
    }
    return out;
}

QByteArray BerWriter::encodeTlv(quint8 tagClass, bool constructed, quint32 tagNumber,
                                const QByteArray& content)
{
    QByteArray out = encodeTag(tagClass, constructed, tagNumber);
    out.append(encodeLength(content.size()));
    out.append(content);
    return out;
}

QByteArray BerWriter::encodeContextPrimitive(quint32 tagNumber, const QByteArray& content)
{
    return encodeTlv(BerContext, false, tagNumber, content);
}

QByteArray BerWriter::encodeContextConstructed(quint32 tagNumber, const QByteArray& content)
{
    return encodeTlv(BerContext, true, tagNumber, content);
}

QByteArray BerWriter::encodeSequence(const QByteArray& content)
{
    return encodeTlv(BerUniversal, true, 16, content);
}

QByteArray BerWriter::encodeInteger(qint64 value)
{
    return encodeTlv(BerUniversal, false, 2, encodeIntegerBytes(value));
}

QByteArray BerWriter::encodeIntegerBytes(qint64 value)
{
    quint8 buf[8];
    quint64 u = static_cast<quint64>(value);
    for (int i = 7; i >= 0; --i) {
        buf[i] = static_cast<quint8>(u & 0xFF);
        u >>= 8;
    }
    int start = 0;
    while (start < 7) {
        const bool allZeroPos = buf[start] == 0x00 && (buf[start + 1] & 0x80) == 0;
        const bool allOneNeg = buf[start] == 0xFF && (buf[start + 1] & 0x80) != 0;
        if (!allZeroPos && !allOneNeg) {
            break;
        }
        ++start;
    }
    return QByteArray(reinterpret_cast<const char*>(buf + start), 8 - start);
}

QByteArray BerWriter::encodeUnsignedBytes(quint64 value)
{
    if (value == 0) {
        return QByteArray(1, '\x00');
    }
    quint8 buf[9];
    int pos = 8;
    quint64 u = value;
    while (u > 0 && pos >= 0) {
        buf[pos--] = static_cast<quint8>(u & 0xFF);
        u >>= 8;
    }
    const int start = pos + 1;
    // MMS Unsigned 若最高位为 1，按 BER 补前导 0x00 保持非负。
    if ((buf[start] & 0x80) != 0 && start > 0) {
        buf[start - 1] = 0x00;
        return QByteArray(reinterpret_cast<const char*>(buf + start - 1), 9 - (start - 1));
    }
    return QByteArray(reinterpret_cast<const char*>(buf + start), 9 - start);
}

QByteArray BerWriter::encodeBoolBytes(bool value)
{
    return QByteArray(1, value ? '\x01' : '\x00');
}

QByteArray BerWriter::encodeBitStringBytes(const QByteArray& bits, int unusedBits)
{
    QByteArray out;
    out.reserve(1 + bits.size());
    out.append(static_cast<char>(unusedBits & 0x07));
    out.append(bits);
    return out;
}

QByteArray BerWriter::encodeFloat32Bytes(float value)
{
    quint32 bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    QByteArray out(5, '\0');
    out[0] = static_cast<char>(0x08);
    out[1] = static_cast<char>((bits >> 24) & 0xFF);
    out[2] = static_cast<char>((bits >> 16) & 0xFF);
    out[3] = static_cast<char>((bits >> 8) & 0xFF);
    out[4] = static_cast<char>(bits & 0xFF);
    return out;
}

QByteArray BerWriter::encodeOidBytes(const QVector<quint32>& arcs)
{
    QByteArray out;
    if (arcs.size() < 2) {
        return out;
    }
    for (int i = 1; i < arcs.size(); ++i) {
        quint32 v = (i == 1) ? (arcs.at(0) * 40u + arcs.at(1)) : arcs.at(i);
        quint8 buf[5];
        int count = 0;
        do {
            buf[count++] = static_cast<quint8>(v & 0x7F);
            v >>= 7;
        } while (v != 0 && count < 5);
        for (int k = count - 1; k >= 0; --k) {
            out.append(static_cast<char>(buf[k] | (k > 0 ? 0x80 : 0)));
        }
    }
    return out;
}

QByteArray BerWriter::encodeUtcTimeBytes(qint64 epochMs, quint8 quality)
{
    if (epochMs < 0) {
        epochMs = 0;
    }
    const quint32 sec = static_cast<quint32>(epochMs / 1000);
    const quint32 ms = static_cast<quint32>(epochMs % 1000);
    const quint32 frac = static_cast<quint32>((static_cast<quint64>(ms) << 24) / 1000u);
    QByteArray out(8, '\0');
    out[0] = static_cast<char>((sec >> 24) & 0xFF);
    out[1] = static_cast<char>((sec >> 16) & 0xFF);
    out[2] = static_cast<char>((sec >> 8) & 0xFF);
    out[3] = static_cast<char>(sec & 0xFF);
    out[4] = static_cast<char>((frac >> 16) & 0xFF);
    out[5] = static_cast<char>((frac >> 8) & 0xFF);
    out[6] = static_cast<char>(frac & 0xFF);
    out[7] = static_cast<char>(quality);
    return out;
}

bool parseIec61850LevelPath(const QString& levelText, Iec61850LevelPath* out)
{
    if (out == nullptr) {
        return false;
    }
    *out = Iec61850LevelPath();
    const QString trimmed = levelText.trimmed();
    if (trimmed.isEmpty()) {
        return false;
    }
    QVector<int> parts;
    int start = 0;
    while (start <= trimmed.size()) {
        int comma = trimmed.indexOf(QLatin1Char(','), start);
        if (comma < 0) {
            comma = trimmed.size();
        }
        const QString token = trimmed.mid(start, comma - start).trimmed();
        if (token.isEmpty()) {
            return false;
        }
        bool ok = false;
        const int value = token.toInt(&ok);
        if (!ok || value < 0) {
            return false;
        }
        parts.append(value);
        start = comma + 1;
    }
    if (parts.size() < 2) {
        return false;
    }
    const int lowByte = parts.at(0);
    const int highByte = parts.at(1);
    if (lowByte > 255 || highByte > 255) {
        return false;
    }
    const int fcdaOneBased = lowByte + (highByte << 8);
    if (fcdaOneBased <= 0) {
        return false;
    }
    out->fcdaIndex0 = fcdaOneBased - 1;
    for (int i = 2; i < parts.size(); ++i) {
        if (parts.at(i) <= 0) {
            return false;
        }
        out->memberPath.append(parts.at(i));
    }
    out->valid = true;
    return true;
}

}  // namespace protocol
}  // namespace arp
