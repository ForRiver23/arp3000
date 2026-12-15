#include "arp/protocol/modbus_model.h"

#include <QtCore/QTime>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace arp {
namespace protocol {

namespace {

void setError(QString* error, const QString& text)
{
    if (error != nullptr) {
        *error = text;
    }
}

quint16 swapBytes16(quint16 value)
{
    return static_cast<quint16>((value << 8) | (value >> 8));
}

quint16 convertWord16(quint16 value, ModbusByteOrder order)
{
    if (order == ModbusByteOrder::Reverse || order == ModbusByteOrder::Abnormal) {
        return swapBytes16(value);
    }
    return value;
}

quint32 convertWords32(quint16 w0, quint16 w1, ModbusByteOrder order)
{
    quint16 hi = w0;
    quint16 lo = w1;
    switch (order) {
    case ModbusByteOrder::Normal:
        hi = w0;
        lo = w1;
        break;
    case ModbusByteOrder::Reverse:
        hi = swapBytes16(w1);
        lo = swapBytes16(w0);
        break;
    case ModbusByteOrder::Abnormal:
        hi = swapBytes16(w0);
        lo = swapBytes16(w1);
        break;
    case ModbusByteOrder::LowFirst:
        hi = w1;
        lo = w0;
        break;
    }
    return (static_cast<quint32>(hi) << 16) | static_cast<quint32>(lo);
}

void encodeWords32(quint32 bits, ModbusByteOrder order, QVector<quint16>* out)
{
    const quint16 hi = static_cast<quint16>((bits >> 16) & 0xFFFFu);
    const quint16 lo = static_cast<quint16>(bits & 0xFFFFu);
    out->resize(2);
    switch (order) {
    case ModbusByteOrder::Normal:
        (*out)[0] = hi;
        (*out)[1] = lo;
        break;
    case ModbusByteOrder::Reverse:
        (*out)[0] = swapBytes16(lo);
        (*out)[1] = swapBytes16(hi);
        break;
    case ModbusByteOrder::Abnormal:
        (*out)[0] = swapBytes16(hi);
        (*out)[1] = swapBytes16(lo);
        break;
    case ModbusByteOrder::LowFirst:
        (*out)[0] = lo;
        (*out)[1] = hi;
        break;
    }
}

quint64 convertWords64(quint16 w0, quint16 w1, quint16 w2, quint16 w3, ModbusByteOrder order)
{
    quint16 a0 = w0;
    quint16 a1 = w1;
    quint16 a2 = w2;
    quint16 a3 = w3;
    switch (order) {
    case ModbusByteOrder::Normal:
        break;
    case ModbusByteOrder::Reverse:
        a0 = swapBytes16(w3);
        a1 = swapBytes16(w2);
        a2 = swapBytes16(w1);
        a3 = swapBytes16(w0);
        break;
    case ModbusByteOrder::Abnormal:
        a0 = swapBytes16(w0);
        a1 = swapBytes16(w1);
        a2 = swapBytes16(w2);
        a3 = swapBytes16(w3);
        break;
    case ModbusByteOrder::LowFirst:
        a0 = w1;
        a1 = w0;
        a2 = w3;
        a3 = w2;
        break;
    }
    return (static_cast<quint64>(a0) << 48) | (static_cast<quint64>(a1) << 32)
           | (static_cast<quint64>(a2) << 16) | static_cast<quint64>(a3);
}

void encodeWords64(quint64 bits, ModbusByteOrder order, QVector<quint16>* out)
{
    const quint16 w0 = static_cast<quint16>((bits >> 48) & 0xFFFFu);
    const quint16 w1 = static_cast<quint16>((bits >> 32) & 0xFFFFu);
    const quint16 w2 = static_cast<quint16>((bits >> 16) & 0xFFFFu);
    const quint16 w3 = static_cast<quint16>(bits & 0xFFFFu);
    out->resize(4);
    switch (order) {
    case ModbusByteOrder::Reverse:
        (*out)[0] = swapBytes16(w3);
        (*out)[1] = swapBytes16(w2);
        (*out)[2] = swapBytes16(w1);
        (*out)[3] = swapBytes16(w0);
        break;
    case ModbusByteOrder::Abnormal:
        (*out)[0] = swapBytes16(w0);
        (*out)[1] = swapBytes16(w1);
        (*out)[2] = swapBytes16(w2);
        (*out)[3] = swapBytes16(w3);
        break;
    case ModbusByteOrder::LowFirst:
        (*out)[0] = w1;
        (*out)[1] = w0;
        (*out)[2] = w3;
        (*out)[3] = w2;
        break;
    case ModbusByteOrder::Normal:
        (*out)[0] = w0;
        (*out)[1] = w1;
        (*out)[2] = w2;
        (*out)[3] = w3;
        break;
    }
}

quint32 convertBcdToDecimal(quint16 value, bool* validOut)
{
    quint32 result = 0;
    quint32 multiplier = 1;
    quint16 cur = value;
    while (cur > 0) {
        const quint8 digit = static_cast<quint8>(cur & 0x0Fu);
        if (digit > 9u) {
            if (validOut != nullptr) {
                *validOut = false;
            }
            return 0;
        }
        result += static_cast<quint32>(digit) * multiplier;
        multiplier *= 10u;
        cur = static_cast<quint16>(cur >> 4);
    }
    if (validOut != nullptr) {
        *validOut = true;
    }
    return result;
}

QVector<quint8> arrangeBitSliceBytes(const quint16* rawData, int rawCount, ModbusByteOrder order)
{
    QVector<quint16> words;
    words.reserve(rawCount);
    for (int i = 0; i < rawCount; ++i) {
        words.append(rawData[i]);
    }
    switch (order) {
    case ModbusByteOrder::Reverse:
        std::reverse(words.begin(), words.end());
        for (int i = 0; i < words.size(); ++i) {
            words[i] = swapBytes16(words.at(i));
        }
        break;
    case ModbusByteOrder::Abnormal:
        for (int i = 0; i < words.size(); ++i) {
            words[i] = swapBytes16(words.at(i));
        }
        break;
    case ModbusByteOrder::LowFirst:
        for (int i = 0; i + 1 < words.size(); i += 2) {
            const quint16 tmp = words.at(i);
            words[i] = words.at(i + 1);
            words[i + 1] = tmp;
        }
        break;
    case ModbusByteOrder::Normal:
        break;
    }
    QVector<quint8> bytes;
    bytes.reserve(words.size() * 2);
    for (int i = 0; i < words.size(); ++i) {
        bytes.append(static_cast<quint8>((words.at(i) >> 8) & 0xFFu));
        bytes.append(static_cast<quint8>(words.at(i) & 0xFFu));
    }
    return bytes;
}

double extractBitSliceValue(const QVector<quint8>& arrangedBytes, const ModbusBitSlice& field)
{
    quint64 value = 0;
    const int byteCount = arrangedBytes.size();
    for (quint8 bitOffset = 0; bitOffset < field.bitWidth; ++bitOffset) {
        const quint32 absoluteBit = static_cast<quint32>(field.startBit) + bitOffset;
        const int byteIndexFromLsb = static_cast<int>(absoluteBit / 8u);
        const int bitInByte = static_cast<int>(absoluteBit % 8u);
        const int byteIndex = byteCount - 1 - byteIndexFromLsb;
        const quint8 bitVal =
            static_cast<quint8>((arrangedBytes.at(byteIndex) >> bitInByte) & 0x01u);
        value |= (static_cast<quint64>(bitVal) << bitOffset);
    }
    return static_cast<double>(value);
}

QString stripParamXmlTags(const QString& text)
{
    QString s = text.trimmed();
    if (s.startsWith(QLatin1String("<param>"), Qt::CaseInsensitive)
        && s.endsWith(QLatin1String("</param>"), Qt::CaseInsensitive)) {
        s = s.mid(7, s.size() - 15).trimmed();
    }
    return s;
}

bool parseUnsignedStrict(const QString& text, int base, quint64 maxVal, quint64* out)
{
    const QString s = text.trimmed();
    if (s.isEmpty()) {
        return false;
    }
    if (s.startsWith(QLatin1Char('+')) || s.startsWith(QLatin1Char('-'))) {
        return false;
    }
    // 按现场参数约定不带 0x 前缀；16 进制直接写十六进制数字，10 进制只接受 0-9。
    if (s.startsWith(QLatin1String("0x"), Qt::CaseInsensitive)) {
        return false;
    }
    bool ok = false;
    const qulonglong val = s.toULongLong(&ok, base);
    if (!ok || val > maxVal) {
        return false;
    }
    if (out != nullptr) {
        *out = static_cast<quint64>(val);
    }
    return true;
}

bool parseU8(const QString& text, int base, quint8* out)
{
    quint64 v = 0;
    if (!parseUnsignedStrict(text, base, 0xFFu, &v)) {
        return false;
    }
    *out = static_cast<quint8>(v);
    return true;
}

bool parseU16(const QString& text, int base, quint16* out)
{
    quint64 v = 0;
    if (!parseUnsignedStrict(text, base, 0xFFFFu, &v)) {
        return false;
    }
    *out = static_cast<quint16>(v);
    return true;
}

bool parseU32Hex(const QString& text, quint32* out)
{
    quint64 v = 0;
    if (!parseUnsignedStrict(text, 16, 0xFFFFFFFFull, &v)) {
        return false;
    }
    *out = static_cast<quint32>(v);
    return true;
}

ModbusByteOrder byteOrderOfParam(quint16 param)
{
    switch (param & 0xFFu) {
    case 1:
        return ModbusByteOrder::Reverse;
    case 2:
        return ModbusByteOrder::Abnormal;
    case 3:
        return ModbusByteOrder::LowFirst;
    default:
        return ModbusByteOrder::Normal;
    }
}

quint16 protocolMaxReadCount(quint8 fc)
{
    if (fc == 1 || fc == 2) {
        return 2000;
    }
    return 125;
}

quint32 maxBitFieldValue(quint8 bitWidth)
{
    if (bitWidth >= 32u) {
        return 0xFFFFFFFFu;
    }
    return (1u << bitWidth) - 1u;
}

bool parseBitSliceTelemetryFields(const QString& token, quint16 registerCount,
                                  QVector<ModbusBitSlice>* out, QString* error)
{
    if (token.size() <= 2
        || (token.at(0) != QLatin1Char('A') && token.at(0) != QLatin1Char('a'))
        || (token.at(1) != QLatin1Char('|') && token.at(1) != QLatin1Char('@'))) {
        setError(error,
                 QStringLiteral("A类型配置格式错误，需使用 A|起始位:长度|... 或 A@步长|起始位:长度|... 语法"));
        return false;
    }
    const quint32 totalBits = static_cast<quint32>(registerCount) * 16u;
    if (totalBits == 0) {
        setError(error, QStringLiteral("A类型配置错误：寄存器数量必须大于0"));
        return false;
    }

    quint32 repeatStrideBits = 0;
    QString slicesExpr;
    if (token.at(1) == QLatin1Char('|')) {
        slicesExpr = token.mid(2);
    } else {
        const int sep = token.indexOf(QLatin1Char('|'), 2);
        if (sep < 0 || sep == 2) {
            setError(error,
                     QStringLiteral("A类型重复模板格式错误，需使用 A@步长|起始位:长度|... 语法"));
            return false;
        }
        quint64 strideVal = 0;
        if (!parseUnsignedStrict(token.mid(2, sep - 2), 10, 0xFFFFFFFFull, &strideVal)
            || strideVal == 0) {
            setError(error, QStringLiteral("A类型重复模板错误：步长必须为大于0的十进制整数"));
            return false;
        }
        repeatStrideBits = static_cast<quint32>(strideVal);
        if (repeatStrideBits > totalBits) {
            setError(error, QStringLiteral("A类型重复模板错误：步长超过当前读取总位数"));
            return false;
        }
        if ((totalBits % repeatStrideBits) != 0u) {
            setError(error, QStringLiteral("A类型重复模板错误：总位数必须是重复步长的整数倍"));
            return false;
        }
        slicesExpr = token.mid(sep + 1);
    }

    const quint32 limitBits = repeatStrideBits > 0 ? repeatStrideBits : totalBits;
    const QStringList segments = slicesExpr.split(QLatin1Char('|'));
    QVector<ModbusBitSlice> fields;
    for (int i = 0; i < segments.size(); ++i) {
        const QString& seg = segments.at(i);
        if (seg.isEmpty()) {
            setError(error, QStringLiteral("A类型配置错误：位段不能为空"));
            return false;
        }
        const int colon = seg.indexOf(QLatin1Char(':'));
        if (colon <= 0 || colon == seg.size() - 1
            || seg.indexOf(QLatin1Char(':'), colon + 1) >= 0) {
            setError(error, QStringLiteral("A类型配置错误，位段需使用 起始位:长度 格式：%1").arg(seg));
            return false;
        }
        quint64 startBit = 0;
        quint64 bitWidth = 0;
        if (!parseUnsignedStrict(seg.left(colon), 10, 0xFFFFu, &startBit)
            || !parseUnsignedStrict(seg.mid(colon + 1), 10, 32u, &bitWidth) || bitWidth == 0) {
            setError(error, QStringLiteral("A类型配置错误：位宽必须在 1..32 之间：%1").arg(seg));
            return false;
        }
        if (startBit >= limitBits || startBit + bitWidth > limitBits) {
            setError(error, QStringLiteral("A类型配置错误：位段越界：%1").arg(seg));
            return false;
        }
        for (int j = 0; j < fields.size(); ++j) {
            const quint32 b0 = fields.at(j).startBit;
            const quint32 e0 = b0 + fields.at(j).bitWidth;
            if (!(startBit + bitWidth <= b0 || e0 <= startBit)) {
                setError(error, QStringLiteral("A类型配置错误：位段存在重叠：%1").arg(seg));
                return false;
            }
        }
        fields.append(ModbusBitSlice(static_cast<quint16>(startBit), static_cast<quint8>(bitWidth)));
    }
    if (fields.isEmpty()) {
        setError(error, QStringLiteral("A类型配置错误：至少需要一个位段"));
        return false;
    }
    if (repeatStrideBits == 0) {
        *out = fields;
        return true;
    }
    const quint32 repeatCount = totalBits / repeatStrideBits;
    QVector<ModbusBitSlice> expanded;
    expanded.reserve(fields.size() * static_cast<int>(repeatCount));
    for (quint32 r = 0; r < repeatCount; ++r) {
        const quint32 baseBit = r * repeatStrideBits;
        for (int i = 0; i < fields.size(); ++i) {
            expanded.append(ModbusBitSlice(
                static_cast<quint16>(baseBit + fields.at(i).startBit), fields.at(i).bitWidth));
        }
    }
    *out = expanded;
    return true;
}

bool parseYkbField(const QString& token, ModbusBitSlice* out, QString* error)
{
    if (token.isEmpty()) {
        setError(error, QStringLiteral("YKB位/域定义不能为空"));
        return false;
    }
    const int pipePos = token.indexOf(QLatin1Char('|'));
    const int colonPos = token.indexOf(QLatin1Char(':'));
    if (pipePos >= 0 && colonPos >= 0) {
        setError(error, QStringLiteral("YKB位/域定义格式错误，只允许 bit 或 起始bit|位宽 语法"));
        return false;
    }
    quint64 startBit = 0;
    quint64 bitWidth = 1;
    if (pipePos >= 0 || colonPos >= 0) {
        const int sep = pipePos >= 0 ? pipePos : colonPos;
        const QChar ch = pipePos >= 0 ? QLatin1Char('|') : QLatin1Char(':');
        if (sep == 0 || sep == token.size() - 1 || token.indexOf(ch, sep + 1) >= 0) {
            setError(error, QStringLiteral("YKB位/域定义格式错误，需使用 起始bit|位宽 语法：%1").arg(token));
            return false;
        }
        if (!parseUnsignedStrict(token.left(sep), 10, 0xFFFFu, &startBit)
            || !parseUnsignedStrict(token.mid(sep + 1), 10, 16u, &bitWidth) || bitWidth == 0) {
            setError(error, QStringLiteral("YKB位宽必须在 1..16 之间：%1").arg(token));
            return false;
        }
    } else {
        if (!parseUnsignedStrict(token, 10, 0xFFFFu, &startBit)) {
            setError(error, QStringLiteral("YKB位偏移格式错误：%1").arg(token));
            return false;
        }
    }
    *out = ModbusBitSlice(static_cast<quint16>(startBit), static_cast<quint8>(bitWidth));
    return true;
}

bool parseYtbField(const QString& token, ModbusBitSlice* out, QString* error)
{
    if (token.size() <= 2
        || (token.at(0) != QLatin1Char('A') && token.at(0) != QLatin1Char('a'))
        || token.at(1) != QLatin1Char('|')) {
        setError(error, QStringLiteral("YTB位域定义格式错误，需使用 A|起始位:位宽 语法"));
        return false;
    }
    const QString expr = token.mid(2);
    if (expr.isEmpty() || expr.indexOf(QLatin1Char('|')) >= 0) {
        setError(error, QStringLiteral("YTB仅支持单个位域定义，需使用 A|起始位:位宽 语法"));
        return false;
    }
    const int colon = expr.indexOf(QLatin1Char(':'));
    if (colon <= 0 || colon == expr.size() - 1 || expr.indexOf(QLatin1Char(':'), colon + 1) >= 0) {
        setError(error, QStringLiteral("YTB位域定义格式错误，需使用 A|起始位:位宽 语法"));
        return false;
    }
    quint64 startBit = 0;
    quint64 bitWidth = 0;
    if (!parseUnsignedStrict(expr.left(colon), 10, 0xFFFFu, &startBit)
        || !parseUnsignedStrict(expr.mid(colon + 1), 10, 16u, &bitWidth) || bitWidth == 0) {
        setError(error, QStringLiteral("YTB位宽必须在 1..16 之间：%1").arg(token));
        return false;
    }
    *out = ModbusBitSlice(static_cast<quint16>(startBit), static_cast<quint8>(bitWidth));
    return true;
}

bool bitRangeOverlaps(quint16 regA, quint16 bitOffA, quint8 widthA,
                      quint16 regB, quint16 bitOffB, quint8 widthB)
{
    const quint64 absStartA = static_cast<quint64>(regA) * 16ull + bitOffA;
    const quint64 absEndA = absStartA + widthA;
    const quint64 absStartB = static_cast<quint64>(regB) * 16ull + bitOffB;
    const quint64 absEndB = absStartB + widthB;
    return !(absEndA <= absStartB || absEndB <= absStartA);
}

bool hasBitWriteOverlap(const ModbusUnitModel& model, quint16 regAddr, const ModbusBitSlice& slice)
{
    for (int i = 0; i < model.ykbRules.size(); ++i) {
        const ModbusYkbRule& r = model.ykbRules.at(i);
        const quint16 addrOn = static_cast<quint16>(r.regAddr + r.onAddrOffset);
        const quint16 addrOff = static_cast<quint16>(r.regAddr + r.offAddrOffset);
        if (bitRangeOverlaps(regAddr, slice.startBit, slice.bitWidth, addrOn, r.bitOffset, r.bitWidth)
            || bitRangeOverlaps(regAddr, slice.startBit, slice.bitWidth, addrOff, r.bitOffset,
                                r.bitWidth)) {
            return true;
        }
    }
    for (int i = 0; i < model.ytbRules.size(); ++i) {
        const ModbusYtbRule& r = model.ytbRules.at(i);
        if (bitRangeOverlaps(regAddr, slice.startBit, slice.bitWidth, r.regAddr, r.bitOffset,
                             r.bitWidth)) {
            return true;
        }
    }
    return false;
}

quint16 calculateYxDecodedPoints(quint8 fc, quint16 count, ModbusYxType type)
{
    if (fc == 1 || fc == 2) {
        return count;
    }
    if (type == ModbusYxType::Bit || type == ModbusYxType::BitField) {
        return static_cast<quint16>(count * 16u);
    }
    return count;
}

bool parseYcOrYmRule(const QStringList& values, bool isYm, ModbusUnitModel* model, QString* error)
{
    const int minFields = isYm ? 3 : 4;
    if (values.size() < minFields) {
        setError(error, QStringLiteral("%1参数不完整，至少需要%2个值")
                            .arg(isYm ? QStringLiteral("YM") : QStringLiteral("YC"))
                            .arg(minFields));
        return false;
    }
    quint8 fc = 0;
    quint16 startAddr = 0;
    quint16 count = 0;
    quint16 deviceIndex = 1;
    if (!parseU8(values.at(0), 16, &fc) || (fc != 3 && fc != 4)) {
        setError(error, QStringLiteral("%1功能码必须为 03 或 04：%2")
                            .arg(isYm ? QStringLiteral("YM") : QStringLiteral("YC"), values.at(0)));
        return false;
    }
    if (!parseU16(values.at(1), 16, &startAddr)) {
        setError(error, QStringLiteral("起始地址必须为16进制（不带0x）：%1").arg(values.at(1)));
        return false;
    }
    if (!parseU16(values.at(2), 10, &count) || count == 0) {
        setError(error, QStringLiteral("数量必须为大于0的10进制整数：%1").arg(values.at(2)));
        return false;
    }
    if (values.size() > 3 && !parseU16(values.at(3), 10, &deviceIndex)) {
        setError(error, QStringLiteral("装置内序号必须为10进制整数：%1").arg(values.at(3)));
        return false;
    }

    const QString typeToken = values.size() > 4 ? values.at(4).trimmed() : QStringLiteral("0");
    ModbusYcType dataType = ModbusYcType::Uint16;
    QVector<ModbusBitSlice> bitSlices;
    if (!typeToken.isEmpty()
        && (typeToken.at(0) == QLatin1Char('A') || typeToken.at(0) == QLatin1Char('a'))) {
        if (isYm) {
            setError(error, QStringLiteral("YM不支持A类型位段拆分"));
            return false;
        }
        if (!parseBitSliceTelemetryFields(typeToken, count, &bitSlices, error)) {
            return false;
        }
        dataType = ModbusYcType::BitSlice;
    } else {
        quint8 rawType = 0;
        if (!parseU8(typeToken, 10, &rawType) || rawType > 9) {
            setError(error, QStringLiteral("数据类型超出范围（支持 0..9）：%1").arg(typeToken));
            return false;
        }
        dataType = static_cast<ModbusYcType>(rawType);
    }

    quint16 param = 0;
    quint32 signParam = 0;
    quint32 frameSplitParam = 0;
    if (values.size() > 5 && !parseU16(values.at(5), 16, &param)) {
        setError(error, QStringLiteral("字节序参数必须为16进制：%1").arg(values.at(5)));
        return false;
    }
    if (values.size() > 6 && !parseU32Hex(values.at(6), &signParam)) {
        setError(error, QStringLiteral("符号参数必须为16进制：%1").arg(values.at(6)));
        return false;
    }
    if (values.size() > 7 && !parseU32Hex(values.at(7), &frameSplitParam)) {
        setError(error, QStringLiteral("分解参数必须为16进制：%1").arg(values.at(7)));
        return false;
    }
    if (static_cast<quint32>(startAddr) + static_cast<quint32>(count) > 65536u) {
        setError(error, QStringLiteral("寄存器读取范围超出 65535"));
        return false;
    }

    const ModbusByteOrder byteOrder = byteOrderOfParam(param);
    const quint16 protocolMax = protocolMaxReadCount(fc);
    if (dataType == ModbusYcType::BitSlice) {
        if (frameSplitParam != 0) {
            setError(error, QStringLiteral("A类型暂不支持分解参数"));
            return false;
        }
        if (count > protocolMax) {
            setError(error, QStringLiteral("A类型寄存器数量超过协议单帧上限 %1").arg(protocolMax));
            return false;
        }
        ModbusYcSegment seg;
        seg.functionCode = fc;
        seg.startAddr = startAddr;
        seg.registerCount = count;
        seg.deviceIndex = deviceIndex;
        seg.dataType = dataType;
        seg.byteOrder = byteOrder;
        seg.signParam = signParam;
        seg.decodedPointCount = static_cast<quint16>(bitSlices.size());
        seg.bitSlices = bitSlices;
        model->ycSegments.append(seg);
        return true;
    }

    const quint16 regsPerVal = static_cast<quint16>(modbusYcRegisterWidth(dataType));
    if ((count % regsPerVal) != 0u) {
        setError(error, QStringLiteral("寄存器数量 %1 必须是单值宽度 %2 的整数倍")
                            .arg(count)
                            .arg(regsPerVal));
        return false;
    }

    quint16 maxPerFrame = static_cast<quint16>((frameSplitParam >> 16) & 0xFFFFu);
    const quint16 frameOffset = static_cast<quint16>(frameSplitParam & 0xFFFFu);
    if (count > protocolMax) {
        maxPerFrame = (maxPerFrame > 0) ? std::min(maxPerFrame, protocolMax) : protocolMax;
    } else if (maxPerFrame > protocolMax) {
        maxPerFrame = protocolMax;
    }

    if (maxPerFrame > 0 && count > maxPerFrame) {
        quint16 alignedMax = maxPerFrame;
        if (regsPerVal > 1u) {
            alignedMax = static_cast<quint16>(maxPerFrame - (maxPerFrame % regsPerVal));
            if (alignedMax == 0u) {
                setError(error, QStringLiteral("分解参数错误：每帧最大数量小于单值寄存器数"));
                return false;
            }
        }
        const quint16 minPointStep = static_cast<quint16>(alignedMax / regsPerVal);
        if (frameOffset > 0 && frameOffset < minPointStep) {
            setError(error, QStringLiteral("分解参数错误：帧偏移小于单帧实际点数，会导致点号重叠"));
            return false;
        }

        quint16 remaining = count;
        quint16 curAddr = startAddr;
        quint16 curIndex = deviceIndex;
        quint32 parsedOffset = 0;
        while (remaining > 0) {
            quint16 frameCount = std::min(remaining, maxPerFrame);
            if (regsPerVal > 1u && frameCount < remaining) {
                frameCount = static_cast<quint16>(frameCount - (frameCount % regsPerVal));
            }
            const quint16 frameDecoded = static_cast<quint16>(frameCount / regsPerVal);
            if (frameDecoded == 0) {
                setError(error, QStringLiteral("分解参数错误：拆分后单帧无法组成完整数据值"));
                return false;
            }
            quint32 frameSign = signParam;
            if ((dataType == ModbusYcType::Mixed16 || dataType == ModbusYcType::Mixed32)
                && parsedOffset > 0) {
                frameSign = parsedOffset < 32u ? (signParam >> parsedOffset) : 0u;
            }
            if (isYm) {
                ModbusYmSegment seg;
                seg.functionCode = fc;
                seg.startAddr = curAddr;
                seg.registerCount = frameCount;
                seg.deviceIndex = curIndex;
                seg.dataType = dataType;
                seg.byteOrder = byteOrder;
                seg.signParam = frameSign;
                seg.decodedPointCount = frameDecoded;
                model->ymSegments.append(seg);
            } else {
                ModbusYcSegment seg;
                seg.functionCode = fc;
                seg.startAddr = curAddr;
                seg.registerCount = frameCount;
                seg.deviceIndex = curIndex;
                seg.dataType = dataType;
                seg.byteOrder = byteOrder;
                seg.signParam = frameSign;
                seg.decodedPointCount = frameDecoded;
                model->ycSegments.append(seg);
            }
            parsedOffset += frameDecoded;
            remaining = static_cast<quint16>(remaining - frameCount);
            if (remaining > 0) {
                const quint16 step = frameOffset > 0 ? frameOffset : frameDecoded;
                if (static_cast<quint32>(curAddr) + frameCount > 0xFFFFu
                    || static_cast<quint32>(curIndex) + step > 0xFFFFu) {
                    setError(error, QStringLiteral("分帧后地址或装置内序号越界"));
                    return false;
                }
                curAddr = static_cast<quint16>(curAddr + frameCount);
                curIndex = static_cast<quint16>(curIndex + step);
            }
        }
        return true;
    }

    const quint16 decoded = static_cast<quint16>(count / regsPerVal);
    if (isYm) {
        ModbusYmSegment seg;
        seg.functionCode = fc;
        seg.startAddr = startAddr;
        seg.registerCount = count;
        seg.deviceIndex = deviceIndex;
        seg.dataType = dataType;
        seg.byteOrder = byteOrder;
        seg.signParam = signParam;
        seg.decodedPointCount = decoded;
        model->ymSegments.append(seg);
    } else {
        ModbusYcSegment seg;
        seg.functionCode = fc;
        seg.startAddr = startAddr;
        seg.registerCount = count;
        seg.deviceIndex = deviceIndex;
        seg.dataType = dataType;
        seg.byteOrder = byteOrder;
        seg.signParam = signParam;
        seg.decodedPointCount = decoded;
        model->ycSegments.append(seg);
    }
    return true;
}

bool parseYxRule(const QStringList& values, ModbusUnitModel* model, QString* error)
{
    if (values.size() < 3) {
        setError(error, QStringLiteral("YX参数不完整，至少需要3个值"));
        return false;
    }
    quint8 fc = 0;
    quint16 startAddr = 0;
    quint16 count = 0;
    quint16 deviceIndex = 1;
    if (!parseU8(values.at(0), 16, &fc) || fc < 1 || fc > 4) {
        setError(error, QStringLiteral("YX功能码仅支持 01/02/03/04：%1").arg(values.at(0)));
        return false;
    }
    if (!parseU16(values.at(1), 16, &startAddr)) {
        setError(error, QStringLiteral("YX起始地址必须为16进制：%1").arg(values.at(1)));
        return false;
    }
    if (!parseU16(values.at(2), 10, &count) || count == 0) {
        setError(error, QStringLiteral("YX数量必须为大于0的10进制整数：%1").arg(values.at(2)));
        return false;
    }
    if (values.size() > 3 && !parseU16(values.at(3), 10, &deviceIndex)) {
        setError(error, QStringLiteral("YX装置内序号必须为10进制整数：%1").arg(values.at(3)));
        return false;
    }
    quint8 rawType = 0;
    if (values.size() > 4 && (!parseU8(values.at(4), 10, &rawType) || rawType > 4)) {
        setError(error, QStringLiteral("YX解析类型仅支持 0..4：%1").arg(values.at(4)));
        return false;
    }
    quint16 onVal = 0;
    quint32 frameSplitParam = 0;
    if (values.size() > 5 && !parseU16(values.at(5), 16, &onVal)) {
        setError(error, QStringLiteral("YX参数必须为16进制：%1").arg(values.at(5)));
        return false;
    }
    if (values.size() > 6 && !parseU32Hex(values.at(6), &frameSplitParam)) {
        setError(error, QStringLiteral("YX分解参数必须为16进制：%1").arg(values.at(6)));
        return false;
    }
    if (static_cast<quint32>(startAddr) + static_cast<quint32>(count) > 65536u) {
        setError(error, QStringLiteral("YX读取地址范围超出 65535"));
        return false;
    }

    const ModbusYxType yxType = static_cast<ModbusYxType>(rawType);
    const quint16 protocolMax = protocolMaxReadCount(fc);
    quint16 maxPerFrame = static_cast<quint16>((frameSplitParam >> 16) & 0xFFFFu);
    const quint16 frameOffset = static_cast<quint16>(frameSplitParam & 0xFFFFu);
    if (count > protocolMax) {
        maxPerFrame = (maxPerFrame > 0) ? std::min(maxPerFrame, protocolMax) : protocolMax;
    } else if (maxPerFrame > protocolMax) {
        maxPerFrame = protocolMax;
    }

    if (maxPerFrame > 0 && count > maxPerFrame) {
        const quint16 minPointStep = calculateYxDecodedPoints(fc, maxPerFrame, yxType);
        if (frameOffset > 0 && frameOffset < minPointStep) {
            setError(error, QStringLiteral("YX分解参数错误：帧偏移小于单帧实际点数，会导致点号重叠"));
            return false;
        }
        quint16 remaining = count;
        quint16 curAddr = startAddr;
        quint16 curIndex = deviceIndex;
        while (remaining > 0) {
            const quint16 frameCount = std::min(remaining, maxPerFrame);
            const quint16 actualYxCount = calculateYxDecodedPoints(fc, frameCount, yxType);
            ModbusYxSegment seg;
            seg.functionCode = fc;
            seg.startAddr = curAddr;
            seg.count = frameCount;
            seg.deviceIndex = curIndex;
            seg.dataType = yxType;
            seg.onValue = onVal;
            seg.decodedPointCount = actualYxCount;
            model->yxSegments.append(seg);

            remaining = static_cast<quint16>(remaining - frameCount);
            if (remaining > 0) {
                const quint16 step = frameOffset > 0 ? frameOffset : actualYxCount;
                if (static_cast<quint32>(curAddr) + frameCount > 0xFFFFu
                    || static_cast<quint32>(curIndex) + step > 0xFFFFu) {
                    setError(error, QStringLiteral("YX分帧后地址或装置内序号越界"));
                    return false;
                }
                curAddr = static_cast<quint16>(curAddr + frameCount);
                curIndex = static_cast<quint16>(curIndex + step);
            }
        }
        return true;
    }

    ModbusYxSegment seg;
    seg.functionCode = fc;
    seg.startAddr = startAddr;
    seg.count = count;
    seg.deviceIndex = deviceIndex;
    seg.dataType = yxType;
    seg.onValue = onVal;
    seg.decodedPointCount = calculateYxDecodedPoints(fc, count, yxType);
    model->yxSegments.append(seg);
    return true;
}

bool parseYkRule(const QStringList& values, ModbusUnitModel* model, QString* error)
{
    if (values.size() < 4) {
        setError(error, QStringLiteral("YK参数不完整，至少需要4个值"));
        return false;
    }
    quint8 fc = 0;
    quint16 regAddr = 0;
    quint16 count = 0;
    quint16 deviceIndex = 0;
    if (!parseU8(values.at(0), 16, &fc) || (fc != 5 && fc != 6)) {
        setError(error, QStringLiteral("YK功能码仅支持 05 或 06：%1").arg(values.at(0)));
        return false;
    }
    if (!parseU16(values.at(1), 16, &regAddr)
        || !parseU16(values.at(2), 10, &count) || count == 0
        || !parseU16(values.at(3), 10, &deviceIndex)) {
        setError(error, QStringLiteral("YK地址(Hex)、数量(Dec)或装置内序号(Dec)格式错误"));
        return false;
    }
    for (int i = 0; i < model->ykbRules.size(); ++i) {
        if (model->ykbRules.at(i).deviceIndex == deviceIndex) {
            setError(error, QStringLiteral("同一点号 %1 已配置YKB，不能重复配置YK").arg(deviceIndex));
            return false;
        }
    }
    quint32 ctrlValues = 0;
    quint32 addrOffset = 0;
    quint32 selectMode = 0;
    if (values.size() > 4 && !parseU32Hex(values.at(4), &ctrlValues)) {
        setError(error, QStringLiteral("YK控制值参数必须为16进制：%1").arg(values.at(4)));
        return false;
    }
    if (values.size() > 5 && !parseU32Hex(values.at(5), &addrOffset)) {
        setError(error, QStringLiteral("YK地址偏移参数必须为16进制：%1").arg(values.at(5)));
        return false;
    }
    if (values.size() > 6 && !parseU32Hex(values.at(6), &selectMode)) {
        setError(error, QStringLiteral("YK选择模式参数必须为16进制：%1").arg(values.at(6)));
        return false;
    }
    ModbusYkRule rule;
    rule.functionCode = fc;
    rule.regAddr = regAddr;
    rule.count = count;
    rule.deviceIndex = deviceIndex;
    if (ctrlValues == 0) {
        rule.onValue = 0xFF00;
        rule.offValue = 0x0000;
    } else {
        rule.onValue = static_cast<quint16>((ctrlValues >> 16) & 0xFFFFu);
        rule.offValue = static_cast<quint16>(ctrlValues & 0xFFFFu);
    }
    rule.onAddrOffset = static_cast<quint16>((addrOffset >> 16) & 0xFFFFu);
    rule.offAddrOffset = static_cast<quint16>(addrOffset & 0xFFFFu);
    if (static_cast<quint32>(regAddr) + static_cast<quint32>(count) > 65536u
        || static_cast<quint32>(regAddr) + rule.onAddrOffset > 0xFFFFu
        || static_cast<quint32>(regAddr) + rule.offAddrOffset > 0xFFFFu) {
        setError(error, QStringLiteral("YK目标地址超出 65535"));
        return false;
    }
    rule.selectMode = selectMode;
    model->ykRules.append(rule);
    return true;
}

bool parseYkbRule(const QStringList& values, ModbusUnitModel* model, QString* error)
{
    if (values.size() < 4) {
        setError(error, QStringLiteral("YKB参数不完整，至少需要4个值"));
        return false;
    }
    quint8 fc = 0;
    quint16 regAddr = 0;
    quint16 deviceIndex = 0;
    if (!parseU8(values.at(0), 16, &fc) || (fc != 0x06 && fc != 0x10)) {
        setError(error, QStringLiteral("YKB仅支持 06 或 10 功能码：%1").arg(values.at(0)));
        return false;
    }
    if (!parseU16(values.at(1), 16, &regAddr)) {
        setError(error, QStringLiteral("YKB起始地址必须为16进制：%1").arg(values.at(1)));
        return false;
    }
    ModbusBitSlice slice;
    if (!parseYkbField(values.at(2).trimmed(), &slice, error)) {
        return false;
    }
    if (!parseU16(values.at(3), 10, &deviceIndex)) {
        setError(error, QStringLiteral("YKB装置内序号必须为10进制整数：%1").arg(values.at(3)));
        return false;
    }
    const bool ctrlSpecified = values.size() > 4;
    quint32 ctrlValues = 0x00010000u;
    quint32 addrOffset = 0;
    quint32 selectMode = 0;
    if (ctrlSpecified && !parseU32Hex(values.at(4), &ctrlValues)) {
        setError(error, QStringLiteral("YKB控制值参数必须为16进制：%1").arg(values.at(4)));
        return false;
    }
    if (values.size() > 5 && !parseU32Hex(values.at(5), &addrOffset)) {
        setError(error, QStringLiteral("YKB地址偏移参数必须为16进制：%1").arg(values.at(5)));
        return false;
    }
    if (values.size() > 6 && !parseU32Hex(values.at(6), &selectMode)) {
        setError(error, QStringLiteral("YKB选择模式参数必须为16进制：%1").arg(values.at(6)));
        return false;
    }
    const bool directMode = ctrlSpecified && ctrlValues == 0u;
    if (directMode && addrOffset != 0u) {
        setError(error, QStringLiteral("YKB直写模式不支持地址偏移，请设为 00000000"));
        return false;
    }
    const quint16 regCount = modbusBitFieldRegisterCount(slice.startBit, slice.bitWidth);
    if (fc == 0x06 && regCount != 1u) {
        setError(error, QStringLiteral("YKB功能码06仅支持单寄存器位控，跨寄存器位域请用10"));
        return false;
    }
    const quint16 onVal = static_cast<quint16>((ctrlValues >> 16) & 0xFFFFu);
    const quint16 offVal = static_cast<quint16>(ctrlValues & 0xFFFFu);
    const quint16 onOff = static_cast<quint16>((addrOffset >> 16) & 0xFFFFu);
    const quint16 offOff = static_cast<quint16>(addrOffset & 0xFFFFu);
    if (!directMode) {
        const quint32 maxVal = maxBitFieldValue(slice.bitWidth);
        if (onVal > maxVal || offVal > maxVal) {
            setError(error, QStringLiteral("YKB控制值超出位宽允许范围：%1").arg(values.at(2)));
            return false;
        }
    }
    if (static_cast<quint32>(regAddr) + onOff + regCount - 1u > 0xFFFFu
        || static_cast<quint32>(regAddr) + offOff + regCount - 1u > 0xFFFFu) {
        setError(error, QStringLiteral("YKB目标寄存器地址超出 65535"));
        return false;
    }
    for (int i = 0; i < model->ykRules.size(); ++i) {
        if (model->ykRules.at(i).deviceIndex == deviceIndex) {
            setError(error, QStringLiteral("同一点号 %1 已配置YK，不能重复配置YKB").arg(deviceIndex));
            return false;
        }
    }
    for (int i = 0; i < model->ykbRules.size(); ++i) {
        if (model->ykbRules.at(i).deviceIndex == deviceIndex) {
            setError(error, QStringLiteral("YKB装置内序号重复：%1").arg(deviceIndex));
            return false;
        }
    }
    if (hasBitWriteOverlap(*model, static_cast<quint16>(regAddr + onOff), slice)
        || (onOff != offOff
            && hasBitWriteOverlap(*model, static_cast<quint16>(regAddr + offOff), slice))) {
        setError(error, QStringLiteral("YKB位/域与已有位控/位调配置重叠：%1").arg(values.at(2)));
        return false;
    }

    ModbusYkbRule rule;
    rule.functionCode = fc;
    rule.regAddr = regAddr;
    rule.deviceIndex = deviceIndex;
    rule.bitOffset = slice.startBit;
    rule.bitWidth = slice.bitWidth;
    rule.directValueMode = directMode;
    rule.onValue = onVal;
    rule.offValue = offVal;
    rule.onAddrOffset = onOff;
    rule.offAddrOffset = offOff;
    rule.selectMode = selectMode;
    model->ykbRules.append(rule);
    return true;
}

bool parseYtRule(const QStringList& values, ModbusUnitModel* model, QString* error)
{
    if (values.size() < 4) {
        setError(error, QStringLiteral("YT参数不完整，至少需要4个值"));
        return false;
    }
    quint8 fc = 0;
    quint16 regAddr = 0;
    quint16 count = 0;
    quint16 deviceIndex = 0;
    if (!parseU8(values.at(0), 16, &fc) || (fc != 0x06 && fc != 0x10)) {
        setError(error, QStringLiteral("YT仅支持 06 或 10 功能码：%1").arg(values.at(0)));
        return false;
    }
    if (!parseU16(values.at(1), 16, &regAddr)
        || !parseU16(values.at(2), 10, &count) || count == 0
        || !parseU16(values.at(3), 10, &deviceIndex)) {
        setError(error, QStringLiteral("YT地址(Hex)、数量(Dec)或装置内序号(Dec)格式错误"));
        return false;
    }
    quint8 rawType = 0;
    quint16 param = 0;
    if (values.size() > 4 && (!parseU8(values.at(4), 10, &rawType) || rawType > 4)) {
        setError(error, QStringLiteral("YT类型仅支持 0..4：%1").arg(values.at(4)));
        return false;
    }
    if (values.size() > 5 && !parseU16(values.at(5), 16, &param)) {
        setError(error, QStringLiteral("YT字节序参数必须为16进制：%1").arg(values.at(5)));
        return false;
    }
    const ModbusYtType ytType = static_cast<ModbusYtType>(rawType);
    const int regsNeeded = modbusYtRegisterWidth(ytType);
    if (fc == 0x06 && regsNeeded > 1) {
        setError(error,
                 QStringLiteral("YT类型 %1 占 %2 个寄存器，06功能码无法承载，请改用 10 功能码")
                     .arg(rawType)
                     .arg(regsNeeded));
        return false;
    }
    if (static_cast<quint32>(regAddr) + static_cast<quint32>(regsNeeded) > 65536u) {
        setError(error, QStringLiteral("YT目标寄存器地址超出 65535"));
        return false;
    }
    for (int i = 0; i < model->ytbRules.size(); ++i) {
        if (model->ytbRules.at(i).deviceIndex == deviceIndex) {
            setError(error, QStringLiteral("同一点号 %1 已配置YTB，不能重复配置YT").arg(deviceIndex));
            return false;
        }
    }

    ModbusYtRule rule;
    rule.functionCode = fc;
    rule.regAddr = regAddr;
    rule.count = count;
    rule.deviceIndex = deviceIndex;
    rule.dataType = ytType;
    rule.byteOrder = byteOrderOfParam(param);
    model->ytRules.append(rule);
    return true;
}

bool parseYtbRule(const QStringList& values, ModbusUnitModel* model, QString* error)
{
    if (values.size() < 4) {
        setError(error, QStringLiteral("YTB参数不完整，至少需要4个值"));
        return false;
    }
    quint8 fc = 0;
    quint16 regAddr = 0;
    quint16 deviceIndex = 0;
    if (!parseU8(values.at(0), 16, &fc) || (fc != 0x06 && fc != 0x10)) {
        setError(error, QStringLiteral("YTB仅支持 06 或 10 功能码：%1").arg(values.at(0)));
        return false;
    }
    if (!parseU16(values.at(1), 16, &regAddr)) {
        setError(error, QStringLiteral("YTB起始地址必须为16进制：%1").arg(values.at(1)));
        return false;
    }
    ModbusBitSlice slice;
    if (!parseYtbField(values.at(2).trimmed(), &slice, error)) {
        return false;
    }
    if (!parseU16(values.at(3), 10, &deviceIndex)) {
        setError(error, QStringLiteral("YTB装置内序号必须为10进制整数：%1").arg(values.at(3)));
        return false;
    }
    for (int i = 0; i < model->ytRules.size(); ++i) {
        if (model->ytRules.at(i).deviceIndex == deviceIndex) {
            setError(error, QStringLiteral("同一点号 %1 已配置YT，不能重复配置YTB").arg(deviceIndex));
            return false;
        }
    }
    for (int i = 0; i < model->ytbRules.size(); ++i) {
        if (model->ytbRules.at(i).deviceIndex == deviceIndex) {
            setError(error, QStringLiteral("YTB装置内序号重复：%1").arg(deviceIndex));
            return false;
        }
    }
    const quint16 regCount = modbusBitFieldRegisterCount(slice.startBit, slice.bitWidth);
    if (fc == 0x06 && regCount != 1u) {
        setError(error, QStringLiteral("YTB功能码06仅支持单寄存器位调，跨寄存器位域请用10"));
        return false;
    }
    if (static_cast<quint32>(regAddr) + regCount - 1u > 0xFFFFu) {
        setError(error, QStringLiteral("YTB目标寄存器地址超出 65535"));
        return false;
    }
    if (hasBitWriteOverlap(*model, regAddr, slice)) {
        setError(error, QStringLiteral("YTB位域与已有位控/位调配置重叠：%1").arg(values.at(2)));
        return false;
    }
    quint8 rawType = 0;
    if (values.size() > 4 && (!parseU8(values.at(4), 10, &rawType) || rawType != 0)) {
        setError(error, QStringLiteral("YTB当前仅支持类型 0"));
        return false;
    }
    const quint32 maxField = maxBitFieldValue(slice.bitWidth);
    quint32 maxParam = maxField;
    if (values.size() > 5 && !parseU32Hex(values.at(5), &maxParam)) {
        setError(error, QStringLiteral("YTB最大有效值参数必须为16进制：%1").arg(values.at(5)));
        return false;
    }
    if (maxParam > maxField) {
        setError(error, QStringLiteral("YTB最大有效值超出位宽允许范围：%1").arg(values.at(2)));
        return false;
    }

    ModbusYtbRule rule;
    rule.functionCode = fc;
    rule.regAddr = regAddr;
    rule.deviceIndex = deviceIndex;
    rule.bitOffset = slice.startBit;
    rule.bitWidth = slice.bitWidth;
    rule.dataType = rawType;
    rule.maxValue = maxParam;
    model->ytbRules.append(rule);
    return true;
}

bool parseTimeRule(const QStringList& values, ModbusUnitModel* model, QString* error)
{
    if (values.size() < 3) {
        setError(error, QStringLiteral("校时参数不完整，至少需要3个值"));
        return false;
    }
    quint16 regAddr = 0;
    quint16 count = 0;
    if (!parseU16(values.at(0), 16, &regAddr)
        || !parseU16(values.at(1), 16, &count) || count == 0 || count > 123) {
        setError(error, QStringLiteral("校时起始地址或寄存器数量(Hex, 1..7B)格式错误"));
        return false;
    }
    if (static_cast<quint32>(regAddr) + static_cast<quint32>(count) > 65536u) {
        setError(error, QStringLiteral("校时寄存器地址范围超出 65535"));
        return false;
    }
    model->timeSync.enabled = true;
    model->timeSync.regAddr = regAddr;
    model->timeSync.registerCount = count;
    model->timeSync.timePosition = values.at(2).trimmed();
    return true;
}

bool roundYtInt64(double value, double minInclusive, double maxExclusive, qint64* out)
{
    if (!std::isfinite(value)) {
        return false;
    }
    const double rounded = std::round(value);
    if (!(rounded >= minInclusive && rounded < maxExclusive)) {
        return false;
    }
    *out = static_cast<qint64>(rounded);
    return true;
}

quint16 toBcdByte(int v)
{
    const int clamped = v < 0 ? 0 : (v > 99 ? (v % 100) : v);
    return static_cast<quint16>(((clamped / 10) << 4) | (clamped % 10));
}

}  // namespace

int modbusYcRegisterWidth(ModbusYcType type)
{
    switch (type) {
    case ModbusYcType::Float32:
    case ModbusYcType::Uint32:
    case ModbusYcType::Int32:
    case ModbusYcType::Mixed32:
        return 2;
    case ModbusYcType::Double64:
    case ModbusYcType::Uint64:
        return 4;
    default:
        return 1;
    }
}

int modbusYtRegisterWidth(ModbusYtType type)
{
    switch (type) {
    case ModbusYtType::Float32:
    case ModbusYtType::Int32:
        return 2;
    case ModbusYtType::Float64:
    case ModbusYtType::Int64:
        return 4;
    default:
        return 1;
    }
}

ModbusByteOrder parseModbusByteOrder(const QString& text, ModbusByteOrder fallback)
{
    const QString u = text.trimmed().toUpper();
    if (u == QStringLiteral("0") || u == QStringLiteral("ABCD") || u == QStringLiteral("NORMAL")) {
        return ModbusByteOrder::Normal;
    }
    if (u == QStringLiteral("1") || u == QStringLiteral("DCBA") || u == QStringLiteral("REVERSE")) {
        return ModbusByteOrder::Reverse;
    }
    if (u == QStringLiteral("2") || u == QStringLiteral("BADC")
        || u == QStringLiteral("ABNORMAL")) {
        return ModbusByteOrder::Abnormal;
    }
    if (u == QStringLiteral("3") || u == QStringLiteral("CDAB")
        || u == QStringLiteral("LOW_FIRST") || u == QStringLiteral("LOWFIRST")
        || u == QStringLiteral("TRUE") || u == QStringLiteral("YES")) {
        return ModbusByteOrder::LowFirst;
    }
    return fallback;
}

QString formatModbusByteOrder(ModbusByteOrder order)
{
    switch (order) {
    case ModbusByteOrder::Normal:
        return QStringLiteral("ABCD");
    case ModbusByteOrder::Reverse:
        return QStringLiteral("DCBA");
    case ModbusByteOrder::Abnormal:
        return QStringLiteral("BADC");
    case ModbusByteOrder::LowFirst:
        return QStringLiteral("CDAB");
    }
    return QStringLiteral("ABCD");
}

ModbusYcType parseModbusYcTypeName(const QString& text, ModbusYcType fallback, bool* okOut)
{
    const QString u = text.trimmed().toUpper();
    bool matched = true;
    ModbusYcType result = fallback;
    if (u == QStringLiteral("0") || u == QStringLiteral("UINT16") || u == QStringLiteral("U16")) {
        result = ModbusYcType::Uint16;
    } else if (u == QStringLiteral("1") || u == QStringLiteral("INT16")
               || u == QStringLiteral("I16") || u == QStringLiteral("S16")) {
        result = ModbusYcType::Int16;
    } else if (u == QStringLiteral("2") || u == QStringLiteral("FLOAT32")
               || u == QStringLiteral("FLOAT") || u == QStringLiteral("F32")) {
        result = ModbusYcType::Float32;
    } else if (u == QStringLiteral("3") || u == QStringLiteral("UINT32")
               || u == QStringLiteral("U32")) {
        result = ModbusYcType::Uint32;
    } else if (u == QStringLiteral("4") || u == QStringLiteral("INT32")
               || u == QStringLiteral("I32") || u == QStringLiteral("S32")) {
        result = ModbusYcType::Int32;
    } else if (u == QStringLiteral("5") || u == QStringLiteral("MIXED16")
               || u == QStringLiteral("X16")) {
        result = ModbusYcType::Mixed16;
    } else if (u == QStringLiteral("6") || u == QStringLiteral("MIXED32")
               || u == QStringLiteral("Y32")) {
        result = ModbusYcType::Mixed32;
    } else if (u == QStringLiteral("7") || u == QStringLiteral("DOUBLE64")
               || u == QStringLiteral("DOUBLE") || u == QStringLiteral("F64")
               || u == QStringLiteral("FLOAT64")) {
        result = ModbusYcType::Double64;
    } else if (u == QStringLiteral("8") || u == QStringLiteral("BCD")
               || u == QStringLiteral("BCD16")) {
        result = ModbusYcType::Bcd16;
    } else if (u == QStringLiteral("9") || u == QStringLiteral("UINT64")
               || u == QStringLiteral("U64")) {
        result = ModbusYcType::Uint64;
    } else {
        matched = false;
    }
    if (okOut != nullptr) {
        *okOut = matched;
    }
    return result;
}

QString formatModbusYcTypeName(ModbusYcType type)
{
    switch (type) {
    case ModbusYcType::Uint16:
        return QStringLiteral("U16");
    case ModbusYcType::Int16:
        return QStringLiteral("I16");
    case ModbusYcType::Float32:
        return QStringLiteral("F32");
    case ModbusYcType::Uint32:
        return QStringLiteral("U32");
    case ModbusYcType::Int32:
        return QStringLiteral("I32");
    case ModbusYcType::Mixed16:
        return QStringLiteral("X16");
    case ModbusYcType::Mixed32:
        return QStringLiteral("Y32");
    case ModbusYcType::Double64:
        return QStringLiteral("F64");
    case ModbusYcType::Bcd16:
        return QStringLiteral("BCD");
    case ModbusYcType::Uint64:
        return QStringLiteral("U64");
    case ModbusYcType::BitSlice:
        return QStringLiteral("A位段");
    }
    return QStringLiteral("U16");
}

bool isModbusModelRuleToken(const QString& token)
{
    const QString clean = stripParamXmlTags(token);
    const int eq = clean.indexOf(QLatin1Char('='));
    if (eq <= 0) {
        return false;
    }
    const QString head = clean.left(eq).trimmed().toUpper();
    return head == QStringLiteral("YC") || head == QStringLiteral("遥测")
           || head == QStringLiteral("YX") || head == QStringLiteral("遥信")
           || head == QStringLiteral("YM") || head == QStringLiteral("遥脉")
           || head == QStringLiteral("YK") || head == QStringLiteral("遥控")
           || head == QStringLiteral("YKB") || head == QStringLiteral("位控")
           || head == QStringLiteral("YT") || head == QStringLiteral("遥调")
           || head == QStringLiteral("YTB") || head == QStringLiteral("校时")
           || head == QStringLiteral("YS") || head == QStringLiteral("遥设");
}

bool parseModbusModelRule(const QString& rawLine, ModbusUnitModel* model, QString* error)
{
    if (model == nullptr) {
        setError(error, QStringLiteral("内部模型指针为空"));
        return false;
    }
    const QString clean = stripParamXmlTags(rawLine);
    const int eq = clean.indexOf(QLatin1Char('='));
    if (eq <= 0 || eq == clean.size() - 1) {
        setError(error, QStringLiteral("规则格式错误，需为 类型=参数列表：%1").arg(clean));
        return false;
    }
    const QString head = clean.left(eq).trimmed().toUpper();
    const QString body = clean.mid(eq + 1).trimmed();
    if (head == QStringLiteral("YS") || head == QStringLiteral("遥设")) {
        setError(error, QStringLiteral("YS/遥设参数已废弃，请改为 YT=..."));
        return false;
    }

    QStringList values = body.split(QLatin1Char(','));
    for (int i = 0; i < values.size(); ++i) {
        values[i] = values.at(i).trimmed();
    }

    bool ok = false;
    QString canonicalHead = head;
    if (head == QStringLiteral("YC") || head == QStringLiteral("遥测")) {
        canonicalHead = QStringLiteral("YC");
        ok = parseYcOrYmRule(values, false, model, error);
    } else if (head == QStringLiteral("YX") || head == QStringLiteral("遥信")) {
        canonicalHead = QStringLiteral("YX");
        ok = parseYxRule(values, model, error);
    } else if (head == QStringLiteral("YM") || head == QStringLiteral("遥脉")) {
        canonicalHead = QStringLiteral("YM");
        ok = parseYcOrYmRule(values, true, model, error);
    } else if (head == QStringLiteral("YK") || head == QStringLiteral("遥控")) {
        canonicalHead = QStringLiteral("YK");
        ok = parseYkRule(values, model, error);
    } else if (head == QStringLiteral("YKB") || head == QStringLiteral("位控")) {
        canonicalHead = QStringLiteral("YKB");
        ok = parseYkbRule(values, model, error);
    } else if (head == QStringLiteral("YT") || head == QStringLiteral("遥调")) {
        canonicalHead = QStringLiteral("YT");
        ok = parseYtRule(values, model, error);
    } else if (head == QStringLiteral("YTB")) {
        canonicalHead = QStringLiteral("YTB");
        ok = parseYtbRule(values, model, error);
    } else if (head == QStringLiteral("校时")) {
        canonicalHead = QStringLiteral("校时");
        ok = parseTimeRule(values, model, error);
    } else {
        setError(error, QStringLiteral("未知的Modbus保留参数类型：%1").arg(head));
        return false;
    }

    if (ok) {
        model->rawRules.append(canonicalHead + QLatin1Char('=') + values.join(QLatin1Char(',')));
    }
    return ok;
}

bool parseModbusModelText(const QString& text, ModbusUnitModel* model, bool strictAllTokens,
                          QStringList* passthroughTokens, QString* error)
{
    if (model == nullptr) {
        return false;
    }
    model->clear();
    if (passthroughTokens != nullptr) {
        passthroughTokens->clear();
    }
    if (text.trimmed().isEmpty()) {
        return true;
    }

    QString normalized = text;
    normalized.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    const QStringList lines = normalized.split(QLatin1Char('\n'));
    for (int lineIdx = 0; lineIdx < lines.size(); ++lineIdx) {
        const QString trimmedLine = lines.at(lineIdx).trimmed();
        if (trimmedLine.isEmpty() || trimmedLine.startsWith(QLatin1Char('#'))) {
            continue;
        }
        const QStringList tokens = trimmedLine.split(QLatin1Char(';'));
        for (int t = 0; t < tokens.size(); ++t) {
            const QString tok = tokens.at(t).trimmed();
            if (tok.isEmpty()) {
                continue;
            }
            if (isModbusModelRuleToken(tok)) {
                QString ruleError;
                if (!parseModbusModelRule(tok, model, &ruleError)) {
                    setError(error,
                             QStringLiteral("第 %1 项「%2」：%3")
                                 .arg(model->rawRules.size() + 1)
                                 .arg(stripParamXmlTags(tok), ruleError));
                    return false;
                }
            } else if (strictAllTokens) {
                setError(error,
                         QStringLiteral("无法识别的规则「%1」（应以 YC=/YX=/YM=/YK=/YKB=/YT=/YTB=/校时= 开头）")
                             .arg(tok));
                return false;
            } else if (passthroughTokens != nullptr) {
                passthroughTokens->append(tok);
            }
        }
    }
    return true;
}

QString replaceModbusRulesInText(const QString& existingText, const QStringList& ruleLines)
{
    QStringList kept;
    if (!existingText.trimmed().isEmpty()) {
        QString normalized = existingText;
        normalized.replace(QLatin1String("\r\n"), QLatin1String(";"));
        normalized.replace(QLatin1Char('\r'), QLatin1Char(';'));
        normalized.replace(QLatin1Char('\n'), QLatin1Char(';'));
        const QStringList tokens = normalized.split(QLatin1Char(';'));
        for (int i = 0; i < tokens.size(); ++i) {
            const QString tok = tokens.at(i).trimmed();
            if (!tok.isEmpty() && !isModbusModelRuleToken(tok)) {
                kept.append(tok);
            }
        }
    }
    for (int i = 0; i < ruleLines.size(); ++i) {
        const QString clean = stripParamXmlTags(ruleLines.at(i));
        if (!clean.isEmpty()) {
            kept.append(clean);
        }
    }
    return kept.join(QLatin1Char(';'));
}

QStringList extractModbusRuleLines(const QString& text)
{
    QStringList out;
    if (text.trimmed().isEmpty()) {
        return out;
    }
    QString normalized = text;
    normalized.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    const QStringList lines = normalized.split(QLatin1Char('\n'));
    for (int i = 0; i < lines.size(); ++i) {
        const QString trimmed = lines.at(i).trimmed();
        if (trimmed.isEmpty() || trimmed.startsWith(QLatin1Char('#'))) {
            continue;
        }
        const QStringList tokens = trimmed.split(QLatin1Char(';'));
        for (int t = 0; t < tokens.size(); ++t) {
            const QString tok = stripParamXmlTags(tokens.at(t));
            if (!tok.isEmpty() && isModbusModelRuleToken(tok)) {
                out.append(tok);
            }
        }
    }
    return out;
}

QStringList extractCombinedModbusRuleLines(const QString& primaryText, const QString& overflowText)
{
    QStringList out = extractModbusRuleLines(primaryText);
    out.append(extractModbusRuleLines(overflowText));
    return out;
}

bool splitModbusRulesForColumns(const QString& existingPrimary, int maxPrimaryUtf8Bytes,
                                const QString& existingOverflow, int maxOverflowUtf8Bytes,
                                const QStringList& ruleLines, QString* outPrimary,
                                QString* outOverflow, QString* error)
{
    const QString basePrimary = replaceModbusRulesInText(existingPrimary, QStringList());
    const QString baseOverflow = replaceModbusRulesInText(existingOverflow, QStringList());
    QString curPrimary = basePrimary;
    QString curOverflow = baseOverflow;
    bool usingOverflow = false;

    for (int i = 0; i < ruleLines.size(); ++i) {
        const QString clean = stripParamXmlTags(ruleLines.at(i));
        if (clean.isEmpty()) {
            continue;
        }
        if (!usingOverflow) {
            const QString candidate =
                curPrimary.isEmpty() ? clean : (curPrimary + QLatin1Char(';') + clean);
            if (candidate.toUtf8().size() <= maxPrimaryUtf8Bytes) {
                curPrimary = candidate;
                continue;
            }
            usingOverflow = true;
        }
        const QString overCandidate =
            curOverflow.isEmpty() ? clean : (curOverflow + QLatin1Char(';') + clean);
        if (overCandidate.toUtf8().size() <= maxOverflowUtf8Bytes) {
            curOverflow = overCandidate;
        } else {
            setError(error,
                     QStringLiteral("保留参数规则总长度超出数据库列容量上限（%1 + %2 字节）")
                         .arg(maxPrimaryUtf8Bytes)
                         .arg(maxOverflowUtf8Bytes));
            return false;
        }
    }
    if (outPrimary != nullptr) {
        *outPrimary = curPrimary;
    }
    if (outOverflow != nullptr) {
        *outOverflow = curOverflow;
    }
    return true;
}

QString describeModbusModelRule(const QString& ruleLine)
{
    ModbusUnitModel model;
    QString err;
    if (!parseModbusModelRule(ruleLine, &model, &err)) {
        return QStringLiteral("语法错误：%1").arg(err);
    }
    if (!model.ycSegments.isEmpty()) {
        const ModbusYcSegment& first = model.ycSegments.first();
        int totalPts = 0;
        int totalRegs = 0;
        for (int i = 0; i < model.ycSegments.size(); ++i) {
            totalPts += model.ycSegments.at(i).decodedPointCount;
            totalRegs += model.ycSegments.at(i).registerCount;
        }
        return QStringLiteral("FC%1 读遥测 0x%2×%3字 → 序号 %4..%5 (%6, %7%8)")
            .arg(first.functionCode, 2, 16, QLatin1Char('0'))
            .arg(QString::number(first.startAddr, 16).toUpper().rightJustified(4, QLatin1Char('0')))
            .arg(totalRegs)
            .arg(first.deviceIndex)
            .arg(first.deviceIndex + (totalPts > 0 ? totalPts - 1 : 0))
            .arg(formatModbusYcTypeName(first.dataType), formatModbusByteOrder(first.byteOrder),
                 model.ycSegments.size() > 1
                     ? QStringLiteral(", 分%1帧").arg(model.ycSegments.size())
                     : QString());
    }
    if (!model.yxSegments.isEmpty()) {
        const ModbusYxSegment& first = model.yxSegments.first();
        int totalPts = 0;
        int totalCnt = 0;
        for (int i = 0; i < model.yxSegments.size(); ++i) {
            totalPts += model.yxSegments.at(i).decodedPointCount;
            totalCnt += model.yxSegments.at(i).count;
        }
        QString mode;
        if (first.functionCode <= 2) {
            mode = QStringLiteral("按位读");
        } else {
            switch (first.dataType) {
            case ModbusYxType::Bit:
                mode = QStringLiteral("寄存器按BIT拆16位");
                break;
            case ModbusYxType::Word:
                mode = QStringLiteral("寄存器整字");
                break;
            case ModbusYxType::HighByte:
                mode = QStringLiteral("寄存器高字节");
                break;
            case ModbusYxType::LowByte:
                mode = QStringLiteral("寄存器低字节");
                break;
            case ModbusYxType::BitField:
                mode = QStringLiteral("寄存器按位域拆16位");
                break;
            }
        }
        return QStringLiteral("FC%1 读遥信 0x%2×%3 → 序号 %4..%5 (%6)")
            .arg(first.functionCode, 2, 16, QLatin1Char('0'))
            .arg(QString::number(first.startAddr, 16).toUpper().rightJustified(4, QLatin1Char('0')))
            .arg(totalCnt)
            .arg(first.deviceIndex)
            .arg(first.deviceIndex + (totalPts > 0 ? totalPts - 1 : 0))
            .arg(mode);
    }
    if (!model.ymSegments.isEmpty()) {
        const ModbusYmSegment& first = model.ymSegments.first();
        int totalPts = 0;
        int totalRegs = 0;
        for (int i = 0; i < model.ymSegments.size(); ++i) {
            totalPts += model.ymSegments.at(i).decodedPointCount;
            totalRegs += model.ymSegments.at(i).registerCount;
        }
        return QStringLiteral("FC%1 读遥脉 0x%2×%3字 → 序号 %4..%5 (%6, %7)")
            .arg(first.functionCode, 2, 16, QLatin1Char('0'))
            .arg(QString::number(first.startAddr, 16).toUpper().rightJustified(4, QLatin1Char('0')))
            .arg(totalRegs)
            .arg(first.deviceIndex)
            .arg(first.deviceIndex + (totalPts > 0 ? totalPts - 1 : 0))
            .arg(formatModbusYcTypeName(first.dataType), formatModbusByteOrder(first.byteOrder));
    }
    if (!model.ykRules.isEmpty()) {
        const ModbusYkRule& r = model.ykRules.first();
        return QStringLiteral("FC%1 遥控 0x%2 → 序号 %3 (合=0x%4, 分=0x%5)")
            .arg(r.functionCode, 2, 16, QLatin1Char('0'))
            .arg(QString::number(r.regAddr, 16).toUpper().rightJustified(4, QLatin1Char('0')))
            .arg(r.deviceIndex)
            .arg(QString::number(r.onValue, 16).toUpper().rightJustified(4, QLatin1Char('0')),
                 QString::number(r.offValue, 16).toUpper().rightJustified(4, QLatin1Char('0')));
    }
    if (!model.ykbRules.isEmpty()) {
        const ModbusYkbRule& r = model.ykbRules.first();
        return QStringLiteral("FC%1 位控 0x%2 bit%3:%4 → 序号 %5 (%6)")
            .arg(r.functionCode, 2, 16, QLatin1Char('0'))
            .arg(QString::number(r.regAddr, 16).toUpper().rightJustified(4, QLatin1Char('0')))
            .arg(r.bitOffset)
            .arg(r.bitWidth)
            .arg(r.deviceIndex)
            .arg(r.directValueMode ? QStringLiteral("直写位域")
                                   : QStringLiteral("合=%1/分=%2").arg(r.onValue).arg(r.offValue));
    }
    if (!model.ytRules.isEmpty()) {
        const ModbusYtRule& r = model.ytRules.first();
        const char* typeLabel = "I16";
        switch (r.dataType) {
        case ModbusYtType::Int16:
            typeLabel = "16位整数";
            break;
        case ModbusYtType::Float32:
            typeLabel = "32位浮点";
            break;
        case ModbusYtType::Int32:
            typeLabel = "32位整数";
            break;
        case ModbusYtType::Float64:
            typeLabel = "64位浮点";
            break;
        case ModbusYtType::Int64:
            typeLabel = "64位整数";
            break;
        }
        return QStringLiteral("FC%1 遥调 0x%2 → 序号 %3 (%4, %5)")
            .arg(r.functionCode, 2, 16, QLatin1Char('0'))
            .arg(QString::number(r.regAddr, 16).toUpper().rightJustified(4, QLatin1Char('0')))
            .arg(r.deviceIndex)
            .arg(QString::fromUtf8(typeLabel), formatModbusByteOrder(r.byteOrder));
    }
    if (!model.ytbRules.isEmpty()) {
        const ModbusYtbRule& r = model.ytbRules.first();
        return QStringLiteral("FC%1 位域遥调 0x%2 bit%3:%4 → 序号 %5 (上限 0x%6)")
            .arg(r.functionCode, 2, 16, QLatin1Char('0'))
            .arg(QString::number(r.regAddr, 16).toUpper().rightJustified(4, QLatin1Char('0')))
            .arg(r.bitOffset)
            .arg(r.bitWidth)
            .arg(r.deviceIndex)
            .arg(QString::number(r.maxValue, 16).toUpper());
    }
    if (model.timeSync.enabled) {
        return QStringLiteral("FC10 校时 0x%1×%2字 (格式 %3)")
            .arg(QString::number(model.timeSync.regAddr, 16)
                     .toUpper()
                     .rightJustified(4, QLatin1Char('0')))
            .arg(model.timeSync.registerCount)
            .arg(model.timeSync.timePosition);
    }
    return QString();
}

double decodeModbusYcValue(const quint16* rawRegs, int rawCount, ModbusYcType dataType,
                           ModbusByteOrder byteOrder, quint32 signParam, int pointIndex,
                           bool* validOut)
{
    if (validOut != nullptr) {
        *validOut = true;
    }
    if (rawRegs == nullptr || rawCount <= 0) {
        if (validOut != nullptr) {
            *validOut = false;
        }
        return 0.0;
    }

    switch (dataType) {
    case ModbusYcType::Uint16: {
        const quint16 v = convertWord16(rawRegs[0], byteOrder);
        return static_cast<double>(v);
    }
    case ModbusYcType::Int16: {
        const quint16 v = convertWord16(rawRegs[0], byteOrder);
        return static_cast<double>(static_cast<qint16>(v));
    }
    case ModbusYcType::Mixed16: {
        const bool isSigned =
            (pointIndex >= 0 && pointIndex < 32) && ((signParam & (1u << pointIndex)) != 0u);
        const quint16 v = convertWord16(rawRegs[0], byteOrder);
        return isSigned ? static_cast<double>(static_cast<qint16>(v)) : static_cast<double>(v);
    }
    case ModbusYcType::Float32: {
        if (rawCount < 2) {
            if (validOut != nullptr) {
                *validOut = false;
            }
            return 0.0;
        }
        const quint32 bits = convertWords32(rawRegs[0], rawRegs[1], byteOrder);
        float f = 0.0f;
        std::memcpy(&f, &bits, sizeof(f));
        const double d = static_cast<double>(f);
        if (!std::isfinite(d)) {
            if (validOut != nullptr) {
                *validOut = false;
            }
            return 0.0;
        }
        return d;
    }
    case ModbusYcType::Uint32: {
        if (rawCount < 2) {
            if (validOut != nullptr) {
                *validOut = false;
            }
            return 0.0;
        }
        return static_cast<double>(convertWords32(rawRegs[0], rawRegs[1], byteOrder));
    }
    case ModbusYcType::Int32: {
        if (rawCount < 2) {
            if (validOut != nullptr) {
                *validOut = false;
            }
            return 0.0;
        }
        const quint32 bits = convertWords32(rawRegs[0], rawRegs[1], byteOrder);
        return static_cast<double>(static_cast<qint32>(bits));
    }
    case ModbusYcType::Mixed32: {
        if (rawCount < 2) {
            if (validOut != nullptr) {
                *validOut = false;
            }
            return 0.0;
        }
        const bool isSigned =
            (pointIndex >= 0 && pointIndex < 32) && ((signParam & (1u << pointIndex)) != 0u);
        const quint32 bits = convertWords32(rawRegs[0], rawRegs[1], byteOrder);
        return isSigned ? static_cast<double>(static_cast<qint32>(bits))
                        : static_cast<double>(bits);
    }
    case ModbusYcType::Double64: {
        if (rawCount < 4) {
            if (validOut != nullptr) {
                *validOut = false;
            }
            return 0.0;
        }
        const quint64 bits =
            convertWords64(rawRegs[0], rawRegs[1], rawRegs[2], rawRegs[3], byteOrder);
        double d = 0.0;
        std::memcpy(&d, &bits, sizeof(d));
        if (!std::isfinite(d)) {
            if (validOut != nullptr) {
                *validOut = false;
            }
            return 0.0;
        }
        return d;
    }
    case ModbusYcType::Bcd16: {
        const quint16 v = convertWord16(rawRegs[0], byteOrder);
        bool bcdOk = true;
        const quint32 dec = convertBcdToDecimal(v, &bcdOk);
        if (!bcdOk && validOut != nullptr) {
            *validOut = false;
        }
        return static_cast<double>(dec);
    }
    case ModbusYcType::Uint64: {
        if (rawCount < 4) {
            if (validOut != nullptr) {
                *validOut = false;
            }
            return 0.0;
        }
        const quint64 bits =
            convertWords64(rawRegs[0], rawRegs[1], rawRegs[2], rawRegs[3], byteOrder);
        return static_cast<double>(bits);
    }
    case ModbusYcType::BitSlice:
        if (validOut != nullptr) {
            *validOut = false;
        }
        return 0.0;
    }
    return 0.0;
}

QVector<double> decodeModbusYcSegment(const quint16* rawRegs, int rawCount,
                                      const ModbusYcSegment& segment, QVector<bool>* validFlags)
{
    QVector<double> result;
    if (validFlags != nullptr) {
        validFlags->clear();
    }
    if (rawRegs == nullptr || rawCount <= 0 || segment.registerCount == 0) {
        return result;
    }
    const int usableRegs = std::min(rawCount, static_cast<int>(segment.registerCount));
    if (segment.dataType == ModbusYcType::BitSlice) {
        if (segment.bitSlices.isEmpty()) {
            return result;
        }
        const QVector<quint8> arranged =
            arrangeBitSliceBytes(rawRegs, usableRegs, segment.byteOrder);
        const quint32 totalBits = static_cast<quint32>(arranged.size()) * 8u;
        result.reserve(segment.bitSlices.size());
        if (validFlags != nullptr) {
            validFlags->reserve(segment.bitSlices.size());
        }
        for (int i = 0; i < segment.bitSlices.size(); ++i) {
            const ModbusBitSlice& s = segment.bitSlices.at(i);
            if (static_cast<quint32>(s.startBit) + s.bitWidth > totalBits) {
                if (validFlags == nullptr) {
                    return QVector<double>();
                }
                // 部分短帧响应中超出可用比特范围的位段单独标无效，不连坐丢弃前面已解出的合法位段。
                result.append(0.0);
                validFlags->append(false);
                continue;
            }
            result.append(extractBitSliceValue(arranged, s));
            if (validFlags != nullptr) {
                validFlags->append(true);
            }
        }
        return result;
    }

    const int width = modbusYcRegisterWidth(segment.dataType);
    const int valueCount = usableRegs / width;
    result.reserve(valueCount);
    if (validFlags != nullptr) {
        validFlags->reserve(valueCount);
    }
    for (int i = 0; i < valueCount; ++i) {
        bool valid = true;
        const double val = decodeModbusYcValue(rawRegs + i * width, width, segment.dataType,
                                               segment.byteOrder, segment.signParam, i, &valid);
        result.append(val);
        if (validFlags != nullptr) {
            validFlags->append(valid);
        }
    }
    return result;
}

QVector<double> decodeModbusYmSegment(const quint16* rawRegs, int rawCount,
                                      const ModbusYmSegment& segment, QVector<bool>* validFlags)
{
    ModbusYcSegment asYc;
    asYc.functionCode = segment.functionCode;
    asYc.startAddr = segment.startAddr;
    asYc.registerCount = segment.registerCount;
    asYc.deviceIndex = segment.deviceIndex;
    asYc.dataType = segment.dataType;
    asYc.byteOrder = segment.byteOrder;
    asYc.signParam = segment.signParam;
    asYc.decodedPointCount = segment.decodedPointCount;
    return decodeModbusYcSegment(rawRegs, rawCount, asYc, validFlags);
}

QVector<double> decodeModbusYxRegisters(const quint16* rawRegs, int rawCount,
                                        const ModbusYxSegment& segment)
{
    QVector<double> result;
    if (rawRegs == nullptr || rawCount <= 0) {
        return result;
    }
    const int regLimit = std::min(rawCount, static_cast<int>(segment.count));
    switch (segment.dataType) {
    case ModbusYxType::Bit:
    case ModbusYxType::BitField:
        result.reserve(regLimit * 16);
        for (int r = 0; r < regLimit; ++r) {
            const quint16 word = rawRegs[r];
            for (int bit = 0; bit < 16; ++bit) {
                result.append(((word >> bit) & 0x01u) != 0u ? 1.0 : 0.0);
            }
        }
        break;
    case ModbusYxType::Word:
        result.reserve(regLimit);
        for (int r = 0; r < regLimit; ++r) {
            const quint16 word = rawRegs[r];
            result.append(segment.onValue != 0
                              ? (word == segment.onValue ? 1.0 : 0.0)
                              : static_cast<double>(word));
        }
        break;
    case ModbusYxType::HighByte:
        result.reserve(regLimit);
        for (int r = 0; r < regLimit; ++r) {
            const quint16 hb = static_cast<quint16>((rawRegs[r] >> 8) & 0xFFu);
            result.append(segment.onValue != 0
                              ? (hb == segment.onValue ? 1.0 : 0.0)
                              : static_cast<double>(hb));
        }
        break;
    case ModbusYxType::LowByte:
        result.reserve(regLimit);
        for (int r = 0; r < regLimit; ++r) {
            const quint16 lb = static_cast<quint16>(rawRegs[r] & 0xFFu);
            result.append(segment.onValue != 0
                              ? (lb == segment.onValue ? 1.0 : 0.0)
                              : static_cast<double>(lb));
        }
        break;
    }
    return result;
}

quint16 modbusBitFieldRegisterCount(quint16 bitOffset, quint8 bitWidth)
{
    if (bitWidth == 0) {
        return 1;
    }
    const quint32 endBit = static_cast<quint32>(bitOffset) + static_cast<quint32>(bitWidth) - 1u;
    return static_cast<quint16>(endBit / 16u + 1u);
}

void applyModbusRegisterBitField(QVector<quint16>* registers, quint16 bitOffset, quint8 bitWidth,
                                 quint16 fieldValue)
{
    if (registers == nullptr) {
        return;
    }
    for (quint8 b = 0; b < bitWidth; ++b) {
        const quint32 absBit = static_cast<quint32>(bitOffset) + b;
        const int regIdx = static_cast<int>(absBit / 16u);
        if (regIdx < 0 || regIdx >= registers->size()) {
            continue;
        }
        const quint16 mask = static_cast<quint16>(1u << (absBit % 16u));
        if (((fieldValue >> b) & 0x01u) != 0u) {
            (*registers)[regIdx] = static_cast<quint16>(registers->at(regIdx) | mask);
        } else {
            (*registers)[regIdx] =
                static_cast<quint16>(registers->at(regIdx) & static_cast<quint16>(~mask));
        }
    }
}

bool convertModbusYkCommand(const ModbusYkRule& rule, int operType, quint16* targetAddr,
                            quint16* modbusValue, QString* error)
{
    // operType: 1/204 为合闸，0/2/51 为分闸/急停。
    const bool isClose = (operType == 1 || operType == 204);
    const quint32 addr = static_cast<quint32>(rule.regAddr)
                         + static_cast<quint32>(isClose ? rule.onAddrOffset : rule.offAddrOffset);
    if (addr > 0xFFFFu) {
        setError(error, QStringLiteral("YK目标地址超出 65535"));
        return false;
    }
    if (targetAddr != nullptr) {
        *targetAddr = static_cast<quint16>(addr);
    }
    if (modbusValue != nullptr) {
        *modbusValue = isClose ? rule.onValue : rule.offValue;
    }
    return true;
}

bool convertModbusYkbCommand(const ModbusYkbRule& rule, int operType, double directSettingValue,
                             quint16* targetAddr, quint16* fieldValue, QString* error)
{
    const quint32 maxVal = maxBitFieldValue(rule.bitWidth);
    if (rule.directValueMode) {
        if (!std::isfinite(directSettingValue)) {
            setError(error, QStringLiteral("YKB直写值不是有限数"));
            return false;
        }
        double intPart = 0.0;
        if (std::modf(directSettingValue, &intPart) != 0.0 || intPart < 0.0
            || intPart > static_cast<double>(maxVal)) {
            setError(error, QStringLiteral("YKB直写值超出位宽范围"));
            return false;
        }
        if (targetAddr != nullptr) {
            *targetAddr = rule.regAddr;
        }
        if (fieldValue != nullptr) {
            *fieldValue = static_cast<quint16>(intPart);
        }
        return true;
    }

    const bool isClose = (operType == 1 || operType == 204);
    const quint32 addr = static_cast<quint32>(rule.regAddr)
                         + static_cast<quint32>(isClose ? rule.onAddrOffset : rule.offAddrOffset);
    const quint16 regCount = modbusBitFieldRegisterCount(rule.bitOffset, rule.bitWidth);
    if (addr + regCount - 1u > 0xFFFFu) {
        setError(error, QStringLiteral("YKB目标地址超出 65535"));
        return false;
    }
    if (targetAddr != nullptr) {
        *targetAddr = static_cast<quint16>(addr);
    }
    if (fieldValue != nullptr) {
        *fieldValue = isClose ? rule.onValue : rule.offValue;
    }
    return true;
}

bool encodeModbusYtRegisters(const ModbusYtRule& rule, double adjustedValue,
                             QVector<quint16>* outRegisters, QString* error)
{
    if (outRegisters == nullptr || !std::isfinite(adjustedValue)) {
        setError(error, QStringLiteral("YT设定值不是有限数"));
        return false;
    }
    outRegisters->clear();
    switch (rule.dataType) {
    case ModbusYtType::Int16: {
        qint64 rounded = 0;
        if (!roundYtInt64(adjustedValue, -32768.0, 65536.0, &rounded)) {
            setError(error, QStringLiteral("YT换算值超出16位寄存器范围"));
            return false;
        }
        const quint16 word =
            convertWord16(static_cast<quint16>(static_cast<qint64>(rounded)), rule.byteOrder);
        outRegisters->append(word);
        return true;
    }
    case ModbusYtType::Float32: {
        if (std::fabs(adjustedValue) > 3.4028234663852886e38) {
            setError(error, QStringLiteral("YT换算值超出32位单精度浮点范围"));
            return false;
        }
        const float f = static_cast<float>(adjustedValue);
        quint32 bits = 0;
        std::memcpy(&bits, &f, sizeof(bits));
        encodeWords32(bits, rule.byteOrder, outRegisters);
        return true;
    }
    case ModbusYtType::Int32: {
        qint64 rounded = 0;
        if (!roundYtInt64(adjustedValue, -2147483648.0, 4294967296.0, &rounded)) {
            setError(error, QStringLiteral("YT换算值超出32位寄存器范围"));
            return false;
        }
        encodeWords32(static_cast<quint32>(rounded), rule.byteOrder, outRegisters);
        return true;
    }
    case ModbusYtType::Float64: {
        quint64 bits = 0;
        std::memcpy(&bits, &adjustedValue, sizeof(bits));
        encodeWords64(bits, rule.byteOrder, outRegisters);
        return true;
    }
    case ModbusYtType::Int64: {
        qint64 rounded = 0;
        if (!roundYtInt64(adjustedValue, -9223372036854775808.0, 9223372036854775808.0,
                          &rounded)) {
            setError(error, QStringLiteral("YT换算值超出64位寄存器范围"));
            return false;
        }
        encodeWords64(static_cast<quint64>(rounded), rule.byteOrder, outRegisters);
        return true;
    }
    }
    return false;
}

bool convertModbusYtbValue(const ModbusYtbRule& rule, double settingValue, quint16* outFieldValue,
                           QString* error)
{
    if (!std::isfinite(settingValue)) {
        setError(error, QStringLiteral("YTB设定值必须是有限数"));
        return false;
    }
    double intPart = 0.0;
    if (std::modf(settingValue, &intPart) != 0.0) {
        setError(error, QStringLiteral("YTB仅支持整数值"));
        return false;
    }
    if (intPart < 0.0) {
        setError(error, QStringLiteral("YTB设定值不能为负数"));
        return false;
    }
    const quint32 maxField = maxBitFieldValue(rule.bitWidth);
    if (intPart > static_cast<double>(maxField)) {
        setError(error, QStringLiteral("YTB设定值超出位宽允许范围"));
        return false;
    }
    const quint32 raw = static_cast<quint32>(intPart);
    if (rule.dataType == 0 && raw > rule.maxValue) {
        setError(error, QStringLiteral("YTB设定值超出配置允许最大值"));
        return false;
    }
    if (outFieldValue != nullptr) {
        *outFieldValue = static_cast<quint16>(raw);
    }
    return true;
}

bool encodeModbusTimeSyncRegisters(const ModbusTimeSyncRule& rule, const QDateTime& dateTime,
                                   QVector<quint16>* outRegisters)
{
    if (!rule.enabled || outRegisters == nullptr || rule.registerCount == 0
        || !dateTime.isValid()) {
        return false;
    }
    const QDate d = dateTime.date();
    const QTime t = dateTime.time();
    outRegisters->clear();
    outRegisters->reserve(rule.registerCount);

    const QString pos = rule.timePosition.trimmed().toUpper();
    if (pos == QStringLiteral("BCD") && rule.registerCount >= 3) {
        // 紧凑 BCD 格式：每字装两个 BCD 字节（年低两位/月、日/时、分/秒）。
        outRegisters->append(static_cast<quint16>((toBcdByte(d.year() % 100) << 8)
                                                  | toBcdByte(d.month())));
        outRegisters->append(
            static_cast<quint16>((toBcdByte(d.day()) << 8) | toBcdByte(t.hour())));
        outRegisters->append(
            static_cast<quint16>((toBcdByte(t.minute()) << 8) | toBcdByte(t.second())));
        while (outRegisters->size() < static_cast<int>(rule.registerCount)) {
            outRegisters->append(static_cast<quint16>(t.msec()));
        }
        return true;
    }

    // 缺省标准多寄存器顺序：年、月、日、时、分、秒、毫秒。
    const quint16 fields[7] = {
        static_cast<quint16>(d.year()),   static_cast<quint16>(d.month()),
        static_cast<quint16>(d.day()),    static_cast<quint16>(t.hour()),
        static_cast<quint16>(t.minute()), static_cast<quint16>(t.second()),
        static_cast<quint16>(t.msec())
    };
    for (int i = 0; i < static_cast<int>(rule.registerCount); ++i) {
        outRegisters->append(i < 7 ? fields[i] : static_cast<quint16>(0));
    }
    return true;
}

}  // namespace protocol
}  // namespace arp
