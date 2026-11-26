#ifndef ARP_PROTOCOL_BER_CODEC_H
#define ARP_PROTOCOL_BER_CODEC_H

#include "arp/protocol/export.h"

#include "arp/protocol/cxx11.h"

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtCore/QVector>
#include <QtGlobal>

namespace arp {
namespace protocol {

// ASN.1 BER 标签类别（高两位）。
enum BerClass {
    BerUniversal = 0,
    BerApplication = 1,
    BerContext = 2,
    BerPrivate = 3
};

// 解析深度上限，防止畸形嵌套报文造成栈溢出。
const int kBerMaxDepth = 32;

// 解析后的一个 BER 节点。构造类型（constructed=true）同时保留原始载荷字节与子节点列表。
struct ARP_PROTOCOL_EXPORT BerNode {
    quint8 tagClass;
    bool constructed;
    quint32 tagNumber;
    quint8 rawFirstTag;
    QByteArray rawValue;
    QVector<BerNode> children;

    BerNode()
        : tagClass(BerUniversal)
        , constructed(false)
        , tagNumber(0)
        , rawFirstTag(0)
    {
    }

    bool isUniversal(quint32 number) const
    {
        return tagClass == BerUniversal && tagNumber == number;
    }

    bool isApplication(quint32 number) const
    {
        return tagClass == BerApplication && tagNumber == number;
    }

    bool isContext(quint32 number) const
    {
        return tagClass == BerContext && tagNumber == number;
    }

    bool asBool(bool* out) const;
    bool asInt64(qint64* out) const;
    bool asUint64(quint64* out) const;
    // 支持 MMS 浮点编码（1 字节指数宽度 + IEEE-754 大端 4/8 字节）以及裸 4 字节大端浮点。
    bool asFloat32(double* out) const;
    QString asVisibleString() const;
    bool asBitString(QByteArray* bits, int* unusedBits) const;
    // 取 BER BitString 中第 bitIndex 位（0 起，大端最高位为 bit 0）。
    bool bitAt(int bitIndex) const;
    // 解析 IEC 61850 8 字节 UtcTime（4 字节秒 + 3 字节小数秒 + 1 字节 TimeQuality）为 Unix 毫秒。
    bool asUtcTimeMs(qint64* outMs) const;

    const BerNode* findContext(quint32 number) const;
    const BerNode* findChild(quint8 cls, quint32 number) const;
    // 按 1 起子节点下标路径逐层定位（与 NS3000-S MMSLEVEL/STVALLEVEL/QLEVEL/TLEVEL 一致）。
    const BerNode* nodeAtPath(const QVector<int>& oneBasedPath) const;
};

// ASN.1 BER 解码器：支持短/长标签、定长短/长形式与不定长（0x80 ... 0x00 0x00）。
class ARP_PROTOCOL_EXPORT BerReader {
public:
    static bool decode(const QByteArray& bytes, BerNode* out, int* consumed = nullptr);
    static bool decodeAll(const QByteArray& bytes, QVector<BerNode>* out);
};

// ASN.1 BER 编码工具。
class ARP_PROTOCOL_EXPORT BerWriter {
public:
    static QByteArray encodeTag(quint8 tagClass, bool constructed, quint32 tagNumber);
    static QByteArray encodeLength(int length);
    static QByteArray encodeTlv(quint8 tagClass, bool constructed, quint32 tagNumber,
                                const QByteArray& content);
    static QByteArray encodeContextPrimitive(quint32 tagNumber, const QByteArray& content);
    static QByteArray encodeContextConstructed(quint32 tagNumber, const QByteArray& content);
    static QByteArray encodeSequence(const QByteArray& content);
    static QByteArray encodeInteger(qint64 value);
    static QByteArray encodeIntegerBytes(qint64 value);
    static QByteArray encodeUnsignedBytes(quint64 value);
    static QByteArray encodeBoolBytes(bool value);
    static QByteArray encodeBitStringBytes(const QByteArray& bits, int unusedBits);
    static QByteArray encodeFloat32Bytes(float value);
    static QByteArray encodeOidBytes(const QVector<quint32>& arcs);
    static QByteArray encodeUtcTimeBytes(qint64 epochMs, quint8 quality = 0x0A);
};

// NS3000-S 61850 路径格式（VARASSOCTABLE61850.MMSLEVEL 与 SOEASSOCTABLE61850.*LEVEL）：
// "<L0>,<L1>[,M1,M2,...]"，其中前两项按 16 位低/高字节合成 1 起 FCDA 序号 (L0 + (L1 << 8))，
// 后续各项为该 FCDA 构造体内的 1 起子成员下标。
struct Iec61850LevelPath {
    int fcdaIndex0;
    QVector<int> memberPath;
    bool valid;

    Iec61850LevelPath()
        : fcdaIndex0(-1)
        , valid(false)
    {
    }
};

ARP_PROTOCOL_EXPORT bool parseIec61850LevelPath(const QString& levelText, Iec61850LevelPath* out);

}  // namespace protocol
}  // namespace arp

#endif
