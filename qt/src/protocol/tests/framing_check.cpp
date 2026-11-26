// arp_protocol_framing_check：IEC 60870-5-103、Modbus RTU、Modbus TCP、CAN 的收帧一致性自检。
// 期望字节按各规约的帧格式手算（Modbus CRC 用独立实现算好写成常量），不经本仓库的编码器生成。
// 覆盖：一次交来的字节超过旧的缓冲上限（103、RTU 512 字节，TCP 1024 字节，CAN 64 字节）时有效帧不丢；
// 一次交来的帧超过 32 个时一个不丢；垃圾字节后重新同步；半帧逐字节到达；
// Modbus TCP 的 MBAP 协议标识不为 0 的帧不当成应答；事务号对上、PDU 不对（字节数 0）的应答和异常应答
// 结束本请求、带回信号号，事务号对不上的旧应答不结束本请求（用户 2026-11-23「修modebus」）。全部通过返回 0。

#include "arp/core/cli.h"
#include "arp/protocol/can_session.h"
#include "arp/protocol/iec103_session.h"
#include "arp/protocol/modbus_rtu_session.h"
#include "arp/protocol/modbus_tcp_session.h"

#include <QtCore/QByteArray>

#include <cstdio>

namespace {

using namespace arp::protocol;

const char kProgram[] = "arp_protocol_framing_check";
int g_fails = 0;

void fail(int line, const char* text)
{
    std::fprintf(stderr, "%s: framing_check.cpp:%d: %s\n", kProgram, line, text);
    ++g_fails;
}

#define CHECK(cond)                \
    do {                           \
        if (!(cond)) {             \
            fail(__LINE__, #cond); \
        }                          \
    } while (0)

QByteArray hex(const char* text)
{
    return QByteArray::fromHex(QByteArray(text));
}

ProtocolName nameOf(const char* text)
{
    ProtocolName name;
    name.protocolName = QString::fromLatin1(text);
    return name;
}

CommPortLink openPort()
{
    CommPortLink port;
    port.IFOPENED = 1;
    port.PORTUSAGE = CommPortUsageAcquisition;
    port.PORTTYPE = CommPortTypeSerial;
    port.serial.PARAASYNBAUD = 9600;
    port.serial.PARAASYNDATABIT = 8;
    port.serial.PARAASYNSTOPBIT = SerialStopBitsOne;
    port.net.PARANETPORT = 502;
    port.net.PARANETADDR = QString::fromLatin1("caller-supplied");
    port.can.PARACANMODE = 0;
    port.can.PARACANSPEED = 250;
    return port;
}

// 从站 1 读保持寄存器 2 个的应答：01 03 04 00 0A 00 0B，CRC 9B F6。
const char kRtuReply[] = "01 03 04 00 0A 00 0B 9B F6";

bool startRtuRead(ModbusRtuSession* session)
{
    session->setCommPort(openPort());
    ModbusRequest request;
    if (ModbusRtuSession::bindRead(ModbusRtuSession::analogPoint(0, 501),
                                   ModbusReadHoldingRegisters, 1, 2, &request)
        != SessionOk) {
        return false;
    }
    QByteArray frame;
    return session->sendRequest(request, 0, &frame) == SessionOk;
}

bool rtuGotReply(ModbusRtuSession* session)
{
    ModbusMessage message;
    bool ok = false;
    while (session->takeMessage(&message)) {
        if (message.error == SessionOk && message.registers.size() == 2
            && message.registers.at(0) == 10 && message.registers.at(1) == 11) {
            ok = true;
        }
    }
    return ok;
}

void testModbusRtu()
{
    // 线路噪声 600 字节（0xFF，不是从站地址）后面跟应答，一次交来。
    ModbusRtuSession noisy(nameOf("Modbus RTU"));
    CHECK(startRtuRead(&noisy));
    QByteArray chunk(600, static_cast<char>(0xFF));
    chunk.append(hex(kRtuReply));
    CHECK(noisy.feed(chunk) == SessionOk);
    CHECK(rtuGotReply(&noisy));

    // 应答逐字节到达。
    ModbusRtuSession split(nameOf("Modbus RTU"));
    CHECK(startRtuRead(&split));
    const QByteArray reply = hex(kRtuReply);
    for (int i = 0; i < reply.size(); ++i) {
        split.feed(reply.mid(i, 1));
    }
    CHECK(rtuGotReply(&split));

    // 前面混着本从站地址字节的噪声（01 FF FF）：CRC 不对就继续找，不把真应答丢掉。
    ModbusRtuSession resync(nameOf("Modbus RTU"));
    CHECK(startRtuRead(&resync));
    QByteArray dirty = hex("01 03 04 FF FF 01 FF");
    dirty.append(reply);
    resync.feed(dirty);
    CHECK(rtuGotReply(&resync));
}

void testModbusTcp()
{
    ModbusTcpSession session(nameOf("Modbus TCP"));
    session.setCommPort(openPort());
    ModbusRequest request;
    CHECK(ModbusRtuSession::bindRead(ModbusRtuSession::analogPoint(0, 501),
                                     ModbusReadHoldingRegisters, 1, 2, &request)
          == SessionOk);
    QByteArray sent;
    CHECK(session.sendRequest(request, 0, &sent) == SessionOk);
    CHECK(sent.size() >= 2);
    // 只从发出的请求里取事务号，应答的其余字节按 MBAP 手写。
    const QByteArray tid = sent.left(2);
    // 先来一帧协议标识为 1 的（不是 Modbus），数据 DE AD BE EF，必须不当成应答；随后才是真应答 10、11。
    QByteArray chunk = tid + hex("00 01 00 07 01 03 04 DE AD BE EF");
    chunk += tid + hex("00 00 00 07 01 03 04 00 0A 00 0B");
    session.feed(chunk);
    ModbusMessage message;
    int good = 0;
    bool wrongAccepted = false;
    while (session.takeMessage(&message)) {
        if (message.error != SessionOk) {
            continue;
        }
        if (message.registers.size() == 2 && message.registers.at(0) == 10
            && message.registers.at(1) == 11) {
            ++good;
        } else {
            wrongAccepted = true;
        }
    }
    CHECK(!wrongAccepted);
    CHECK(good == 1);

    // 1100 字节垃圾（0xFF）后面跟应答，一次交来。
    ModbusTcpSession noisy(nameOf("Modbus TCP"));
    noisy.setCommPort(openPort());
    CHECK(noisy.sendRequest(request, 0, &sent) == SessionOk);
    QByteArray big(1100, static_cast<char>(0xFF));
    big += sent.left(2) + hex("00 00 00 07 01 03 04 00 0A 00 0B");
    CHECK(noisy.feed(big) == SessionOk);
    good = 0;
    while (noisy.takeMessage(&message)) {
        good += message.error == SessionOk && message.registers.size() == 2 ? 1 : 0;
    }
    CHECK(good == 1);
}

// Modbus TCP 读 1 个保持寄存器（信号 510，地址 10）后收到的应答 PDU 为 tail（MBAP 按手写），返回取出的消息。
bool tcpReplyAfterStale(const char* mbapAndPdu, ModbusMessage* out, bool* stillWaiting)
{
    ModbusTcpSession session(nameOf("Modbus TCP"));
    session.setCommPort(openPort());
    ModbusRequest request;
    if (ModbusRtuSession::bindRead(ModbusRtuSession::analogPoint(10, 510),
                                   ModbusReadHoldingRegisters, 1, 1, &request)
        != SessionOk) {
        return false;
    }
    QByteArray sent;
    if (session.sendRequest(request, 0, &sent) != SessionOk) {
        return false;
    }
    // 先来一帧事务号不同的旧应答（字节数 0）：不结束本请求。
    QByteArray staleTid = sent.left(2);
    staleTid[1] = static_cast<char>(staleTid.at(1) + 1);
    session.feed(staleTid + hex("00 00 00 03 01 03 00"));
    ModbusMessage message;
    bool staleSeen = false;
    while (session.takeMessage(&message)) {
        staleSeen = staleSeen || message.error == SessionTransactionMismatch;
    }
    if (!staleSeen || !session.hasOutstanding()) {
        return false;
    }
    session.feed(sent.left(2) + hex(mbapAndPdu));
    *stillWaiting = session.hasOutstanding();
    return session.takeMessage(out);
}

void testModbusTcpBadReply()
{
    ModbusMessage message;
    bool waiting = true;
    CHECK(tcpReplyAfterStale("00 00 00 03 01 03 00", &message, &waiting));
    CHECK(!waiting);
    CHECK(message.error != SessionOk);
    CHECK(message.signalId == 510);
    CHECK(message.function == ModbusReadHoldingRegisters);
    CHECK(message.channel == 10);

    waiting = true;
    CHECK(tcpReplyAfterStale("00 00 00 03 01 83 02", &message, &waiting));
    CHECK(!waiting);
    CHECK(message.error == SessionOk);
    CHECK(message.exception);
    CHECK(message.exceptionCode == 2);
    CHECK(message.signalId == 510);
}

void testIec103()
{
    // 600 字节 0x00 垃圾后面跟一个固定帧：控制域 0B、链路地址 01、校验 0C。
    Iec103Session noisy(nameOf("IEC 60870-5-103"));
    noisy.setCommPort(openPort());
    noisy.setLinkAddress(1);
    QByteArray chunk(600, '\0');
    chunk.append(hex("10 0B 01 0C 16"));
    noisy.feed(chunk);
    Iec103Frame frame;
    int fixed = 0;
    while (noisy.takeFrame(&frame)) {
        fixed += frame.kind == Iec103FrameFixed && frame.error == SessionOk && frame.control == 0x0B
                     ? 1
                     : 0;
    }
    CHECK(fixed == 1);

    // 40 个单字符确认 E5 一次交来，一个不丢。
    Iec103Session burst(nameOf("IEC 60870-5-103"));
    burst.setCommPort(openPort());
    burst.setLinkAddress(1);
    burst.feed(QByteArray(40, static_cast<char>(0xE5)));
    int singles = 0;
    while (burst.takeFrame(&frame)) {
        singles += frame.kind == Iec103FrameSingle ? 1 : 0;
    }
    CHECK(singles == 40);

    // 可变帧逐字节到达：68 03 03 68 08 01 00 09 16（长度 3：控制 08、地址 01、ASDU 一字节 00，校验 09）。
    Iec103Session split(nameOf("IEC 60870-5-103"));
    split.setCommPort(openPort());
    split.setLinkAddress(1);
    const QByteArray variable = hex("68 03 03 68 08 01 00 09 16");
    for (int i = 0; i < variable.size(); ++i) {
        split.feed(variable.mid(i, 1));
    }
    int variables = 0;
    while (split.takeFrame(&frame)) {
        variables += frame.kind == Iec103FrameVariable && frame.error != SessionBadChecksum ? 1 : 0;
    }
    CHECK(variables == 1);
}

void testCan()
{
    // 40 个标准帧（CA、标志 00、标识 00 00 01 23、DLC 8、数据 01..08）一次交来，共 600 字节。
    CanSession session(nameOf("CAN"));
    session.setCommPort(openPort());
    QByteArray chunk;
    for (int i = 0; i < 40; ++i) {
        chunk.append(hex("CA 00 00 00 01 23 08 01 02 03 04 05 06 07 08"));
    }
    // 中间夹一段垃圾，之后照样找得到下一个帧头。
    chunk.insert(15 * 20, hex("11 22 33"));
    session.feed(chunk);
    CanFrame frame;
    int good = 0;
    while (session.takeFrame(&frame)) {
        if (frame.error == SessionOk && frame.identifier == 0x123 && frame.dlc == 8
            && frame.data[7] == 8) {
            ++good;
        }
    }
    CHECK(good == 40);
}

}  // namespace

int main(int argc, char* argv[])
{
    arp::core::Cli cli(kProgram,
                       "用法：arp_protocol_framing_check [选项]\n"
                       "按手算字节核对 103、Modbus RTU/TCP、CAN 的收帧，全部通过返回 0。");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    testModbusRtu();
    testModbusTcp();
    testModbusTcpBadReply();
    testIec103();
    testCan();
    if (g_fails != 0) {
        std::fprintf(stderr, "%s: %d check(s) failed\n", kProgram, g_fails);
        return 1;
    }
    std::printf("framing (103, Modbus RTU/TCP, CAN) ok\n");
    return 0;
}
