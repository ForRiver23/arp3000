#ifndef ARP_PROTOCOL_MODBUS_MODEL_H
#define ARP_PROTOCOL_MODBUS_MODEL_H

#include "arp/protocol/export.h"

#include <QtCore/QDateTime>
#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtCore/QVector>
#include <QtCore/QtGlobal>

namespace arp {
namespace protocol {

// Modbus 寄存器字节序（与现场装置保留参数 param 低 8 位编码一致）：
//   0 = ABCD（标准大端：高字在前，字内高字节在前；16 位为 AB）
//   1 = DCBA（完全小端反转：低字在前，且每字内高低字节交换；16 位为 BA）
//   2 = BADC（字内字节交换：高字在前，每 16 位字内高低字节交换；16 位为 BA）
//   3 = CDAB（字交换：低字在前，字内保持高字节在前；64 位按相邻 32 位字对交换）
enum class ModbusByteOrder {
    Normal = 0,
    Reverse = 1,
    Abnormal = 2,
    LowFirst = 3
};

// Modbus 遥测/遥脉数据类型（对应保留参数 YC / YM 的第 5 字段）：
//   0 = U16（无符号 16 位整数，1 寄存器）
//   1 = I16（有符号 16 位整数，1 寄存器）
//   2 = F32（IEEE 754 单精度浮点，2 寄存器）
//   3 = U32（无符号 32 位整数，2 寄存器）
//   4 = I32（有符号 32 位整数，2 寄存器）
//   5 = X16（有/无符号混合 16 位整数，由 signParam 按点位 bit 指定符号，1 寄存器）
//   6 = Y32（有/无符号混合 32 位整数，由 signParam 按点位 bit 指定符号，2 寄存器）
//   7 = F64（IEEE 754 双精度浮点，4 寄存器）
//   8 = BCD（16 位 4 位十进制 BCD 码，1 寄存器）
//   9 = U64（无符号 64 位整数，4 寄存器）
//  10 = BitSlice（A|起始位:位宽|... 或 A@步长|起始位:位宽|... 位段拆分，仅遥测支持）
enum class ModbusYcType {
    Uint16 = 0,
    Int16 = 1,
    Float32 = 2,
    Uint32 = 3,
    Int32 = 4,
    Mixed16 = 5,
    Mixed32 = 6,
    Double64 = 7,
    Bcd16 = 8,
    Uint64 = 9,
    BitSlice = 10
};

// Modbus 寄存器型遥信解析方式（对应保留参数 YX 在 FC03/FC04 下的第 5 字段）：
//   0 = 按 BIT 位展开（每寄存器 bit0..bit15 展开 16 个遥信点）
//   1 = 按 WORD 整字解析（每寄存器输出 1 个整字值）
//   2 = 取寄存器高字节（(reg >> 8) & 0xFF，每寄存器输出 1 个值）
//   3 = 取寄存器低字节（reg & 0xFF，每寄存器输出 1 个值）
//   4 = 按寄存器位域展开（每寄存器 bit0..bit15 展开 16 个遥信点）
enum class ModbusYxType {
    Bit = 0,
    Word = 1,
    HighByte = 2,
    LowByte = 3,
    BitField = 4
};

// Modbus 遥调编码类型（对应保留参数 YT 的第 5 字段）：
//   0 = 16 位整数（1 寄存器）
//   1 = 32 位单精度浮点（2 寄存器，需 FC16）
//   2 = 32 位整数（2 寄存器，需 FC16）
//   3 = 64 位双精度浮点（4 寄存器，需 FC16）
//   4 = 64 位整数（4 寄存器，需 FC16）
enum class ModbusYtType {
    Int16 = 0,
    Float32 = 1,
    Int32 = 2,
    Float64 = 3,
    Int64 = 4
};

struct ModbusBitSlice {
    quint16 startBit;
    quint8 bitWidth;

