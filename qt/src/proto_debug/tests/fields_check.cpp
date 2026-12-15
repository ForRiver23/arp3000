// arp_proto_debug_fields_check：报文逐字段解析自检（ctest proto_debug_fields）。
//
// 用法：arp_proto_debug_fields_check [--help | --version]
//
// 用构造的帧核对 IEC 104（U、S、I 格式，SQ=0 与 SQ=1，测量值、单点带 CP56Time2a 时标、单命令、
// 总召唤）、IEC 103（单字符、定长帧、变长帧的带时标报文与被测值）、Modbus TCP（请求、应答、
// 异常应答）、
// Modbus RTU（请求、应答、CRC）每一项的层级、字节偏移、字节数、名称和取值；再核对各种解析失败
// （启动字符、长度、信息体不完整、类型不认识、多出字节、校验和、CRC、协议标识、规约不认识）
// 给出的失败位置和原因。全部通过返回 0。

#include "arp/proto_debug/frame_fields.h"

#include <QCoreApplication>
#include <QStringList>

#include <cstdio>

namespace {

using arp::proto_debug::FrameField;
using arp::proto_debug::FrameFields;
using arp::proto_debug::FrameProtocol;
using arp::proto_debug::parseFrameFields;

const char kProgram[] = "arp_proto_debug_fields_check";

int gTotal = 0;
int gFailed = 0;

void expect(bool ok, const QString& what) {
    ++gTotal;
    if (!ok) {
        ++gFailed;
        std::fprintf(stderr, "%s: 失败：%s\n", kProgram, what.toUtf8().constData());
    }
}

QByteArray hex(const char* text) { return QByteArray::fromHex(QByteArray(text)); }

// 按名称找第 n 个（从 0 起）同名项。
const FrameField* findField(const FrameFields& parsed, const QString& name, int nth = 0) {
    for (int i = 0; i < parsed.fields.size(); ++i) {
        if (parsed.fields.at(i).name == name && nth-- == 0) {
            return &parsed.fields.at(i);
        }
    }
    return nullptr;
}

// 核对一项：层级、偏移、字节数，取值以 valuePrefix 开头。
void expectField(const FrameFields& parsed, const QString& name, int level, int offset, int length,
                 const QString& valuePrefix, const QString& label, int nth = 0) {
    const FrameField* field = findField(parsed, name, nth);
    if (field == nullptr) {
        expect(false, QStringLiteral("%1：没有「%2」").arg(label, name));
        return;
    }
    expect(field->level == level && field->offset == offset && field->length == length &&
               field->value.startsWith(valuePrefix),
           QStringLiteral("%1：「%2」应为 层级 %3 偏移 %4 长 %5 取值「%6…」，实际 %7 %8 %9「%10」")
               .arg(label, name)
               .arg(level)
               .arg(offset)
               .arg(length)
               .arg(valuePrefix)
               .arg(field->level)
               .arg(field->offset)
               .arg(field->length)
               .arg(field->value));
}

void expectFailure(const FrameFields& parsed, int offset, const QString& reasonPart,
                   const QString& label) {
    const bool lastIsFailure = !parsed.fields.isEmpty() &&
                               parsed.fields.last().name == QStringLiteral("解析失败") &&
                               parsed.fields.last().offset == offset;
    expect(!parsed.ok && parsed.errorOffset == offset && parsed.error.contains(reasonPart) &&
               lastIsFailure,
           QStringLiteral("%1：应在第 %2 字节失败（含「%3」），实际 ok=%4 位置 %5「%6」")
               .arg(label)
               .arg(offset)
               .arg(reasonPart)
               .arg(parsed.ok)
               .arg(parsed.errorOffset)
               .arg(parsed.error));
}

void checkIec104() {
    const FrameProtocol p = FrameProtocol::Iec104;
    FrameFields f = parseFrameFields(p, hex("680407000000"), true);
    expect(f.ok && f.protocol == QStringLiteral("IEC 104"), QStringLiteral("104 U 帧解析成功"));
    expectField(f, QStringLiteral("APCI"), 0, 0, 6, QStringLiteral("U 格式 STARTDT 生效"),
                QStringLiteral("104 U"));
    expectField(f, QStringLiteral("APDU 长度"), 1, 1, 1, QStringLiteral("4 字节"),
                QStringLiteral("104 U"));
    expectField(f, QStringLiteral("功能"), 2, 2, 1, QStringLiteral("STARTDT 生效"),
                QStringLiteral("104 U"));

    f = parseFrameFields(p, hex("680401000A00"), false);
    expectField(f, QStringLiteral("接收序号 N(R)"), 2, 4, 2, QStringLiteral("5"),
                QStringLiteral("104 S"));

    // I 格式，M_ME_NC_1，SQ=0 两个信息体，突发，公共地址 1：4001H 12.5 正常、4002H -1 IV。
    const QByteArray measurands =
        hex("681A02000400"
            "0D0203000100"
            "014000"
            "00004841"
            "00"
            "024000"
            "000080BF"
            "80");
    f = parseFrameFields(p, measurands, false);
    expect(f.ok, QStringLiteral("104 M_ME_NC_1 解析成功：") + f.error);
    expectField(f, QStringLiteral("发送序号 N(S)"), 2, 2, 2, QStringLiteral("1"),
                QStringLiteral("104 I"));
    expectField(f, QStringLiteral("接收序号 N(R)"), 2, 4, 2, QStringLiteral("2"),
                QStringLiteral("104 I"));
    expectField(f, QStringLiteral("ASDU"), 0, 6, 22, QStringLiteral("M_ME_NC_1"),
                QStringLiteral("104 I"));
    expectField(f, QStringLiteral("类型标识"), 1, 6, 1, QStringLiteral("13 M_ME_NC_1"),
                QStringLiteral("104 I"));
    expectField(f, QStringLiteral("可变结构限定词"), 1, 7, 1, QStringLiteral("SQ=0"),
                QStringLiteral("104 I"));
    expectField(f, QStringLiteral("传送原因"), 1, 8, 1, QStringLiteral("3 突发"),
                QStringLiteral("104 I"));
    expectField(f, QStringLiteral("公共地址"), 1, 10, 2, QStringLiteral("1"),
                QStringLiteral("104 I"));
    expectField(f, QStringLiteral("信息体 1"), 1, 12, 8, QStringLiteral("地址 16385"),
                QStringLiteral("104 I"));
    expectField(f, QStringLiteral("信息体地址"), 2, 12, 3, QStringLiteral("16385"),
                QStringLiteral("104 I"));
    expectField(f, QStringLiteral("短浮点数"), 2, 15, 4, QStringLiteral("12.5"),
                QStringLiteral("104 I"));
    expectField(f, QStringLiteral("品质 QDS"), 2, 19, 1, QStringLiteral("正常"),
                QStringLiteral("104 I"));
    expectField(f, QStringLiteral("信息体 2"), 1, 20, 8, QStringLiteral("地址 16386"),
                QStringLiteral("104 I"));
    expectField(f, QStringLiteral("短浮点数"), 2, 23, 4, QStringLiteral("-1"),
                QStringLiteral("104 I 第二个"), 1);
    expectField(f, QStringLiteral("品质 QDS"), 2, 27, 1, QStringLiteral("IV 无效"),
                QStringLiteral("104 I 第二个"), 1);

    // M_SP_TB_1，SQ=1 两个信息体（只有首个带地址），带 CP56Time2a。
    const QByteArray events =
        hex("681D"
            "00000000"
            "1E820300"
            "0100"
            "E80300"
            "01"
            "7B3B1E08"
            "0F0B1A"
            "00"
            "7B3B1E080F0B1A");
    f = parseFrameFields(p, events, false);
    expect(f.ok, QStringLiteral("104 M_SP_TB_1 SQ=1 解析成功：") + f.error);
    expectField(f, QStringLiteral("信息体 1"), 1, 12, 11, QStringLiteral("地址 1000"),
                QStringLiteral("104 SQ=1"));
    expectField(f, QStringLiteral("单点值 SPI"), 2, 15, 1, QStringLiteral("1 合"),
                QStringLiteral("104 SQ=1"));
    expectField(f, QStringLiteral("时标 CP56Time2a"), 2, 16, 7,
                QStringLiteral("2026-11-15 08:30:15.227"), QStringLiteral("104 SQ=1"));
    expectField(f, QStringLiteral("信息体 2"), 1, 23, 8, QStringLiteral("地址 1001"),
                QStringLiteral("104 SQ=1 第二个不带地址"));
    expectField(f, QStringLiteral("单点值 SPI"), 2, 23, 1, QStringLiteral("0 分"),
                QStringLiteral("104 SQ=1 第二个"), 1);
    expect(findField(f, QStringLiteral("信息体地址"), 1) == nullptr,
           QStringLiteral("104 SQ=1：第二个信息体不应有地址项"));

    f = parseFrameFields(p,
                         hex("680E00000000"
                             "2D010600"
                             "0100"
                             "1F0000"
                             "81"),
                         true);
    expectField(f, QStringLiteral("单命令 SCO"), 2, 15, 1, QStringLiteral("合，选择"),
                QStringLiteral("104 C_SC_NA_1"));
    expectField(f, QStringLiteral("传送原因"), 1, 8, 1, QStringLiteral("6 激活"),
                QStringLiteral("104 C_SC_NA_1"));
    f = parseFrameFields(p,
                         hex("680E00000000"
                             "64014700"
                             "0100"
                             "000000"
                             "14"),
                         false);
    expectField(f, QStringLiteral("传送原因"), 1, 8, 1,
                QStringLiteral("7 激活确认，P/N=1 否定确认"), QStringLiteral("104 C_IC_NA_1 否定"));
    expectField(f, QStringLiteral("召唤限定词 QOI"), 2, 15, 1, QStringLiteral("20 站召唤"),
                QStringLiteral("104 C_IC_NA_1"));

    // 失败。
    expectFailure(parseFrameFields(p, hex("690407000000"), false), 0, QStringLiteral("68H"),
                  QStringLiteral("104 启动字符"));
    expectFailure(parseFrameFields(p, hex("680E000000000D01"), false), 1, QStringLiteral("对不上"),
                  QStringLiteral("104 长度"));
    QByteArray shortObjects = measurands;
    shortObjects[7] = 0x03;  // 说有 3 个信息体，只给了 2 个
    expectFailure(parseFrameFields(p, shortObjects, false), 28,
                  QStringLiteral("第 3 个信息体不完整"), QStringLiteral("104 信息体不完整"));
    FrameFields bad = parseFrameFields(p,
                                       hex("680E00000000"
                                           "C8010300"
                                           "0100"
                                           "010000"
                                           "00"),
                                       false);
    expectFailure(bad, 6, QStringLiteral("200"), QStringLiteral("104 类型不认识"));
    expect(findField(bad, QStringLiteral("公共地址")) != nullptr,
           QStringLiteral("104 类型不认识：失败之前的 ASDU 头照样给出"));
    QByteArray extra = measurands;
    extra[7] = 0x01;  // 说只有 1 个信息体
    expectFailure(parseFrameFields(p, extra, false), 20, QStringLiteral("多出 8 字节"),
                  QStringLiteral("104 多出字节"));

    // COMM-23 回归：2..5 字节截断畸形 104 APCI 帧不得预读越界控制域并误标为「I 格式」。
    const char* shortHexes[] = {"6804", "680407", "68040000", "6804000000"};
    for (size_t i = 0; i < sizeof(shortHexes) / sizeof(shortHexes[0]); ++i) {
        FrameFields trunc = parseFrameFields(p, hex(shortHexes[i]), false);
        expect(!trunc.ok, QStringLiteral("104 截断帧应解析失败：") + QLatin1String(shortHexes[i]));
        const FrameField* apci = findField(trunc, QStringLiteral("APCI"));
        expect(apci != nullptr && !apci->value.contains(QStringLiteral("I 格式")),
               QStringLiteral("104 2..5B 截断帧不得误标为 I 格式：") + QLatin1String(shortHexes[i]));
    }
}

void checkIec103() {
    const FrameProtocol p = FrameProtocol::Iec103;
    FrameFields f = parseFrameFields(p, hex("E5"), false);
    expectField(f, QStringLiteral("单字符"), 0, 0, 1, QStringLiteral("E5H"),
                QStringLiteral("103 E5"));
    f = parseFrameFields(p, hex("105A015B16"), true);
    expect(f.ok, QStringLiteral("103 定长帧解析成功：") + f.error);
    expectField(f, QStringLiteral("控制域"), 0, 1, 1, QStringLiteral("启动站，10 召唤一级用户数据"),
                QStringLiteral("103 定长帧"));
    expectField(f, QStringLiteral("FCV 帧计数有效位"), 1, 1, 1, QStringLiteral("1"),
                QStringLiteral("103 定长帧"));
    expectField(f, QStringLiteral("校验和"), 0, 3, 1, QStringLiteral("5BH"),
                QStringLiteral("103 定长帧"));
    expectFailure(parseFrameFields(p, hex("105A015C16"), true), 3, QStringLiteral("校验和不对"),
                  QStringLiteral("103 校验和"));

    // 变长帧：从动站以数据响应，TI 1（带时标的报文），自发，FUN 160 INF 16，合，08:30:15.227。
    QByteArray event =
        hex("680E0E68"
            "0801"
            "01810101A010"
            "02"
            "7B3B1E08"
            "05");
    int sum = 0;
    for (int i = 4; i < event.size(); ++i) {
        sum += static_cast<quint8>(event.at(i));
    }
    event.append(static_cast<char>(sum & 0xFF));
    event.append('\x16');
    f = parseFrameFields(p, event, false);
    expect(f.ok, QStringLiteral("103 变长帧解析成功：") + f.error);
    expectField(f, QStringLiteral("控制域"), 0, 4, 1, QStringLiteral("从动站，8 以数据响应请求"),
                QStringLiteral("103 变长帧"));
    expectField(f, QStringLiteral("类型标识"), 1, 6, 1, QStringLiteral("1 带时标的报文"),
                QStringLiteral("103 变长帧"));
    expectField(f, QStringLiteral("传送原因"), 1, 8, 1, QStringLiteral("1 自发"),
                QStringLiteral("103 变长帧"));
    expectField(f, QStringLiteral("功能类型 FUN"), 1, 10, 1, QStringLiteral("160"),
                QStringLiteral("103 变长帧"));
    expectField(f, QStringLiteral("双点信息 DPI"), 1, 12, 1, QStringLiteral("2 合"),
                QStringLiteral("103 变长帧"));
    expectField(f, QStringLiteral("四字节时标"), 1, 13, 4, QStringLiteral("08:30:15.227"),
                QStringLiteral("103 变长帧"));
    expectField(f, QStringLiteral("结束字符"), 0, 19, 1, QStringLiteral("16H"),
                QStringLiteral("103 变长帧"));

    // TI 9 被测值 II，两个：码值 100（ER），码值 -1。
    QByteArray measurands =
        hex("680C0C68"
            "0801"
            "09820201B094"
            "2203"
            "F8FF");
    sum = 0;
    for (int i = 4; i < measurands.size(); ++i) {
        sum += static_cast<quint8>(measurands.at(i));
    }
    measurands.append(static_cast<char>(sum & 0xFF));
    measurands.append('\x16');
    f = parseFrameFields(p, measurands, false);
    expect(f.ok, QStringLiteral("103 被测值解析成功：") + f.error);
    expectField(f, QStringLiteral("被测值 1"), 1, 12, 2, QStringLiteral("码值 100，ER 无效"),
                QStringLiteral("103 被测值"));
    expectField(f, QStringLiteral("被测值 2"), 1, 14, 2, QStringLiteral("码值 -1"),
                QStringLiteral("103 被测值"));
    QByteArray badEnd = measurands;
    badEnd[badEnd.size() - 1] = 0x17;
    expectFailure(parseFrameFields(p, badEnd, false), badEnd.size() - 1, QStringLiteral("16H"),
                  QStringLiteral("103 结束字符"));
    expectFailure(parseFrameFields(p, hex("68"), false), 0, QStringLiteral("不完整"),
                  QStringLiteral("103 帧头不完整"));
    // COMM-19 回归：变长帧 L 偏小使信息元素越过有效载荷上界 end 时，必须在 end 内报不完整，严禁把尾部 CS+16H 当作被测值/时标数据。
    FrameFields short103 = parseFrameFields(p, hex("680A0A68080109820201B09422030016"), false);
    expectFailure(short103, 12, QStringLiteral("被测值不完整"), QStringLiteral("103 被测值不越界吞 CS+16H"));
    expect(findField(short103, QStringLiteral("被测值 2")) == nullptr,
           QStringLiteral("103 尾部 CS+16H 不得被误解析为被测值 2"));
}

void checkModbus() {
    FrameFields f = parseFrameFields(FrameProtocol::ModbusTcp,
                                     hex("000100000008"
                                         "01"
                                         "03"
                                         "0000"
                                         "000A"),
                                     true);
    expectFailure(f, 4, QStringLiteral("对不上"), QStringLiteral("TCP 长度"));
    f = parseFrameFields(FrameProtocol::ModbusTcp,
                         hex("000100000006"
                             "01"
                             "03"
                             "0000"
                             "000A"),
                         true);
    expect(f.ok, QStringLiteral("TCP 请求解析成功：") + f.error);
    expectField(f, QStringLiteral("事务标识"), 1, 0, 2, QStringLiteral("1"),
                QStringLiteral("TCP 请求"));
    expectField(f, QStringLiteral("单元标识"), 1, 6, 1, QStringLiteral("1"),
                QStringLiteral("TCP 请求"));
    expectField(f, QStringLiteral("功能码"), 1, 7, 1, QStringLiteral("3 读保持寄存器"),
                QStringLiteral("TCP 请求"));
    expectField(f, QStringLiteral("起始地址"), 1, 8, 2, QStringLiteral("0"),
                QStringLiteral("TCP 请求"));
    expectField(f, QStringLiteral("数量"), 1, 10, 2, QStringLiteral("10"),
                QStringLiteral("TCP 请求"));
    f = parseFrameFields(FrameProtocol::ModbusTcp,
                         hex("000100000007"
                             "01"
                             "03"
                             "04"
                             "000A"
                             "0014"),
                         false);
    expectField(f, QStringLiteral("寄存器 2"), 1, 11, 2, QStringLiteral("20（0014H）"),
                QStringLiteral("TCP 应答"));
    f = parseFrameFields(FrameProtocol::ModbusTcp,
                         hex("000100000003"
                             "01"
                             "83"
                             "02"),
                         false);
    expectField(f, QStringLiteral("异常码"), 1, 8, 1, QStringLiteral("2 非法数据地址"),
                QStringLiteral("TCP 异常应答"));
    expectFailure(parseFrameFields(FrameProtocol::ModbusTcp,
                                   hex("000100010003"
                                       "01"
                                       "8302"),
                                   false),
                  2, QStringLiteral("协议标识"), QStringLiteral("TCP 协议标识"));

    f = parseFrameFields(FrameProtocol::ModbusRtu, hex("01030000000AC5CD"), true);
    expect(f.ok, QStringLiteral("RTU 请求解析成功：") + f.error);
    expectField(f, QStringLiteral("从站地址"), 0, 0, 1, QStringLiteral("1"),
                QStringLiteral("RTU 请求"));
    expectField(f, QStringLiteral("CRC 校验"), 0, 6, 2, QStringLiteral("CDC5H"),
                QStringLiteral("RTU 请求"));
    f = parseFrameFields(FrameProtocol::ModbusRtu, hex("01050001FF00DDFA"), true);
    expectField(f, QStringLiteral("输出值"), 1, 4, 2, QStringLiteral("FF00H 合"),
                QStringLiteral("RTU 写线圈"));
    f = parseFrameFields(FrameProtocol::ModbusRtu, hex("010304000A0014DA3E"), false);
    expectField(f, QStringLiteral("寄存器 1"), 1, 3, 2, QStringLiteral("10"),
                QStringLiteral("RTU 应答"));
    expectFailure(parseFrameFields(FrameProtocol::ModbusRtu, hex("01030000000AC5CE"), true), 6,
                  QStringLiteral("CRC 不对"), QStringLiteral("RTU CRC"));
    // COMM-19 回归：RTU 应答字节数声称 4 字节，但扣去尾部 2 字节 CRC 后只剩 2 字节数据时，必须报数据不完整，不得把 CRC 当作寄存器 2。
    FrameFields shortRtu = parseFrameFields(FrameProtocol::ModbusRtu, hex("010304000ADA3E"), false);
    expectFailure(shortRtu, 3, QStringLiteral("应答的数据不完整"), QStringLiteral("RTU 应答不越界吞 CRC"));
    expect(findField(shortRtu, QStringLiteral("寄存器 2")) == nullptr,
           QStringLiteral("RTU 尾部 CRC 不得被误解析为寄存器 2"));
}

void checkCan() {
    const FrameProtocol p = FrameProtocol::Can;
    FrameFields f = parseFrameFields(p, hex("CA00000001230441C80000"), false);
    expect(f.ok && f.protocol == QStringLiteral("CAN"), QStringLiteral("CAN 标准数据帧解析成功：") + f.error);
    expectField(f, QStringLiteral("CAN 帧头"), 0, 0, 7, QStringLiteral("标准帧 数据帧，标识 0x123，DLC=4"),
                QStringLiteral("CAN 标准数据帧"));
    expectField(f, QStringLiteral("帧标识"), 1, 2, 4, QStringLiteral("291（0x123）"),
                QStringLiteral("CAN 标准数据帧"));
    expectField(f, QStringLiteral("数据"), 0, 7, 4, QStringLiteral("41 C8 00 00"),
                QStringLiteral("CAN 标准数据帧"));

    f = parseFrameFields(p, hex("CA030012345604"), true);
    expect(f.ok, QStringLiteral("CAN 扩展远程帧解析成功：") + f.error);
    expectField(f, QStringLiteral("CAN 帧头"), 0, 0, 7, QStringLiteral("扩展帧 远程帧，标识 0x00123456，DLC=4"),
                QStringLiteral("CAN 扩展远程帧"));
    expect(findField(f, QStringLiteral("数据")) == nullptr, QStringLiteral("CAN 远程帧不带数据项"));

    expectFailure(parseFrameFields(p, hex("CB000000000100"), false), 0, QStringLiteral("CAH"),
                  QStringLiteral("CAN 起始字节"));
    expectFailure(parseFrameFields(p, hex("CA040000000100"), false), 1, QStringLiteral("未定义位"),
                  QStringLiteral("CAN 标志位"));
    expectFailure(parseFrameFields(p, hex("CA00000008000100"), false), 2, QStringLiteral("超出 11 位"),
                  QStringLiteral("CAN 标识越界"));
    expectFailure(parseFrameFields(p, hex("CA000000000109"), false), 6, QStringLiteral("不能超过 8"),
                  QStringLiteral("CAN DLC 越界"));
    expectFailure(parseFrameFields(p, hex("CA020000000104AA"), false), 7, QStringLiteral("远程帧不应带数据"),
                  QStringLiteral("CAN 远程帧多余数据"));
    expectFailure(parseFrameFields(p, hex("CA0000000001040102"), false), 7, QStringLiteral("不完整"),
                  QStringLiteral("CAN 数据截断"));
}

QByteArray makeIec61850DtFrame(const QByteArray& osiPayload) {
    const int totalLen = 4 + 3 + osiPayload.size();
    QByteArray frame;
    frame.reserve(totalLen);
    frame.append(static_cast<char>(0x03));
    frame.append(static_cast<char>(0x00));
    frame.append(static_cast<char>((totalLen >> 8) & 0xFF));
    frame.append(static_cast<char>(totalLen & 0xFF));
    frame.append(static_cast<char>(0x02));
    frame.append(static_cast<char>(0xF0));
    frame.append(static_cast<char>(0x80));
    frame.append(osiPayload);
    return frame;
}

void checkIec61850() {
    const FrameProtocol p = FrameProtocol::Iec61850;
    // TPKT + COTP CR (LI=6, E0, dst=0000, src=0001, class=00)
    FrameFields f = parseFrameFields(p, hex("0300000B06E00000000100"), true);
    expect(f.ok && f.protocol == QStringLiteral("IEC 61850"),
           QStringLiteral("61850 COTP CR 解析成功：") + f.error);
    expectField(f, QStringLiteral("TPKT 帧头"), 0, 0, 4, QStringLiteral("版本 3，总长 11 字节"),
                QStringLiteral("61850 CR"));
    expectField(f, QStringLiteral("COTP"), 0, 4, 7, QStringLiteral("CR 连接请求"),
                QStringLiteral("61850 CR"));

    // TPKT + COTP DT(EOT=1) + Session GT/DT + Presentation 61 { 30 { 02 01 03, A0 { A3 02 00 00 } } }
    const QByteArray mmsReport = hex("03000018"
                                     "02F080"
                                     "01000100"
                                     "610B3009020103A004A3020000");
    f = parseFrameFields(p, mmsReport, false);
    expect(f.ok, QStringLiteral("61850 MMS Unconfirmed 解析成功：") + f.error);
    expectField(f, QStringLiteral("COTP"), 0, 4, 3, QStringLiteral("DT 数据（EOT=1 末片）"),
                QStringLiteral("61850 DT"));
    expectField(f, QStringLiteral("OSI 会话"), 0, 7, 4, QStringLiteral("GT + DT"),
                QStringLiteral("61850 DT"));
    expectField(f, QStringLiteral("MMS PDU"), 1, 20, 4, QStringLiteral("Unconfirmed-PDU"),
                QStringLiteral("61850 DT"));

    // 合法 4 字节长格式 BER 长度（0x84 00 00 00 04）仍可正常解析出 MMS PDU。
    const QByteArray validLongLen =
        makeIec61850DtFrame(hex("01000100"
                                "610F300D020103A08400000004A3020000"));
    f = parseFrameFields(p, validLongLen, false);
    expect(f.ok, QStringLiteral("61850 合法 4 字节 BER 长度解析成功：") + f.error);
    expectField(f, QStringLiteral("MMS PDU"), 1, 24, 4, QStringLiteral("Unconfirmed-PDU"),
                QStringLiteral("61850 合法 4 字节 BER 长度"));

    // 回归 COMM-06：4 字节 BER 长度最高位为 1（0x84 80 00 00 00、0x84 FF FF FF F0、
    // 0x84 FF FF FF FA）不得符号溢出变负引发死循环或越界读。
    const QByteArray msbOuter =
        makeIec61850DtFrame(hex("01000100"
                                "6184800000003004A002A300"));
    f = parseFrameFields(p, msbOuter, false);
    expect(f.ok && findField(f, QStringLiteral("MMS PDU")) == nullptr &&
               findField(f, QStringLiteral("OSI 载荷")) != nullptr,
           QStringLiteral("61850 外层 BER 0x84 80000000 拒绝溢出并安全降级"));

    const QByteArray msbChild =
        makeIec61850DtFrame(hex("01000100"
                                "610E300C028480000000A004A3020000"));
    f = parseFrameFields(p, msbChild, false);
    expect(f.ok && findField(f, QStringLiteral("MMS PDU")) == nullptr,
           QStringLiteral("61850 子项 BER 0x84 80000000 安全退出"));

    const QByteArray negJumpChild =
        makeIec61850DtFrame(hex("01000100"
                                "610E300C0284FFFFFFF0A004A3020000"));
    f = parseFrameFields(p, negJumpChild, false);
    expect(f.ok && findField(f, QStringLiteral("MMS PDU")) == nullptr,
           QStringLiteral("61850 子项 BER 0x84 FFFFFFF0 不回退越界"));

    const QByteArray zeroAdvanceChild =
        makeIec61850DtFrame(hex("01000100"
                                "610E300C0284FFFFFFFAA004A3020000"));
    f = parseFrameFields(p, zeroAdvanceChild, false);
    expect(f.ok && findField(f, QStringLiteral("MMS PDU")) == nullptr,
           QStringLiteral("61850 子项 BER 0x84 FFFFFFFA 不原地死循环"));

    const QByteArray negPdvContainer =
        makeIec61850DtFrame(hex("01000100"
                                "61083084FFFFFFF00000"));
    f = parseFrameFields(p, negPdvContainer, false);
    expect(f.ok && findField(f, QStringLiteral("MMS PDU")) == nullptr,
           QStringLiteral("61850 容器 BER 0x84 FFFFFFF0 安全退出"));

    // 超长 BER 长度字节数（8 字节极大值、9 字节 > 8、0xFF 保留码）与非构造不定长/超长高标签。
    const QByteArray u64MaxLen =
        makeIec61850DtFrame(hex("01000100"
                                "6110300E0288FFFFFFFFFFFFFFFF00000000"));
    f = parseFrameFields(p, u64MaxLen, false);
    expect(f.ok && findField(f, QStringLiteral("MMS PDU")) == nullptr,
           QStringLiteral("61850 8 字节超大 BER 长度拒绝越界"));

    const QByteArray nineByteLen =
        makeIec61850DtFrame(hex("01000100"
                                "6111300F028900000000000000000100000000"));
    f = parseFrameFields(p, nineByteLen, false);
    expect(f.ok && findField(f, QStringLiteral("MMS PDU")) == nullptr,
           QStringLiteral("61850 9 字节超限 BER 长度安全拒绝"));

    const QByteArray reservedLen =
        makeIec61850DtFrame(hex("01000100"
                                "6106300402FF0102"));
    f = parseFrameFields(p, reservedLen, false);
    expect(f.ok && findField(f, QStringLiteral("MMS PDU")) == nullptr,
           QStringLiteral("61850 BER 保留长度字节 0xFF 安全拒绝"));

    const QByteArray primitiveIndef =
        makeIec61850DtFrame(hex("01000100"
                                "610A30080280A004A3020000"));
    f = parseFrameFields(p, primitiveIndef, false);
    expect(f.ok && findField(f, QStringLiteral("MMS PDU")) == nullptr,
           QStringLiteral("61850 原始类型不定长 0x80 安全拒绝"));

    // 超深嵌套畸形 BER 容器（32 层 0x30 嵌套包裹 0xA0，及 32 层不定长 0x30 0x80）：受深度上限保护不爆栈。
    QByteArray deepNested = hex("A004A3020000");
    for (int depth = 0; depth < 32; ++depth) {
        QByteArray wrapped;
        wrapped.append(static_cast<char>(0x30));
        wrapped.append(static_cast<char>(deepNested.size()));
        wrapped.append(deepNested);
        deepNested = wrapped;
    }
    QByteArray deepPres;
    deepPres.append(hex("01000100"));
    deepPres.append(static_cast<char>(0x61));
    deepPres.append(static_cast<char>(deepNested.size()));
    deepPres.append(deepNested);
    f = parseFrameFields(p, makeIec61850DtFrame(deepPres), false);
    expect(f.ok && findField(f, QStringLiteral("MMS PDU")) == nullptr,
           QStringLiteral("61850 32 层定长嵌套 BER 受递归深度上限保护"));

    QByteArray deepIndef = hex("010001006180");
    for (int depth = 0; depth < 32; ++depth) {
        deepIndef.append(static_cast<char>(0x30));
        deepIndef.append(static_cast<char>(0x80));
    }
    deepIndef.append(hex("A004A3020000"));
    f = parseFrameFields(p, makeIec61850DtFrame(deepIndef), false);
    expect(f.ok && findField(f, QStringLiteral("MMS PDU")) == nullptr,
           QStringLiteral("61850 32 层不定长嵌套 BER 受递归深度上限保护"));

    expectFailure(parseFrameFields(p, hex("0400000B06E00000000100"), true), 0, QStringLiteral("03H"),
                  QStringLiteral("61850 TPKT 版本错"));
    expectFailure(parseFrameFields(p, hex("0300001006E00000000100"), true), 2, QStringLiteral("对不上"),
                  QStringLiteral("61850 TPKT 长度错"));
}

void checkRecords() {
    arp::proto_debug::DebugRecord record;
    record.direction = arp::proto_debug::kDirSend;
    record.endpoint.protocolId = arp::proto_debug::kProtocolIdModbusRtu;
    record.raw = hex("01030000000AC5CD");
    FrameFields f = arp::proto_debug::parseRecordFields(record);
    expect(f.ok && f.protocol == QStringLiteral("Modbus RTU") &&
               findField(f, QStringLiteral("起始地址")) != nullptr,
           QStringLiteral("记录按规约编号和方向解析（发出的是请求）"));
    record.endpoint.protocolId = 999;
    f = arp::proto_debug::parseRecordFields(record);
    expectFailure(f, 0, QStringLiteral("不认识"), QStringLiteral("规约编号不认识"));
    expect(f.protocol.isEmpty(), QStringLiteral("规约不认识时规约名为空"));
    expect(arp::proto_debug::frameProtocolOf(104) == FrameProtocol::Iec104 &&
               arp::proto_debug::frameProtocolOf(502) == FrameProtocol::ModbusTcp &&
               arp::proto_debug::frameProtocolOf(3) == FrameProtocol::ModbusRtu &&
               arp::proto_debug::frameProtocolOf(103) == FrameProtocol::Iec103 &&
               arp::proto_debug::frameProtocolOf(5) == FrameProtocol::Can &&
               arp::proto_debug::frameProtocolOf(61850) == FrameProtocol::Iec61850,
           QStringLiteral("规约编号的对应"));
}

}  // namespace

int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    if (args.contains(QStringLiteral("--help"))) {
        std::printf(
            "用法: %s [--help | --version]\n"
            "用构造的帧核对 IEC 104、IEC 103、Modbus TCP、Modbus RTU、CAN 的逐字段解析与解析失败。\n",
            kProgram);
        return 0;
    }
    if (args.contains(QStringLiteral("--version"))) {
        std::printf("%s 1.0\n", kProgram);
        return 0;
    }
    if (args.size() > 1) {
        std::fprintf(stderr, "%s: 不认识的参数 %s\n", kProgram, args.at(1).toUtf8().constData());
        return 2;
    }
    checkIec104();
    checkIec103();
    checkModbus();
    checkCan();
    checkIec61850();
    checkRecords();
    std::printf("%s: 通过 %d / %d 项\n", kProgram, gTotal - gFailed, gTotal);
    return gFailed == 0 ? 0 : 1;
}
