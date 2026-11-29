#include "frame_codec.h"

#include <QCryptographicHash>
#include <QMessageAuthenticationCode>

namespace arp {
namespace netbus {

namespace {

// 名字与个数都用 1 字节长度表示，所以上限是 255。
const int kShortFieldLimit = 255;
const quint8 kKindData = 0;
const quint8 kKindHeartbeat = 1;

bool constantTimeEqual(const char* a, const char* b, int length) {
    unsigned char diff = 0;
    for (int i = 0; i < length; ++i) {
        diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    }
    return diff == 0;
}

void appendU16(QByteArray* out, quint16 value) {
    out->append(static_cast<char>((value >> 8) & 0xFF));
    out->append(static_cast<char>(value & 0xFF));
}

void appendU32(QByteArray* out, quint32 value) {
    for (int shift = 24; shift >= 0; shift -= 8) {
        out->append(static_cast<char>((value >> shift) & 0xFF));
    }
}

void appendU64(QByteArray* out, quint64 value) {
    for (int shift = 56; shift >= 0; shift -= 8) {
        out->append(static_cast<char>((value >> shift) & 0xFF));
    }
}

quint16 readU16(const char* p) {
    const quint8* u = reinterpret_cast<const quint8*>(p);
    return static_cast<quint16>((u[0] << 8) | u[1]);
}

quint32 readU32(const char* p) {
    const quint8* u = reinterpret_cast<const quint8*>(p);
    return (static_cast<quint32>(u[0]) << 24) | (static_cast<quint32>(u[1]) << 16) |
           (static_cast<quint32>(u[2]) << 8) | static_cast<quint32>(u[3]);
}

quint64 readU64(const char* p) {
    quint64 value = 0;
    for (int i = 0; i < 8; ++i) {
        value = (value << 8) | static_cast<quint8>(p[i]);
    }
    return value;
}

void appendShortBytes(QByteArray* out, const QByteArray& bytes) {
    out->append(static_cast<char>(bytes.size()));
    out->append(bytes);
}

// 读出一段 1 字节长度前缀的内容，pos 前进到下一段。越界返回 false。
bool readShortBytes(const QByteArray& body, int* pos, QByteArray* out) {
    if (*pos >= body.size()) {
        return false;
    }
    const int length = static_cast<quint8>(body.at(*pos));
    if (*pos + 1 + length > body.size()) {
        return false;
    }
    *out = body.mid(*pos + 1, length);
    *pos += 1 + length;
    return true;
}

}  // namespace

QByteArray FrameCodec::encodeFrame(NetPlane plane,
                                   bool heartbeat,
                                   quint64 sequence,
                                   const QByteArray& body,
                                   const QByteArray& authSecret) {
    const bool authenticated = !authSecret.isEmpty();
    QByteArray out;
    out.reserve(kFrameHeaderBytes + body.size() + (authenticated ? kFrameHmacBytes : 0));
    appendU32(&out, kFrameMagic);
    appendU16(&out, authenticated ? kFrameVersionAuth : kFrameVersion);
    out.append(static_cast<char>(plane == kNetB ? 1 : 0));
    out.append(static_cast<char>(heartbeat ? kKindHeartbeat : kKindData));
    appendU32(&out, static_cast<quint32>(body.size()));
    appendU64(&out, sequence);
    out.append(body);
    if (authenticated) {
        const QByteArray mac =
            QMessageAuthenticationCode::hash(out, authSecret, QCryptographicHash::Sha256);
        out.append(mac);
    }
    return out;
}

FrameStatus FrameCodec::decodeFrame(const QByteArray& bytes,
                                    int offset,
                                    Frame* frame,
                                    int* consumed,
                                    const QByteArray& authSecret) {
    const int avail = bytes.size() - offset;
    if (offset < 0 || avail < kFrameHeaderBytes) {
        return kFrameNeedMore;
    }
    const char* p = bytes.constData() + offset;
    const bool requireAuth = !authSecret.isEmpty();
    const quint16 expectedVersion = requireAuth ? kFrameVersionAuth : kFrameVersion;
    if (readU32(p) != kFrameMagic || readU16(p + 4) != expectedVersion) {
        return kFrameBad;
    }
    const quint8 plane = static_cast<quint8>(p[6]);
    const quint8 kind = static_cast<quint8>(p[7]);
    const quint32 length = readU32(p + 8);
    if (plane > 1 || (kind != kKindData && kind != kKindHeartbeat)) {
        return kFrameBad;
    }
    if (length > static_cast<quint32>(kFrameMaxBodyBytes)) {
        return kFrameBad;
    }
    if (kind == kKindHeartbeat && length != 0) {
        return kFrameBad;
    }
    const int payloadEnd = kFrameHeaderBytes + static_cast<int>(length);
    const int total = payloadEnd + (requireAuth ? kFrameHmacBytes : 0);
    if (avail < total) {
        return kFrameNeedMore;
    }
    if (requireAuth) {
        const QByteArray signedPart = QByteArray::fromRawData(p, payloadEnd);
        const QByteArray expectedMac =
            QMessageAuthenticationCode::hash(signedPart, authSecret, QCryptographicHash::Sha256);
        if (expectedMac.size() != kFrameHmacBytes ||
            !constantTimeEqual(p + payloadEnd, expectedMac.constData(), kFrameHmacBytes)) {
            return kFrameBad;
        }
    }
    frame->plane = (plane == 0) ? kNetA : kNetB;
    frame->heartbeat = kind == kKindHeartbeat;
    frame->sequence = readU64(p + 12);
    frame->body = bytes.mid(offset + kFrameHeaderBytes, static_cast<int>(length));
    *consumed = total;
    return kFrameOk;
}

FrameStatus FrameCodec::decodeFrame(const QByteArray& bytes,
                                    Frame* frame,
                                    int* consumed,
                                    const QByteArray& authSecret) {
    return decodeFrame(bytes, 0, frame, consumed, authSecret);
}

bool FrameCodec::encodeBody(const Message& message, QByteArray* body) {
    const QByteArray from = message.fromProcess.toUtf8();
    const QByteArray to = message.toProcess.toUtf8();
    const QStringList names = message.endpoint.fieldNames();
    if (from.size() > kShortFieldLimit || to.size() > kShortFieldLimit ||
        names.size() > kShortFieldLimit) {
        return false;
    }
    if (message.payload.size() > kFrameMaxBodyBytes) {
        return false;
    }
    QByteArray out;
    appendShortBytes(&out, from);
    appendShortBytes(&out, to);
    out.append(static_cast<char>(names.size()));
    for (int i = 0; i < names.size(); ++i) {
        const QByteArray name = names.at(i).toUtf8();
        if (name.size() > kShortFieldLimit) {
            return false;
        }
        appendShortBytes(&out, name);
    }
    appendU32(&out, static_cast<quint32>(message.payload.size()));
    out.append(message.payload);
    if (out.size() > kFrameMaxBodyBytes) {
        return false;
    }
    *body = out;
    return true;
}

bool FrameCodec::decodeBody(const QByteArray& body, Message* message) {
    int pos = 0;
    QByteArray from;
    QByteArray to;
    if (!readShortBytes(body, &pos, &from) || !readShortBytes(body, &pos, &to)) {
        return false;
    }
    if (pos >= body.size()) {
        return false;
    }
    const int count = static_cast<quint8>(body.at(pos));
    pos += 1;
    NodeEndpoint endpoint;
    for (int i = 0; i < count; ++i) {
        QByteArray name;
        if (!readShortBytes(body, &pos, &name)) {
            return false;
        }
        // 未知字段名说明对端版本不同或报文损坏，整帧拒收。
        if (!endpoint.addField(QString::fromUtf8(name))) {
            return false;
        }
    }
    if (body.size() - pos < 4) {
        return false;
    }
    const quint32 payloadSize = readU32(body.constData() + pos);
    pos += 4;
    if (static_cast<qint64>(body.size() - pos) != static_cast<qint64>(payloadSize)) {
        return false;
    }
    message->fromProcess = QString::fromUtf8(from);
    message->toProcess = QString::fromUtf8(to);
    message->endpoint = endpoint;
    message->payload = body.mid(pos);
    return true;
}

}  // namespace netbus
}  // namespace arp
