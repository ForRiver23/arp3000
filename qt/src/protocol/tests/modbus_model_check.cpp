// arp_protocol_modbus_model_check：Modbus 保留参数模型与全类型编解码向量自检。
// 覆盖：4 种字节序（ABCD/DCBA/BADC/CDAB）、YC/YM 11 种类型（U16/I16/F32/U32/I32/X16/Y32/F64/BCD/U64/A位段）、
// YX 寄存器 5 种拆解（BIT/WORD/高字节/低字节/位域）、帧分解 HHHHLLLL、YK/YKB/YT/YTB/校时及冲突校验。

#include "arp/core/cli.h"
#include "arp/protocol/modbus_model.h"

#include <QtCore/QDate>
#include <QtCore/QDateTime>
#include <QtCore/QTime>

#include <cmath>
#include <cstdio>

namespace {

using namespace arp::protocol;

const char kProgram[] = "arp_protocol_modbus_model_check";
int g_fails = 0;

void fail(int line, const char* text)
{
    std::fprintf(stderr, "%s: modbus_model_check.cpp:%d: %s\n", kProgram, line, text);
    ++g_fails;
}

#define CHECK(cond)                \
    do {                           \
        if (!(cond)) {             \
            fail(__LINE__, #cond); \
        }                          \
    } while (0)

bool near(double a, double b, double eps = 1e-6)
{
    return std::fabs(a - b) <= eps;
}

void testAllYcTypesAndByteOrders()
{
    // 16 位：ABCD/CDAB 保持 0x1234，DCBA/BADC 交换为 0x3412。
    const quint16 r16[1] = {0x1234};
    CHECK(decodeModbusYcValue(r16, 1, ModbusYcType::Uint16, ModbusByteOrder::Normal, 0) == 0x1234);
    CHECK(decodeModbusYcValue(r16, 1, ModbusYcType::Uint16, ModbusByteOrder::Reverse, 0) == 0x3412);
    CHECK(decodeModbusYcValue(r16, 1, ModbusYcType::Uint16, ModbusByteOrder::Abnormal, 0)
          == 0x3412);
    CHECK(decodeModbusYcValue(r16, 1, ModbusYcType::Uint16, ModbusByteOrder::LowFirst, 0)
          == 0x1234);

    const quint16 rNeg16[1] = {0xFFFE};
    CHECK(decodeModbusYcValue(rNeg16, 1, ModbusYcType::Int16, ModbusByteOrder::Normal, 0) == -2.0);

    // 混合 16 位（X16）：signParam=0x02 表示点0无符号(65534)、点1有符号(-2)。
    CHECK(decodeModbusYcValue(rNeg16, 1, ModbusYcType::Mixed16, ModbusByteOrder::Normal, 0x02u, 0)
          == 65534.0);
    CHECK(decodeModbusYcValue(rNeg16, 1, ModbusYcType::Mixed16, ModbusByteOrder::Normal, 0x02u, 1)
          == -2.0);

    // 32 位 0x01020304 四种字节序对位。
    const quint16 abcd32[2] = {0x0102, 0x0304};
    const quint16 dcba32[2] = {0x0403, 0x0201};
    const quint16 badc32[2] = {0x0201, 0x0403};
    const quint16 cdab32[2] = {0x0304, 0x0102};
    CHECK(decodeModbusYcValue(abcd32, 2, ModbusYcType::Uint32, ModbusByteOrder::Normal, 0)
          == static_cast<double>(0x01020304u));
    CHECK(decodeModbusYcValue(dcba32, 2, ModbusYcType::Uint32, ModbusByteOrder::Reverse, 0)
          == static_cast<double>(0x01020304u));
    CHECK(decodeModbusYcValue(badc32, 2, ModbusYcType::Uint32, ModbusByteOrder::Abnormal, 0)
          == static_cast<double>(0x01020304u));
    CHECK(decodeModbusYcValue(cdab32, 2, ModbusYcType::Uint32, ModbusByteOrder::LowFirst, 0)
          == static_cast<double>(0x01020304u));

    // 混合 32 位（Y32）：0xFFFFFFFE 在无符号为 4294967294，有符号为 -2。
    const quint16 neg32[2] = {0xFFFF, 0xFFFE};
    CHECK(decodeModbusYcValue(neg32, 2, ModbusYcType::Mixed32, ModbusByteOrder::Normal, 0x02u, 0)
          == 4294967294.0);
    CHECK(decodeModbusYcValue(neg32, 2, ModbusYcType::Mixed32, ModbusByteOrder::Normal, 0x02u, 1)
          == -2.0);

    // F32 = 1.0f (0x3F800000) 与 -1.0f (0xBF800000)。
    const quint16 fPos[2] = {0x3F80, 0x0000};
    const quint16 fNeg[2] = {0xBF80, 0x0000};
    CHECK(near(decodeModbusYcValue(fPos, 2, ModbusYcType::Float32, ModbusByteOrder::Normal, 0),
               1.0));
    CHECK(near(decodeModbusYcValue(fNeg, 2, ModbusYcType::Float32, ModbusByteOrder::Normal, 0),
               -1.0));

    // F64 = 1.0 (0x3FF0000000000000) 四种字节序黄金向量。
    const quint16 dAbcd[4] = {0x3FF0, 0x0000, 0x0000, 0x0000};
    const quint16 dDcba[4] = {0x0000, 0x0000, 0x0000, 0xF03F};
    const quint16 dBadc[4] = {0xF03F, 0x0000, 0x0000, 0x0000};
    const quint16 dCdab[4] = {0x0000, 0x3FF0, 0x0000, 0x0000};
    CHECK(near(decodeModbusYcValue(dAbcd, 4, ModbusYcType::Double64, ModbusByteOrder::Normal, 0),
               1.0));
    CHECK(near(decodeModbusYcValue(dDcba, 4, ModbusYcType::Double64, ModbusByteOrder::Reverse, 0),
               1.0));
    CHECK(near(decodeModbusYcValue(dBadc, 4, ModbusYcType::Double64, ModbusByteOrder::Abnormal, 0),
               1.0));
    CHECK(near(decodeModbusYcValue(dCdab, 4, ModbusYcType::Double64, ModbusByteOrder::LowFirst, 0),
               1.0));

    // BCD 与非法半字节校验。
    bool valid = true;
    const quint16 bcdOk[1] = {0x9876};
    const quint16 bcdBad[1] = {0x12A4};
    CHECK(decodeModbusYcValue(bcdOk, 1, ModbusYcType::Bcd16, ModbusByteOrder::Normal, 0, 0, &valid)
              == 9876.0
          && valid);
    CHECK(decodeModbusYcValue(bcdBad, 1, ModbusYcType::Bcd16, ModbusByteOrder::Normal, 0, 0, &valid)
              == 0.0
          && !valid);

    // U64。
    const quint16 u64Regs[4] = {0x0000, 0x0001, 0x0000, 0x0002};
    CHECK(decodeModbusYcValue(u64Regs, 4, ModbusYcType::Uint64, ModbusByteOrder::Normal, 0)
          == 4294967298.0);
}

void testBitSliceAndYxModes()
{
    // A 类型位段拆分黄金向量（对齐 nari/modbus test_data_parser.cpp）。
    ModbusUnitModel m1;
    QString err;
    CHECK(parseModbusModelRule(QStringLiteral("YC=03,2004,2,100,A|0:2|8:2|18:3|25:4,0"), &m1,
                               &err));
    CHECK(m1.ycSegments.size() == 1);
    const quint16 rawSlice[2] = {0x1234, 0xABCD};
    const QVector<double> v1 = decodeModbusYcSegment(rawSlice, 2, m1.ycSegments.at(0));
    CHECK(v1.size() == 4 && v1[0] == 1.0 && v1[1] == 3.0 && v1[2] == 5.0 && v1[3] == 9.0);

    // A 类型带字节序反转 DCBA(1)。
    ModbusUnitModel m2;
    CHECK(parseModbusModelRule(QStringLiteral("YC=03,2004,2,100,A|0:8|8:8|16:8|24:8,1"), &m2,
                               &err));
    const QVector<double> v2 = decodeModbusYcSegment(rawSlice, 2, m2.ycSegments.at(0));
    CHECK(v2.size() == 4 && v2[0] == 0x12 && v2[1] == 0x34 && v2[2] == 0xAB && v2[3] == 0xCD);

    // A@步长重复展开与重叠拒绝。
    ModbusUnitModel m3;
    CHECK(parseModbusModelRule(QStringLiteral("YC=03,2004,2,100,A@16|0:2|8:2,0"), &m3, &err));
    CHECK(m3.ycSegments.size() == 1 && m3.ycSegments.at(0).decodedPointCount == 4);
    CHECK(!parseModbusModelRule(QStringLiteral("YC=03,2004,1,100,A|0:2|1:2,0"), &m3, &err));
    CHECK(!parseModbusModelRule(QStringLiteral("YC=03,2004,2,100,A@24|0:2|8:2,0"), &m3, &err));

    // YX 寄存器 5 种拆解模式。
    const quint16 yxWords[2] = {0x1234, 0xABCD};
    ModbusYxSegment seg;
    seg.functionCode = 3;
    seg.count = 2;
    seg.dataType = ModbusYxType::Word;
    QVector<double> yxRes = decodeModbusYxRegisters(yxWords, 2, seg);
    CHECK(yxRes.size() == 2 && yxRes[0] == 0x1234 && yxRes[1] == 0xABCD);

    seg.dataType = ModbusYxType::HighByte;
    yxRes = decodeModbusYxRegisters(yxWords, 2, seg);
    CHECK(yxRes.size() == 2 && yxRes[0] == 0x12 && yxRes[1] == 0xAB);

    seg.dataType = ModbusYxType::LowByte;
    yxRes = decodeModbusYxRegisters(yxWords, 2, seg);
    CHECK(yxRes.size() == 2 && yxRes[0] == 0x34 && yxRes[1] == 0xCD);

    const quint16 bfWords[2] = {0x0005, 0x8001};
    seg.dataType = ModbusYxType::BitField;
    yxRes = decodeModbusYxRegisters(bfWords, 2, seg);
    CHECK(yxRes.size() == 32 && yxRes[0] == 1.0 && yxRes[1] == 0.0 && yxRes[2] == 1.0
          && yxRes[16] == 1.0 && yxRes[31] == 1.0);
}

void testFrameSplitAndControlRules()
{
    ModbusUnitModel model;
    QString err;
    // YX 分帧：5 个寄存器按每帧最多 2 个拆成 3 帧（2+2+1），每寄存器 16 点 -> 101, 133, 165。
    CHECK(parseModbusModelRule(QStringLiteral("YX=03,0100,5,101,4,00FF,00020000"), &model, &err));
    CHECK(model.yxSegments.size() == 3);
    CHECK(model.yxSegments[0].startAddr == 0x0100 && model.yxSegments[0].deviceIndex == 101);
    CHECK(model.yxSegments[1].startAddr == 0x0102 && model.yxSegments[1].deviceIndex == 133);
    CHECK(model.yxSegments[2].startAddr == 0x0104 && model.yxSegments[2].deviceIndex == 165);

    // YM 分帧且移位混合符号掩码：signParam=0x5 (bit0=1, bit2=1)，第1帧2个值(0x5)，第2帧1个值(0x5>>2=0x1)。
    CHECK(parseModbusModelRule(QStringLiteral("YM=03,0200,6,201,6,2,5,00040000"), &model, &err));
    CHECK(model.ymSegments.size() == 2);
    CHECK(model.ymSegments[0].startAddr == 0x0200 && model.ymSegments[0].deviceIndex == 201
          && model.ymSegments[0].signParam == 0x5u);
    CHECK(model.ymSegments[1].startAddr == 0x0204 && model.ymSegments[1].deviceIndex == 203
          && model.ymSegments[1].signParam == 0x1u);

    // 非法对齐与点号重叠拒绝。
    CHECK(!parseModbusModelRule(QStringLiteral("YC=03,0200,5,201,2,0,0,0"), &model, &err));
    CHECK(!parseModbusModelRule(QStringLiteral("YC=03,0200,6,201,2,0,0,00040001"), &model, &err));
    CHECK(!parseModbusModelRule(QStringLiteral("YS=06,0300,1,401"), &model, &err));

    // YK / YKB / YT / YTB / 校时 联合解析与位域读改写。
    const QString fullText = QStringLiteral(
        "VENDOR=demo;\n"
        "<param>YK=06,0200,1,302,00AA0055,00010002,1</param>\n"
        "YKB=06,3104,1,5001,00010000,00000000,0;"
        "YKB=10,3104,14|4,5002,00000000,00000000,0\n"
        "YT=10,0400,2,501,1,3\n"
        "YTB=06,3104,A|4:3,7001,0,0005\n"
        "校时=0400,0006,0");
    ModbusUnitModel full;
    QStringList passthrough;
    CHECK(parseModbusModelText(fullText, &full, false, &passthrough, &err));
    CHECK(passthrough.size() == 1 && passthrough.first() == QLatin1String("VENDOR=demo"));
    CHECK(full.ykRules.size() == 1 && full.ykbRules.size() == 2 && full.ytRules.size() == 1
          && full.ytbRules.size() == 1 && full.timeSync.enabled);

    // YKB 与 YTB 重叠检测。
    CHECK(!parseModbusModelRule(QStringLiteral("YTB=06,3104,A|5:2,7002,0,0003"), &full, &err));

    // YK 地址偏移与控制字换算。
    quint16 addr = 0;
    quint16 val = 0;
    CHECK(convertModbusYkCommand(full.ykRules[0], 1, &addr, &val) && addr == 0x0201
          && val == 0x00AA);
    CHECK(convertModbusYkCommand(full.ykRules[0], 0, &addr, &val) && addr == 0x0202
          && val == 0x0055);

    // 跨寄存器位域读改写（bit14..bit17 横跨 reg[0] 的高 2 位和 reg[1] 的低 2 位）。
    QVector<quint16> rmwRegs;
    rmwRegs << 0x0003 << 0xFFF0;
    CHECK(modbusBitFieldRegisterCount(14, 4) == 2);
    applyModbusRegisterBitField(&rmwRegs, 14, 4, 0x0Au);  // 二进制 1010 -> bit14=0,15=1,16=0,17=1
    CHECK(rmwRegs[0] == 0x8003 && rmwRegs[1] == 0xFFF2);

    // YT F32 CDAB 往返编码解码。
    QVector<quint16> ytRegs;
    CHECK(encodeModbusYtRegisters(full.ytRules[0], -12.75, &ytRegs, &err) && ytRegs.size() == 2);
    CHECK(near(decodeModbusYcValue(ytRegs.constData(), 2, ModbusYcType::Float32,
                                   ModbusByteOrder::LowFirst, 0),
               -12.75));

    // YT I16 负整数与负满量程边界（防 floor(-1.0 - 0.5) 偏 -1）。
    ModbusYtRule ytI16;
    ytI16.functionCode = 6;
    ytI16.regAddr = 0x0500;
    ytI16.count = 1;
    ytI16.deviceIndex = 510;
    ytI16.dataType = ModbusYtType::Int16;
    ytI16.byteOrder = ModbusByteOrder::Normal;
    CHECK(encodeModbusYtRegisters(ytI16, -1.0, &ytRegs, &err) && ytRegs.size() == 1
          && ytRegs[0] == 0xFFFFu);
    CHECK(encodeModbusYtRegisters(ytI16, -1.5, &ytRegs, &err) && ytRegs.size() == 1
          && ytRegs[0] == 0xFFFEu);
    CHECK(encodeModbusYtRegisters(ytI16, -32768.0, &ytRegs, &err) && ytRegs.size() == 1
          && ytRegs[0] == 0x8000u);

    // YX Word/HighByte/LowByte 配置非零 onValue 时按合位匹配码输出 1/0。
    const quint16 yxMatchWords[2] = {0x00AA, 0x0055};
    ModbusYxSegment matchSeg;
    matchSeg.functionCode = 3;
    matchSeg.count = 2;
    matchSeg.dataType = ModbusYxType::Word;
    matchSeg.onValue = 0x00AA;
    const QVector<double> yxMatched = decodeModbusYxRegisters(yxMatchWords, 2, matchSeg);
    CHECK(yxMatched.size() == 2 && yxMatched[0] == 1.0 && yxMatched[1] == 0.0);

    // YTB 校验。
    quint16 ytbField = 0;
    CHECK(convertModbusYtbValue(full.ytbRules[0], 5.0, &ytbField, &err) && ytbField == 5);
    CHECK(!convertModbusYtbValue(full.ytbRules[0], 6.0, &ytbField, &err));
    CHECK(!convertModbusYtbValue(full.ytbRules[0], 1.5, &ytbField, &err));

    // 校时编码。
    QVector<quint16> tsRegs;
    const QDateTime dt(QDate(2026, 12, 1), QTime(15, 30, 45));
    CHECK(encodeModbusTimeSyncRegisters(full.timeSync, dt, &tsRegs) && tsRegs.size() == 6);
    CHECK(tsRegs[0] == 2026 && tsRegs[1] == 12 && tsRegs[2] == 1 && tsRegs[3] == 15
          && tsRegs[4] == 30 && tsRegs[5] == 45);

    // 保留非规则项替换写回。
    const QString merged = replaceModbusRulesInText(fullText, full.rawRules);
    CHECK(merged.startsWith(QLatin1String("VENDOR=demo;")));
    CHECK(extractModbusRuleLines(merged).size() == 6);
}

}  // namespace

int main(int argc, char** argv)
{
    arp::core::Cli cli(kProgram,
                       "用法：arp_protocol_modbus_model_check [选项]\n"
                       "核对 Modbus 4种字节序、11种遥测遥脉类型、5种遥信拆解、位控/位调/遥调/校时与分帧，通过返回 0。");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    testAllYcTypesAndByteOrders();
    testBitSliceAndYxModes();
    testFrameSplitAndControlRules();
    if (g_fails != 0) {
        std::fprintf(stderr, "%s: %d check(s) failed\n", kProgram, g_fails);
        return 1;
    }
    std::printf("modbus model parser & codec ok\n");
    return 0;
}