    ModbusBitSlice() : startBit(0), bitWidth(0) {}
    ModbusBitSlice(quint16 start, quint8 width) : startBit(start), bitWidth(width) {}
};

// 一帧（已按分解参数拆分后）遥测轮询与解码段。
struct ModbusYcSegment {
    quint8 functionCode;
    quint16 startAddr;
    quint16 registerCount;
    quint16 deviceIndex;
    ModbusYcType dataType;
    ModbusByteOrder byteOrder;
    quint32 signParam;
    quint16 decodedPointCount;
    QVector<ModbusBitSlice> bitSlices;

    ModbusYcSegment()
        : functionCode(3)
        , startAddr(0)
        , registerCount(1)
        , deviceIndex(1)
        , dataType(ModbusYcType::Uint16)
        , byteOrder(ModbusByteOrder::Normal)
        , signParam(0)
        , decodedPointCount(1)
        , bitSlices()
    {
    }
};

// 一帧（已按分解参数拆分后）遥信轮询与解码段。
// FC01/FC02 下 count 为线圈/离散量位数；FC03/FC04 下 count 为寄存器数。
struct ModbusYxSegment {
    quint8 functionCode;
    quint16 startAddr;
    quint16 count;
    quint16 deviceIndex;
    ModbusYxType dataType;
    quint16 onValue;
    quint16 decodedPointCount;

    ModbusYxSegment()
        : functionCode(1)
        , startAddr(0)
        , count(1)
        , deviceIndex(1)
        , dataType(ModbusYxType::Bit)
        , onValue(0)
        , decodedPointCount(1)
    {
    }
};

// 一帧（已按分解参数拆分后）遥脉轮询与解码段。
struct ModbusYmSegment {
    quint8 functionCode;
    quint16 startAddr;
    quint16 registerCount;
    quint16 deviceIndex;
    ModbusYcType dataType;
    ModbusByteOrder byteOrder;
    quint32 signParam;
    quint16 decodedPointCount;

    ModbusYmSegment()
        : functionCode(3)
        , startAddr(0)
        , registerCount(1)
        , deviceIndex(1)
        , dataType(ModbusYcType::Uint16)
        , byteOrder(ModbusByteOrder::Normal)
        , signParam(0)
        , decodedPointCount(1)
    {
    }
};

// 常规遥控规则（YK）：支持 FC05 单线圈、FC06 单寄存器及自定义合/分控制字与地址偏移。
struct ModbusYkRule {
    quint8 functionCode;
    quint16 regAddr;
    quint16 count;
    quint16 deviceIndex;
    quint16 onValue;
    quint16 offValue;
    quint16 onAddrOffset;
    quint16 offAddrOffset;
    quint32 selectMode;

    ModbusYkRule()
        : functionCode(5)
        , regAddr(0)
        , count(1)
        , deviceIndex(1)
        , onValue(0xFF00)
        , offValue(0x0000)
        , onAddrOffset(0)
        , offAddrOffset(0)
        , selectMode(0)
    {
    }
};

// 寄存器位/位域遥控规则（YKB）：经 FC03 读回后修改位域，再用 FC06/FC16 写回。
struct ModbusYkbRule {
    quint8 functionCode;
    quint16 regAddr;
    quint16 deviceIndex;
    quint16 bitOffset;
    quint8 bitWidth;
    bool directValueMode;
    quint16 onValue;
    quint16 offValue;
    quint16 onAddrOffset;
    quint16 offAddrOffset;
    quint32 selectMode;

    ModbusYkbRule()
        : functionCode(6)
        , regAddr(0)
        , deviceIndex(1)
        , bitOffset(0)
        , bitWidth(1)
        , directValueMode(false)
        , onValue(1)
        , offValue(0)
        , onAddrOffset(0)
        , offAddrOffset(0)
        , selectMode(0)
    {
    }
};

// 多类型遥调规则（YT）：支持 FC06/FC16 与 16/32/64 位整型及浮点、4 种字节序。
struct ModbusYtRule {
    quint8 functionCode;
    quint16 regAddr;
    quint16 count;
    quint16 deviceIndex;
    ModbusYtType dataType;
    ModbusByteOrder byteOrder;

