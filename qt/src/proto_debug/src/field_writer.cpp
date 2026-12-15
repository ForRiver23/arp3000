#include "field_writer.h"

#include <cstring>

namespace arp {
namespace proto_debug {

FieldWriter::FieldWriter(const QString& protocol, const QByteArray& frame)
    : m_frame(frame), m_failed(false) {
    m_result.protocol = protocol;
}

int FieldWriter::byteAt(int offset) const {
    if (offset < 0 || offset >= m_frame.size()) {
        return 0;
    }
    return static_cast<quint8>(m_frame.at(offset));
}

int FieldWriter::u16le(int offset) const { return byteAt(offset) | (byteAt(offset + 1) << 8); }

int FieldWriter::u16be(int offset) const { return (byteAt(offset) << 8) | byteAt(offset + 1); }

int FieldWriter::s16le(int offset) const {
    return static_cast<qint16>(static_cast<quint16>(u16le(offset)));
}

quint32 FieldWriter::u32le(int offset) const {
    return static_cast<quint32>(u16le(offset)) | (static_cast<quint32>(u16le(offset + 2)) << 16);
}

quint32 FieldWriter::u32be(int offset) const {
    return (static_cast<quint32>(u16be(offset)) << 16) | static_cast<quint32>(u16be(offset + 2));
}

qint32 FieldWriter::s32le(int offset) const { return static_cast<qint32>(u32le(offset)); }

float FieldWriter::f32le(int offset) const {
    const quint32 bits = u32le(offset);
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

void FieldWriter::add(int level, int offset, int length, const QString& name,
                      const QString& value) {
    FrameField field;
    field.level = level;
    field.offset = offset;
    field.length = length;
    field.name = name;
    field.value = value;
    m_result.fields.append(field);
}

bool FieldWriter::need(int offset, int length, const QString& what) {
    return needIn(offset, length, m_frame.size(), what);
}

bool FieldWriter::needIn(int offset, int length, int end, const QString& what) {
    if (m_failed) {
        return false;
    }
    const int limit = qBound(0, end, m_frame.size());
    if (offset >= 0 && length >= 0 && offset <= limit && length <= limit - offset) {
        return true;
    }
    const int left = qMax(0, limit - qMax(0, offset));
    fail(qBound(0, offset, limit),
         tr("%1不完整：要 %2 字节，只剩 %3 字节").arg(what).arg(length).arg(left));
    return false;
}

void FieldWriter::fail(int offset, const QString& reason) {
    if (m_failed) {
        return;
    }
    m_failed = true;
    m_result.errorOffset = offset;
    m_result.error = reason;
    const int start = qBound(0, offset, m_frame.size());
    add(0, start, m_frame.size() - start, tr("解析失败"), reason);
}

FrameFields FieldWriter::result() const {
    FrameFields out = m_result;
    out.ok = !m_failed;
    return out;
}

QString FieldWriter::hexByte(int value) {
    return QStringLiteral("%1H").arg(value & 0xFF, 2, 16, QLatin1Char('0')).toUpper();
}

QString FieldWriter::hexWord(int value) {
    return QStringLiteral("%1H").arg(value & 0xFFFF, 4, 16, QLatin1Char('0')).toUpper();
}

QString FieldWriter::hexBytes(const QByteArray& bytes) { return formatHex(bytes); }

}  // namespace proto_debug
}  // namespace arp
