// arp_front_monitor_check：报文监视的切帧和归类。不起进程，不连网，只核对字节进、帧和解析出。
// 同一批帧再交给 proto_debug 的逐字段解析（报文监视页的解析树），核对前置切出的帧都解得开。
// 前置进程经监视通道推送的端到端核对在 arp_front_process_check 里。

#include <QtCore/QCoreApplication>
#include <QtCore/QStringList>

#include "arp/core/text.h"
#include "arp/front/frame_note.h"
#include "arp/front/testing/check_config.h"
#include "arp/proto_debug/frame_fields.h"

namespace {

const char kProgram[] = "arp_front_monitor_check";

QStringList gProblems;

void expect(bool ok, const QString& text)
{
    if (!ok) {
        gProblems << text;
    }
}

QByteArray hex(const char* text)
{
    return QByteArray::fromHex(QByteArray(text));
}

// 端口的规约编号：与 portKindOf 互为反查。
qint64 protocolIdOf(arp::front::PortKind kind)
{
    switch (kind) {
        case arp::front::PortKind::Iec104:
            return arp::proto_debug::kProtocolIdIec104;
        case arp::front::PortKind::ModbusTcp:
            return arp::proto_debug::kProtocolIdModbusTcp;
        case arp::front::PortKind::ModbusRtu:
            return arp::front::kProtocolIdModbusRtu;
        case arp::front::PortKind::Iec103:
            return arp::front::kProtocolIdIec103;
        default:
            return -1;
    }
}

void expectNote(arp::front::PortKind kind, const char* frame, bool sent,
                arp::proto_debug::MessageCategory category, const QString& brief,
                bool fieldsOk = true)
{
    expect(arp::front::portKindOf(protocolIdOf(kind)) == kind,
           QStringLiteral("规约编号与端口规约对不上"));
    const arp::proto_debug::FrameFields fields = arp::proto_debug::parseFrameFields(
        arp::proto_debug::frameProtocolOf(protocolIdOf(kind)), hex(frame), sent);
    expect(fields.ok == fieldsOk && !fields.fields.isEmpty(),
           QStringLiteral("逐字段解析%1：%2（%3）")
               .arg(fieldsOk ? QStringLiteral("失败") : QStringLiteral("应失败却成功"))
               .arg(QLatin1String(frame))
               .arg(fields.error));
    const arp::front::FrameNote note = arp::front::describeFrame(kind, hex(frame), sent);
    expect(note.parsed, QStringLiteral("解不开：%1").arg(QLatin1String(frame)));
    expect(note.category == category,
           QStringLiteral("类别不对：%1 得 %2").arg(QLatin1String(frame)).arg(note.category));
    expect(note.brief.contains(brief),
           QStringLiteral("解析不含「%1」：%2").arg(brief, note.brief));
}

void checkSplit()
{
    using arp::front::PortKind;
    using arp::front::splitFrames;
    // 两个 104 APDU 连在一起，后面跟半帧：切成两帧加一段尾巴，字节一个不少。
    const QByteArray iec104 = hex("680407000000" "680e0200020064010600010000000014" "6804");
    const QVector<QByteArray> frames = splitFrames(PortKind::Iec104, iec104);
    expect(frames.size() == 3, QStringLiteral("104 切帧数 %1，应为 3").arg(frames.size()));
    if (frames.size() == 3) {
        expect(frames.at(0) == hex("680407000000"), QStringLiteral("104 第一帧"));
        expect(frames.at(1).size() == 16, QStringLiteral("104 第二帧长度"));
        expect(frames.at(2) == hex("6804"), QStringLiteral("104 半帧尾巴"));
    }
    const QByteArray modbus = hex("000100000006010300000002" "00020000000701030400640000");
    expect(splitFrames(PortKind::ModbusTcp, modbus).size() == 2, QStringLiteral("Modbus TCP 切帧"));
    const QByteArray iec103 = hex("e5" "1049014a16" "680a0a6808010901010180640000f916");
    expect(splitFrames(PortKind::Iec103, iec103).size() == 3, QStringLiteral("103 切帧"));
    const QByteArray rtu = hex("010300000002c40b");
    expect(splitFrames(PortKind::ModbusRtu, rtu).size() == 1, QStringLiteral("RTU 整段一帧"));
    expect(splitFrames(PortKind::Iec104, QByteArray()).isEmpty(), QStringLiteral("空字节无帧"));
    expect(splitFrames(PortKind::Iec104, hex("ff0102")).size() == 1, QStringLiteral("乱码整段保留"));
}

void checkIec104()
{
    using namespace arp::proto_debug;
    const arp::front::PortKind kind = arp::front::PortKind::Iec104;
    expectNote(kind, "680407000000", true, kCatCommand, QStringLiteral("104 U STARTDT act"));
    expectNote(kind, "680443000000", false, kCatSelfCheck, QStringLiteral("104 U TESTFR act"));
    expectNote(kind, "680401000a00", true, kCatRaw, QStringLiteral("104 S N(R)=5"));
    expectNote(kind, "680e0200020064010600010000000014", true, kCatCommand,
               QStringLiteral("104 I N(S)=1 N(R)=1 C_IC_NA_1 COT=6 CA=1 N=1 IOA=0"));
    expectNote(kind, "6812040002000d01030001000b0000000040c400", false, kCatYc,
               QStringLiteral("M_ME_NC_1 COT=3 CA=1 N=1 IOA=11"));
    expectNote(kind, "680e04000200010103000100e9030001", false, kCatYxChange,
               QStringLiteral("M_SP_NA_1 COT=3"));
    expectNote(kind, "680e04000200010114000100e9030001", false, kCatYx,
               QStringLiteral("M_SP_NA_1 COT=20"));
    expectNote(kind, "6815040002001e0103000100ea03000100000000000000", false, kCatSoe,
               QStringLiteral("M_SP_TB_1 COT=3"));
    expectNote(kind, "680e04000200c8010300010001000000", false, kCatRaw, QStringLiteral("TI=200"),
               false);
    const arp::front::FrameNote broken = arp::front::describeFrame(kind, hex("68ff0000"), false);
    expect(!broken.parsed && broken.brief.isEmpty(), QStringLiteral("104 坏帧应解不开"));
}

void checkModbusAndIec103()
{
    using namespace arp::proto_debug;
    using arp::front::PortKind;
    expectNote(PortKind::ModbusTcp, "000100000006010300000002", true, kCatYc,
               QStringLiteral("Modbus TCP TID=1 UID=1 FC=3 REG=0 QTY=2"));
    expectNote(PortKind::ModbusTcp, "00010000000701030400640000", false, kCatYc,
               QStringLiteral("FC=3 BYTES=4"));
    expectNote(PortKind::ModbusTcp, "000100000006010200130001", true, kCatYx,
               QStringLiteral("FC=2 REG=19 QTY=1"));
    expectNote(PortKind::ModbusTcp, "000300000003018302", false, kCatRaw,
               QStringLiteral("FC=3 EX=2"));
    expectNote(PortKind::ModbusTcp, "00040000000601050001ff00", true, kCatCommand,
               QStringLiteral("FC=5 REG=1 VALUE=65280"));
    expectNote(PortKind::ModbusRtu, "010300000002c40b", true, kCatYc,
               QStringLiteral("Modbus RTU SLAVE=1 FC=3 REG=0 QTY=2"));
    expectNote(PortKind::Iec103, "1049014a16", true, kCatRaw,
               QStringLiteral("103 FIX PRM=1 FC=9 A=1"));
    expectNote(PortKind::Iec103, "e5", false, kCatRaw, QStringLiteral("103 E5"));
    expectNote(PortKind::Iec103, "680a0a6808010901010180640000f916", false, kCatYc,
               QStringLiteral("103 VAR PRM=0 FC=8 A=1 TI=9 COT=1 CA=1 FUN=128 INF=100"));
    expectNote(PortKind::Iec103, "680e0e680801018101018010021122334400c916", false, kCatYxChange,
               QStringLiteral("TI=1 COT=1"));
}

}  // namespace

int main(int argc, char* argv[])
{
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);
    int exitCode = 0;
    if (!arp::front::parseCheckArguments(kProgram, "用法：arp_front_monitor_check [选项]",
                                         &exitCode)) {
        return exitCode;
    }
    checkSplit();
    checkIec104();
    checkModbusAndIec103();
    for (int i = 0; i < gProblems.size(); ++i) {
        arp::front::writeErrorLine(kProgram, gProblems.at(i));
    }
    if (!gProblems.isEmpty()) {
        return 1;
    }
    arp::front::writeStdout(QStringLiteral("PASS: 报文监视切帧与归类（IEC 104、Modbus TCP/RTU、IEC 103）\n"));
    return 0;
}