    ModbusYtRule()
        : functionCode(6)
        , regAddr(0)
        , count(1)
        , deviceIndex(1)
        , dataType(ModbusYtType::Int16)
        , byteOrder(ModbusByteOrder::Normal)
    {
    }
};

// 寄存器位域遥调规则（YTB）：经 FC03 读回后修改无符号枚举位域，再用 FC06/FC16 写回。
struct ModbusYtbRule {
    quint8 functionCode;
    quint16 regAddr;
    quint16 deviceIndex;
    quint16 bitOffset;
    quint8 bitWidth;
    quint8 dataType;
    quint32 maxValue;

    ModbusYtbRule()
        : functionCode(6)
        , regAddr(0)
        , deviceIndex(1)
        , bitOffset(0)
        , bitWidth(1)
        , dataType(0)
        , maxValue(1)
    {
    }
};

// 校时规则（校时=<起始地址Hex>,<数量Hex>,<时间位置>）。
struct ModbusTimeSyncRule {
    bool enabled;
    quint16 regAddr;
    quint16 registerCount;
    QString timePosition;

    ModbusTimeSyncRule() : enabled(false), regAddr(0), registerCount(0), timePosition() {}
};

// 一台 Modbus 装置（或装置模板）完整的解析与下行规则模型。
struct ARP_PROTOCOL_EXPORT ModbusUnitModel {
    QVector<ModbusYcSegment> ycSegments;
    QVector<ModbusYxSegment> yxSegments;
    QVector<ModbusYmSegment> ymSegments;
    QVector<ModbusYkRule> ykRules;
    QVector<ModbusYkbRule> ykbRules;
    QVector<ModbusYtRule> ytRules;
    QVector<ModbusYtbRule> ytbRules;
    ModbusTimeSyncRule timeSync;
    QStringList rawRules;

    bool isEmpty() const
    {
        return ycSegments.isEmpty() && yxSegments.isEmpty() && ymSegments.isEmpty()
               && ykRules.isEmpty() && ykbRules.isEmpty() && ytRules.isEmpty()
               && ytbRules.isEmpty() && !timeSync.enabled;
    }

    bool hasPollSegments() const
    {
        return !ycSegments.isEmpty() || !yxSegments.isEmpty() || !ymSegments.isEmpty();
    }

