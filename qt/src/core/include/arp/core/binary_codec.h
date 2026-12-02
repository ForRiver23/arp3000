// 紧凑大端二进制编解码工具（BinaryWriter / BinaryReader）。
// 不依赖 Qt 版本相关的 QDataStream 标签，所有整数与浮点按固定大端字节序编解码，
// 读取侧对长度、元素个数与边界做严格检查，防止畸形输入导致越界或内存放大。

#ifndef ARP_CORE_BINARY_CODEC_H
#define ARP_CORE_BINARY_CODEC_H

#include "arp/core/export.h"

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtGlobal>

namespace arp {
namespace core {

class ARP_CORE_RUNTIME_EXPORT BinaryWriter {
public:
    explicit BinaryWriter(int reserveBytes = 0);

    void writeBool(bool value);
    void writeU8(quint8 value);
    void writeU16(quint16 value);
    void writeI32(qint32 value);
    void writeU32(quint32 value);
    void writeI64(qint64 value);
    void writeU64(quint64 value);
    void writeDouble(double value);
    void writeRaw(const char* data, int len);
    void writeBytes(const QByteArray& bytes);
    void writeString(const QString& text);
    void writeStringList(const QStringList& list);

    const QByteArray& bytes() const;
    QByteArray takeBytes();

private:
    QByteArray m_buf;
};

class ARP_CORE_RUNTIME_EXPORT BinaryReader {
public:
    explicit BinaryReader(const QByteArray& bytes);

    bool ok() const;
    bool atEnd() const;
    int position() const;
    int remaining() const;
    void fail();

    bool readBool(bool* out);
    bool readU8(quint8* out);
    bool readU16(quint16* out);
    bool readI32(qint32* out);
    bool readU32(quint32* out);
    bool readI64(qint64* out);
    bool readU64(quint64* out);
    bool readDouble(double* out);
    bool readCount(quint32 maxCount, int minBytesPerItem, quint32* out);
    bool readBytes(quint32 maxBytes, QByteArray* out);
    bool readString(QString* out, quint32 maxBytes = 4u * 1024u * 1024u);
    bool readStringList(QStringList* out, quint32 maxItems = 65536u);

private:
    bool requireBytes(int count);

    QByteArray m_buf;
    int m_pos;
    bool m_ok;
};

}  // namespace core
}  // namespace arp

#endif  // ARP_CORE_BINARY_CODEC_H
