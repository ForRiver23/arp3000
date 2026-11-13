#ifndef ARP_PROTOCOL_BYTE_UTIL_H
#define ARP_PROTOCOL_BYTE_UTIL_H

#include <QtCore/QByteArray>
#include <QtGlobal>

namespace arp {
namespace protocol {

inline void appendByte(QByteArray* out, quint8 value)
{
    out->append(static_cast<char>(value));
}

inline quint8 at8(const QByteArray& bytes, int index)
{
    return static_cast<quint8>(bytes.at(index));
}

inline void appendU16be(QByteArray* out, quint16 value)
{
    appendByte(out, static_cast<quint8>((value >> 8) & 0xFF));
    appendByte(out, static_cast<quint8>(value & 0xFF));
}

inline void appendU16le(QByteArray* out, quint16 value)
{
    appendByte(out, static_cast<quint8>(value & 0xFF));
    appendByte(out, static_cast<quint8>((value >> 8) & 0xFF));
}

inline void appendU32le(QByteArray* out, quint32 value)
{
    appendByte(out, static_cast<quint8>(value & 0xFF));
    appendByte(out, static_cast<quint8>((value >> 8) & 0xFF));
    appendByte(out, static_cast<quint8>((value >> 16) & 0xFF));
    appendByte(out, static_cast<quint8>((value >> 24) & 0xFF));
}

inline quint16 readU16be(const quint8* data)
{
    return static_cast<quint16>((static_cast<quint16>(data[0]) << 8) | data[1]);
}

inline quint16 readU16le(const quint8* data)
{
    return static_cast<quint16>(data[0] | (static_cast<quint16>(data[1]) << 8));
}

inline quint32 readU24le(const quint8* data)
{
    return static_cast<quint32>(data[0])
        | (static_cast<quint32>(data[1]) << 8)
        | (static_cast<quint32>(data[2]) << 16);
}

}  // namespace protocol
}  // namespace arp

#endif