    void clear() { *this = ModbusUnitModel(); }
};

ARP_PROTOCOL_EXPORT int modbusYcRegisterWidth(ModbusYcType type);
ARP_PROTOCOL_EXPORT int modbusYtRegisterWidth(ModbusYtType type);
ARP_PROTOCOL_EXPORT ModbusByteOrder parseModbusByteOrder(const QString& text,
                                                         ModbusByteOrder fallback);
ARP_PROTOCOL_EXPORT QString formatModbusByteOrder(ModbusByteOrder order);
ARP_PROTOCOL_EXPORT ModbusYcType parseModbusYcTypeName(const QString& text, ModbusYcType fallback,
                                                       bool* okOut = nullptr);
ARP_PROTOCOL_EXPORT QString formatModbusYcTypeName(ModbusYcType type);

// 判断一段 token（去除了可选 <param> 包裹后）是否是 Modbus 模型规则（含待报错的废弃 YS/遥设）。
ARP_PROTOCOL_EXPORT bool isModbusModelRuleToken(const QString& token);

// 解析单条规则（如 "YC=03,0000,80,1,2,0,0,0" 或 "<param>YKB=06,3104,1,5001</param>"）并追加到 model。
ARP_PROTOCOL_EXPORT bool parseModbusModelRule(const QString& rawLine, ModbusUnitModel* model,
                                              QString* error);

// 解析保留参数文本（支持 ';'、'\n'、'\r\n' 分隔）：
// - strictAllTokens=false 时，非规则项（如 RESPONSETIMEOUT=1000、备注文字）原样收集进 passthroughTokens；
// - strictAllTokens=true 时（界面规则编辑框校验），遇到不认识的非注释行立即返回错误。
ARP_PROTOCOL_EXPORT bool parseModbusModelText(const QString& text, ModbusUnitModel* model,
                                              bool strictAllTokens = false,
                                              QStringList* passthroughTokens = nullptr,
                                              QString* error = nullptr);

// 将新的规则列表替换进原有的保留信息串（保留原有的非 Modbus 规则键值，以 ';' 连接）。
ARP_PROTOCOL_EXPORT QString replaceModbusRulesInText(const QString& existingText,
                                                     const QStringList& ruleLines);

// 提取保留信息串中的全部 Modbus 规则行（去除首尾 <param> 标签）。
ARP_PROTOCOL_EXPORT QStringList extractModbusRuleLines(const QString& text);

// 按主列 + 溢出列顺序合并提取全部 Modbus 规则行（例如 CFGUNITMODEL 的 RES + RESINFO，
// 或 RTUNITINFO 的 RESINFO + RES）。
ARP_PROTOCOL_EXPORT QStringList extractCombinedModbusRuleLines(const QString& primaryText,
                                                               const QString& overflowText);

// 将规则列表按 UTF-8 字节上限拆分回写到主列与溢出列（各自保留原有的非 Modbus 键值）；
// 若超过两列总容量则返回 false 并填写 error。
ARP_PROTOCOL_EXPORT bool splitModbusRulesForColumns(const QString& existingPrimary,
                                                    int maxPrimaryUtf8Bytes,
                                                    const QString& existingOverflow,
                                                    int maxOverflowUtf8Bytes,
                                                    const QStringList& ruleLines,
                                                    QString* outPrimary,
                                                    QString* outOverflow,
                                                    QString* error = nullptr);

// 生成单条规则的中文可读摘要，供组态工具「保留参数」表格显示。
ARP_PROTOCOL_EXPORT QString describeModbusModelRule(const QString& ruleLine);

// ---- 上行数据解码 ----
ARP_PROTOCOL_EXPORT double decodeModbusYcValue(const quint16* rawRegs, int rawCount,
                                               ModbusYcType dataType, ModbusByteOrder byteOrder,
                                               quint32 signParam, int pointIndex = 0,
                                               bool* validOut = nullptr);

ARP_PROTOCOL_EXPORT QVector<double> decodeModbusYcSegment(const quint16* rawRegs, int rawCount,
                                                          const ModbusYcSegment& segment,
                                                          QVector<bool>* validFlags = nullptr);

ARP_PROTOCOL_EXPORT QVector<double> decodeModbusYmSegment(const quint16* rawRegs, int rawCount,
                                                          const ModbusYmSegment& segment,
                                                          QVector<bool>* validFlags = nullptr);

ARP_PROTOCOL_EXPORT QVector<double> decodeModbusYxRegisters(const quint16* rawRegs, int rawCount,
                                                            const ModbusYxSegment& segment);

// ---- 下行控制与设点编码 ----
ARP_PROTOCOL_EXPORT quint16 modbusBitFieldRegisterCount(quint16 bitOffset, quint8 bitWidth);

ARP_PROTOCOL_EXPORT void applyModbusRegisterBitField(QVector<quint16>* registers,
                                                     quint16 bitOffset, quint8 bitWidth,
                                                     quint16 fieldValue);

ARP_PROTOCOL_EXPORT bool convertModbusYkCommand(const ModbusYkRule& rule, int operType,
                                                quint16* targetAddr, quint16* modbusValue,
                                                QString* error = nullptr);

ARP_PROTOCOL_EXPORT bool convertModbusYkbCommand(const ModbusYkbRule& rule, int operType,
                                                 double directSettingValue, quint16* targetAddr,
                                                 quint16* fieldValue, QString* error = nullptr);

ARP_PROTOCOL_EXPORT bool encodeModbusYtRegisters(const ModbusYtRule& rule, double adjustedValue,
                                                 QVector<quint16>* outRegisters,
                                                 QString* error = nullptr);

ARP_PROTOCOL_EXPORT bool convertModbusYtbValue(const ModbusYtbRule& rule, double settingValue,
                                               quint16* outFieldValue, QString* error = nullptr);

ARP_PROTOCOL_EXPORT bool encodeModbusTimeSyncRegisters(const ModbusTimeSyncRule& rule,
                                                       const QDateTime& dateTime,
                                                       QVector<quint16>* outRegisters);

}  // namespace protocol
}  // namespace arp

#endif  // ARP_PROTOCOL_MODBUS_MODEL_H
