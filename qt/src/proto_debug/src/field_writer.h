#ifndef ARP_PROTO_DEBUG_FIELD_WRITER_H
#define ARP_PROTO_DEBUG_FIELD_WRITER_H

#include "arp/proto_debug/frame_fields.h"

#include <QCoreApplication>
#include <QString>

namespace arp {
namespace proto_debug {

// 逐字段解析的公共部分：按偏移取字节、记一项、字节不够时记下失败位置。各规约的解析函数共用。
class FieldWriter {
    Q_DECLARE_TR_FUNCTIONS(arp::proto_debug::FrameFields)

public:
    FieldWriter(const QString& protocol, const QByteArray& frame);

    int size() const { return m_frame.size(); }
    int byteAt(int offset) const;
    int u16le(int offset) const;
    int u16be(int offset) const;
    int s16le(int offset) const;
    quint32 u32le(int offset) const;
    quint32 u32be(int offset) const;
    qint32 s32le(int offset) const;
    float f32le(int offset) const;

    void add(int level, int offset, int length, const QString& name, const QString& value);
    // 从 offset 起还要 length 字节；不够时记失败（what 写进原因）并返回假。
    bool need(int offset, int length, const QString& what);
    // 在有效载荷上界 end（不含尾部 CRC/CS 校验字节）内从 offset 起还要 length 字节；越过 end 记失败并返回假。
    bool needIn(int offset, int length, int end, const QString& what);
    // 记失败：原因，出错的字节位置。已经失败过的不再改。
    void fail(int offset, const QString& reason);
    bool failed() const { return m_failed; }

    FrameFields result() const;

    // 取值的写法：十进制和十六进制。
    static QString hexByte(int value);
    static QString hexWord(int value);
    static QString hexBytes(const QByteArray& bytes);

    const QByteArray& frame() const { return m_frame; }

private:
    QByteArray m_frame;
    FrameFields m_result;
    bool m_failed;
};

// 各规约的解析（frame_fields.cpp 分派）。
void parseIec104Fields(FieldWriter* writer);
void parseIec103Fields(FieldWriter* writer, bool fromMaster);
void parseModbusTcpFields(FieldWriter* writer, bool request);
void parseModbusRtuFields(FieldWriter* writer, bool request);
void parseCanFields(FieldWriter* writer);
void parseIec61850Fields(FieldWriter* writer);

}  // namespace proto_debug
}  // namespace arp

#endif
