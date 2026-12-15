#include "arp/core/binary_codec.h"

// Qt 5.15 的 qfloat16.h（由 QtEndian 间接引入）遗漏 <limits>，在 GCC 11+ 下需先显式包含。
#include <limits>

#include <QtCore/QtEndian>

#include <cstring>

namespace arp {
namespace core {

BinaryWriter::BinaryWriter(int reserveBytes) : m_buf()
{
    if (reserveBytes > 0) {
        m_buf.reserve(reserveBytes);
    }
}

void BinaryWriter::writeBool(bool value)
{
    writeU8(value ? static_cast<quint8>(1u) : static_cast<quint8>(0u));
}

void BinaryWriter::writeU8(quint8 value)
{
    m_buf.append(static_cast<char>(value));
}

void BinaryWriter::writeU16(quint16 value)
{
    uchar raw[2];
    qToBigEndian<quint16>(value, raw);
    m_buf.append(reinterpret_cast<const char*>(raw), 2);
}

void BinaryWriter::writeI32(qint32 value)
{
    writeU32(static_cast<quint32>(value));
}

void BinaryWriter::writeU32(quint32 value)
{
    uchar raw[4];
    qToBigEndian<quint32>(value, raw);
    m_buf.append(reinterpret_cast<const char*>(raw), 4);
}

void BinaryWriter::writeI64(qint64 value)
{
    writeU64(static_cast<quint64>(value));
}

void BinaryWriter::writeU64(quint64 value)
{
    uchar raw[8];
    qToBigEndian<quint64>(value, raw);
    m_buf.append(reinterpret_cast<const char*>(raw), 8);
}

void BinaryWriter::writeDouble(double value)
{
    quint64 bits = 0;
    static_assert(sizeof(double) == sizeof(quint64), "IEEE-754 double must be 64-bit");
    std::memcpy(&bits, &value, sizeof(bits));
    writeU64(bits);
}

void BinaryWriter::writeRaw(const char* data, int len)
{
    if (data != nullptr && len > 0) {
        m_buf.append(data, len);
    }
}

void BinaryWriter::writeBytes(const QByteArray& bytes)
{
    writeU32(static_cast<quint32>(bytes.size()));
    if (!bytes.isEmpty()) {
        m_buf.append(bytes);
    }
}

void BinaryWriter::writeString(const QString& text)
{
    writeBytes(text.toUtf8());
}

void BinaryWriter::writeStringList(const QStringList& list)
{
    writeU32(static_cast<quint32>(list.size()));
    for (int i = 0; i < list.size(); ++i) {
        writeString(list.at(i));
    }
}

const QByteArray& BinaryWriter::bytes() const
{
    return m_buf;
}

QByteArray BinaryWriter::takeBytes()
{
    QByteArray out;
    out.swap(m_buf);
    return out;
}

BinaryReader::BinaryReader(const QByteArray& bytes) : m_buf(bytes), m_pos(0), m_ok(true) {}

bool BinaryReader::ok() const
{
    return m_ok;
}

bool BinaryReader::atEnd() const
{
    return m_ok && m_pos == m_buf.size();
}

int BinaryReader::position() const
{
    return m_pos;
}

int BinaryReader::remaining() const
{
    return m_ok ? (m_buf.size() - m_pos) : 0;
}

void BinaryReader::fail()
{
    m_ok = false;
}

bool BinaryReader::requireBytes(int count)
{
    if (!m_ok || count < 0 || count > (m_buf.size() - m_pos)) {
        m_ok = false;
        return false;
    }
    return true;
}

bool BinaryReader::readBool(bool* out)
{
    quint8 v = 0;
    if (!readU8(&v) || v > 1u) {
        m_ok = false;
        return false;
    }
    if (out != nullptr) {
        *out = (v != 0u);
    }
    return true;
}

bool BinaryReader::readU8(quint8* out)
{
    if (!requireBytes(1)) {
        return false;
    }
    const quint8 v = static_cast<quint8>(m_buf.at(m_pos));
    m_pos += 1;
    if (out != nullptr) {
        *out = v;
    }
    return true;
}

bool BinaryReader::readU16(quint16* out)
{
    if (!requireBytes(2)) {
        return false;
    }
    const quint16 v =
        qFromBigEndian<quint16>(reinterpret_cast<const uchar*>(m_buf.constData() + m_pos));
    m_pos += 2;
    if (out != nullptr) {
        *out = v;
    }
    return true;
}

bool BinaryReader::readI32(qint32* out)
{
    quint32 u = 0;
    if (!readU32(&u)) {
        return false;
    }
    if (out != nullptr) {
        *out = static_cast<qint32>(u);
    }
    return true;
}

bool BinaryReader::readU32(quint32* out)
{
    if (!requireBytes(4)) {
        return false;
    }
    const quint32 v =
        qFromBigEndian<quint32>(reinterpret_cast<const uchar*>(m_buf.constData() + m_pos));
    m_pos += 4;
    if (out != nullptr) {
        *out = v;
    }
    return true;
}

bool BinaryReader::readI64(qint64* out)
{
    quint64 u = 0;
    if (!readU64(&u)) {
        return false;
    }
    if (out != nullptr) {
        *out = static_cast<qint64>(u);
    }
    return true;
}

bool BinaryReader::readU64(quint64* out)
{
    if (!requireBytes(8)) {
        return false;
    }
    const quint64 v =
        qFromBigEndian<quint64>(reinterpret_cast<const uchar*>(m_buf.constData() + m_pos));
    m_pos += 8;
    if (out != nullptr) {
        *out = v;
    }
    return true;
}

bool BinaryReader::readDouble(double* out)
{
    quint64 bits = 0;
    if (!readU64(&bits)) {
        return false;
    }
    double v = 0.0;
    static_assert(sizeof(double) == sizeof(quint64), "IEEE-754 double must be 64-bit");
    std::memcpy(&v, &bits, sizeof(v));
    if (out != nullptr) {
        *out = v;
    }
    return true;
}

bool BinaryReader::readCount(quint32 maxCount, int minBytesPerItem, quint32* out)
{
    quint32 count = 0;
    if (!readU32(&count)) {
        return false;
    }
    if (count > maxCount) {
        m_ok = false;
        return false;
    }
    if (minBytesPerItem > 0) {
        const quint64 needed =
            static_cast<quint64>(count) * static_cast<quint64>(minBytesPerItem);
        if (needed > static_cast<quint64>(remaining())) {
            m_ok = false;
            return false;
        }
    }
    if (out != nullptr) {
        *out = count;
    }
    return true;
}

bool BinaryReader::readBytes(quint32 maxBytes, QByteArray* out)
{
    quint32 len = 0;
    if (!readU32(&len)) {
        return false;
    }
    if (len > maxBytes || len > static_cast<quint32>(remaining())) {
        m_ok = false;
        return false;
    }
    const QByteArray slice(m_buf.constData() + m_pos, static_cast<int>(len));
    m_pos += static_cast<int>(len);
    if (out != nullptr) {
        *out = slice;
    }
    return true;
}

bool BinaryReader::readString(QString* out, quint32 maxBytes)
{
    QByteArray utf8;
    if (!readBytes(maxBytes, &utf8)) {
        return false;
    }
    if (out != nullptr) {
        *out = QString::fromUtf8(utf8.constData(), utf8.size());
    }
    return true;
}

bool BinaryReader::readStringList(QStringList* out, quint32 maxItems)
{
    quint32 count = 0;
    if (!readCount(maxItems, 4, &count)) {
        return false;
    }
    QStringList list;
    list.reserve(static_cast<int>(count));
    for (quint32 i = 0; i < count; ++i) {
        QString item;
        if (!readString(&item)) {
            return false;
        }
        list.append(item);
    }
    if (out != nullptr) {
        *out = list;
    }
    return true;
}

}  // namespace core
}  // namespace arp
