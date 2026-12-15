// arp_protocol_link_check：串口与 CAN 规约的链路行为与取值自检，期望字节按规约手算，不经本仓库的编码器生成。
// IEC 60870-5-103：被测值 MEA 的位定义（OV 第 1 位、ER 第 2 位、值在第 4..16 位），类型 9 的多个被测值全部取出；
//   复位链路后第一个 FCV=1 的帧 FCB 为 1，之后交替。
// Modbus RTU：重发过的请求收到应答后，重发那一次的应答可能还在路上：等一个应答超时再发下一个请求，
//   迟到的应答不能算到下一个点上；写命令的应答要回显同一个地址才算。重发过的请求只等到最后一次发出后
//   满一个应答超时（不再从收到应答起另等一整个超时）。校验对、内容不对的应答（字节数 0、字节数与请求不符）
//   和异常应答都结束本请求、带回信号号，不重发（用户 2026-11-23「修modebus」）。
// CAN：远程帧（自己发出的回环、别的节点的同标识请求）不是应答；标志字节有未定义的位时不是帧头，
//   不能把它当帧头吞掉后面的真帧。
// 全部通过返回 0。

#include "arp/core/cli.h"
#include "arp/protocol/can_session.h"
#include "arp/protocol/iec103_session.h"
#include "arp/protocol/modbus_rtu_session.h"
#include "arp/protocol/modbus_tcp_session.h"

#include <QtCore/QByteArray>
#include <QtCore/QDate>
#include <QtCore/QDateTime>
#include <QtCore/QTime>

#include <cmath>
#include <cstdio>

namespace {

using namespace arp::protocol;

const char kProgram[] = "arp_protocol_link_check";
int g_fails = 0;

void fail(int line, const char* text)
{
    std::fprintf(stderr, "%s: link_check.cpp:%d: %s\n", kProgram, line, text);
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

CommPortLink serialPort()
{
    CommPortLink port;
    port.IFOPENED = 1;
    port.PORTUSAGE = CommPortUsageAcquisition;
    port.PORTTYPE = CommPortTypeSerial;
    port.serial.PARAASYNBAUD = 9600;
    port.serial.PARAASYNDATABIT = 8;
    port.serial.PARAASYNSTOPBIT = SerialStopBitsOne;
    port.can.PARACANMODE = 0;
    port.can.PARACANSPEED = 250;
    return port;
}

quint8 byteAt(const QByteArray& bytes, int index)
{
    return index < bytes.size() ? static_cast<quint8>(bytes.at(index)) : 0;
}

// 子站发来的类型 9（被测值 II），FUN 160、INF 148，三个被测值：
//   1000（字 1F40）、-1000 带 ER（字 E0C2）、4095 带 OV（字 7FF9）。
// 帧：68 0E 0E 68 | 控制 08 地址 01 | 09 03 02 01 A0 94 40 1F C2 E0 F9 7F | 校验 C5 16。
void testIec103Measurands()
{
    Iec103Session session(nameOf("IEC 60870-5-103"));
    session.setCommPort(serialPort());
    session.setLinkAddress(1);
    session.setCommonAddress(1);
    session.feed(hex("68 0E 0E 68 08 01 09 03 02 01 A0 94 40 1F C2 E0 F9 7F C5 16"));
    Iec103Frame frame;
    CHECK(session.takeFrame(&frame));
    CHECK(frame.error == SessionOk && frame.typeId == Iec103Measurand);
    CHECK(frame.measurands.size() == 3);
    if (frame.measurands.size() == 3) {
        CHECK(frame.measurands.at(0).value == 1000 && !frame.measurands.at(0).error
              && !frame.measurands.at(0).overflow);
        CHECK(frame.measurands.at(1).value == -1000 && frame.measurands.at(1).error
              && !frame.measurands.at(1).overflow);
        CHECK(frame.measurands.at(2).value == 4095 && frame.measurands.at(2).overflow);
    }
    CHECK(frame.measurand == 1000 && !frame.measurandError && !frame.measurandOverflow);

    // 子站一侧的编码也按同样的位定义：1000 写成 40 1F。
    QByteArray encoded;
    CHECK(session.encodeAnalog(160, 148, 1000, false, 2, &encoded) == SessionOk);
    CHECK(byteAt(encoded, 12) == 0x40 && byteAt(encoded, 13) == 0x1F);
}

// 复位链路后，第一个 FCV=1 的帧 FCB 为 1（总召唤控制域 73），应答后下一个为 0（二级召唤控制域 5B）。
void testIec103FcbAfterReset()
{
    Iec103Session session(nameOf("IEC 60870-5-103"));
    session.setCommPort(serialPort());
    session.setLinkAddress(1);
    session.setCommonAddress(1);
    QByteArray frame;
    CHECK(session.encodeResetLink(0, &frame) == SessionOk);
    CHECK(byteAt(frame, 1) == 0x40);
    session.feed(hex("E5"));
    CHECK(session.encodeGeneralInterrogation(1, 10, &frame) == SessionOk);
    CHECK(byteAt(frame, 4) == 0x73);
    session.feed(hex("E5"));
    CHECK(session.encodeClassPoll(2, 20, &frame) == SessionOk);
    CHECK(byteAt(frame, 1) == 0x5B);
}

// 从站 1 读保持寄存器一个。应答手算：值 10 为 01 03 02 00 0A 38 43，值 11 为 01 03 02 00 0B F9 83。
ModbusRequest readOne(int channel, qint64 signalId)
{
    ModbusRequest request;
    ModbusRtuSession::bindRead(ModbusRtuSession::analogPoint(channel, signalId),
                               ModbusReadHoldingRegisters, 1, 1, &request);
    return request;
}

// 取出全部消息，返回信号 signalId 收到的、成功的第一个寄存器值；没有返回 -1。
int takeValue(ModbusRtuSession* session, qint64 signalId)
{
    int value = -1;
    ModbusMessage message;
    while (session->takeMessage(&message)) {
        if (message.error == SessionOk && !message.exception && message.signalId == signalId
            && !message.registers.isEmpty() && value < 0) {
            value = message.registers.at(0);
        }
    }
    return value;
}

ModbusRtuSession* newRtuSession()
{
    ModbusRtuSession* session = new ModbusRtuSession(nameOf("Modbus RTU"));
    session->setCommPort(serialPort());
    TimeoutConfig timeout;
    timeout.ackTimeoutMs = 100;
    timeout.retryLimit = 2;
    session->setTimeoutConfig(timeout);
    return session;
}

void testRtuLateReplyAfterRetry()
{
    ModbusRtuSession* session = newRtuSession();
    QByteArray frame;
    CHECK(session->sendRequest(readOne(0, 501), 0, &frame) == SessionOk);
    // 100 毫秒没有应答：重发一次。第一次的应答随后到达，按本请求收下（值 10）。
    CHECK(session->onTick(150).sendFrames.size() == 1);
    session->feed(hex("01 03 02 00 0A 38 43"));
    CHECK(takeValue(session, 501) == 10);
    // 重发那一次的应答还在路上：立即发下一个请求（信号 502）的话，它会被当成 502 的应答。
    const bool sentEarly = session->sendRequest(readOne(5, 502), 160, &frame) == SessionOk;
    session->feed(hex("01 03 02 00 0A 38 43"));
    CHECK(takeValue(session, 502) < 0);
    // 过一个应答超时后再发，收到 502 自己的应答（值 11）。
    session->onTick(200);
    session->onTick(300);
    if (!sentEarly) {
        CHECK(session->sendRequest(readOne(5, 502), 300, &frame) == SessionOk);
    }
    session->feed(hex("01 03 02 00 0B F9 83"));
    CHECK(takeValue(session, 502) == 11);
    delete session;
}

// 重发过的请求：最后一次在 150 毫秒发出，应答超时 100 毫秒，到 250 毫秒就能发下一个请求。
// 以前从收到应答后的下一次 onTick 再等一整个超时（缺省 15 秒），装置恢复后要很久才轮询到下一个点。
void testRtuDrainEndsAfterLastSend()
{
    ModbusRtuSession* session = newRtuSession();
    QByteArray frame;
    CHECK(session->sendRequest(readOne(0, 501), 0, &frame) == SessionOk);
    CHECK(session->onTick(150).sendFrames.size() == 1);
    session->feed(hex("01 03 02 00 0A 38 43"));
    CHECK(takeValue(session, 501) == 10);
    session->onTick(249);
    CHECK(session->hasOutstanding());
    session->onTick(250);
    CHECK(!session->hasOutstanding());
    CHECK(session->sendRequest(readOne(5, 502), 250, &frame) == SessionOk);
    delete session;
}

// 校验对、内容不对的应答结束本请求：取出的消息带错误码、请求的信号号、功能码和地址，会话不再等、不重发，
// 链路算通，马上能发下一个请求。手算帧：01 03 00 20 F0（字节数 0）；01 03 04 00 0A 00 0B 9B F6
// （请求 1 个寄存器却回了 2 个）。
void checkRtuBadReply(const char* reply)
{
    ModbusRtuSession* session = newRtuSession();
    QByteArray frame;
    CHECK(session->sendRequest(readOne(10, 510), 0, &frame) == SessionOk);
    CHECK(session->feed(hex(reply)) == SessionOk);
    CHECK(!session->hasOutstanding());
    CHECK(session->linkState() == LinkStateUp);
    ModbusMessage message;
    CHECK(session->takeMessage(&message));
    CHECK(message.error != SessionOk);
    CHECK(message.signalId == 510);
    CHECK(message.role == RoleAnalog);
    CHECK(message.function == ModbusReadHoldingRegisters);
    CHECK(message.channel == 10);
    CHECK(!session->takeMessage(&message));
    // 过了应答超时也不重发、不判超时。
    const SessionTick tick = session->onTick(500);
    CHECK(tick.sendFrames.isEmpty());
    CHECK(tick.error == SessionOk);
    CHECK(session->sendRequest(readOne(11, 511), 500, &frame) == SessionOk);
    delete session;
}

void testRtuMalformedReply()
{
    checkRtuBadReply("01 03 00 20 F0");
    checkRtuBadReply("01 03 04 00 0A 00 0B 9B F6");
}

// 异常应答 01 83 02 C0 F1（非法数据地址）：结束本请求，消息的 exception 为真、带信号号，不重发。
void testRtuExceptionReply()
{
    ModbusRtuSession* session = newRtuSession();
    QByteArray frame;
    CHECK(session->sendRequest(readOne(10, 510), 0, &frame) == SessionOk);
    session->feed(hex("01 83 02 C0 F1"));
    CHECK(!session->hasOutstanding());
    ModbusMessage message;
    CHECK(session->takeMessage(&message));
    CHECK(message.error == SessionOk);
    CHECK(message.exception);
    CHECK(message.exceptionCode == 2);
    CHECK(message.signalId == 510);
    CHECK(message.channel == 10);
    CHECK(session->onTick(500).sendFrames.isEmpty());
    delete session;
}

// 写单个寄存器（功能码 6）地址 7、值 42：回显地址 8 的（01 06 00 08 00 2A 89 D7）不是本请求的应答，
// 回显地址 7 的（01 06 00 07 00 2A B9 D4）才是。
void testRtuWriteEcho()
{
    ModbusRtuSession* session = newRtuSession();
    QVector<quint16> registers;
    registers.append(42);
    ModbusRequest request;
    CHECK(ModbusRtuSession::bindWriteRegisters(ModbusRtuSession::setpointPoint(7, 0, 701),
                                               ModbusWriteSingleRegister, 1, registers, &request)
          == SessionOk);
    QByteArray frame;
    CHECK(session->sendRequest(request, 0, &frame) == SessionOk);
    session->feed(hex("01 06 00 08 00 2A 89 D7"));
    CHECK(session->hasOutstanding());
    CHECK(takeValue(session, 701) < 0);
    session->feed(hex("01 06 00 07 00 2A B9 D4"));
    CHECK(!session->hasOutstanding());
    CHECK(takeValue(session, 701) == 42);
    delete session;
}

// 远程请求 0x123（DLC 8）：总线上回来的同标识远程帧 CA 02 00 00 01 23 08 不是应答，
// 同标识的数据帧 CA 00 00 00 01 23 02 11 22 才是。
void testCanRemoteNotReply()
{
    CanSession session(nameOf("CAN"));
    session.setCommPort(serialPort());
    CanFrame request;
    request.identifier = 0x123;
    request.remote = true;
    request.dlc = 8;
    QByteArray bytes;
    CHECK(session.encode(request, 0, true, &bytes) == SessionOk);
    session.feed(hex("CA 02 00 00 01 23 08"));
    CHECK(session.hasOutstanding());
    session.feed(hex("CA 00 00 00 01 23 02 11 22"));
    CHECK(!session.hasOutstanding());
}

// 噪声里的 CA 后面跟着标志 FC（只定义了低两位）：当成帧头按 DLC 8 收 15 字节的话，会吞掉后面的真帧
// CA 00 00 00 04 56 02 AA BB，还多出一个标识 0x123 的假帧。
void testCanBadFlagsResync()
{
    CanSession session(nameOf("CAN"));
    session.setCommPort(serialPort());
    session.feed(hex("CA FC 00 00 01 23 08 CA 00 00 00 04 56 02 AA BB"));
    CanFrame frame;
    int real = 0;
    int phantom = 0;
    while (session.takeFrame(&frame)) {
        if (frame.error != SessionOk) {
            continue;
        }
        if (frame.identifier == 0x456 && frame.dlc == 2 && frame.data[0] == 0xAA && frame.data[1] == 0xBB) {
            ++real;
        } else {
            ++phantom;
        }
    }
    CHECK(real == 1);
    CHECK(phantom == 0);
}

// IEC 103 ASDU 4（4 字节 IEEE-754 短浮点 SCL=12.5）、广播地址 0xFF、NACK 不翻 FCB、校验错按 1 字节重同步。
void testIec103Fixes()
{
    Iec103Session session(nameOf("IEC 60870-5-103"));
    session.setCommPort(serialPort());
    session.setLinkAddress(1);
    session.setCommonAddress(1);

    // 手算 ASDU 4（18 字节）：SCL=12.5f (00 00 48 41)，RET=12 (0C 00)，FAN=3 (03 00)，CP32 08:04:05.006 (8E 13 04 08)，CS=7F。
    session.feed(
        hex("68 14 14 68 08 01 04 81 01 01 A0 0A 00 00 48 41 0C 00 03 00 8E 13 04 08 7F 16"));
    Iec103Frame frame;
    CHECK(session.takeFrame(&frame));
    CHECK(frame.error == SessionOk && frame.typeId == Iec103MeasurandRelative);
    CHECK(frame.measurandValid && std::fabs(frame.shortCircuitLocation - 12.5f) < 1e-4f);
    CHECK(frame.relativeTime == 12 && frame.faultNumber == 3 && frame.hasCp32 && frame.hour == 8
          && frame.minute == 4 && frame.millisecond == 5006);

    QByteArray encoded;
    const QDateTime ts(QDate(2026, 11, 9), QTime(8, 4, 5, 6), Qt::UTC);
    CHECK(session.encodeMeasurandRelative(160, 10, 12.5f, 12, 3, ts, 1, &encoded) == SessionOk);
    CHECK(encoded
          == hex("68 14 14 68 08 01 04 81 01 01 A0 0A 00 00 48 41 0C 00 03 00 8E 13 04 08 7F 16"));

    // 广播链路地址 0xFF 采用 FC=4（SEND/NO REPLY，控制域 0x44）且不挂重发；普通地址 0x01 收到子站 NACK（功能码 1）时不翻转 FCB。
    Iec103Session broadcast(nameOf("IEC 60870-5-103"));
    broadcast.setCommPort(serialPort());
    broadcast.setLinkAddress(0xFF);
    broadcast.setCommonAddress(0xFF);
    CHECK(broadcast.encodeTimeSync(ts, 0, &encoded) == SessionOk);
    CHECK(!broadcast.hasOutstanding());
    CHECK(byteAt(encoded, 4) == 0x44);

    // 通用分类服务：ASDU 21 读整组（INF=241, GIN(3,0), KOD=1）与 ASDU 10 写/上送（R32.23 浮点 + DPI）。
    Iec103Session generic(nameOf("IEC 60870-5-103"));
    generic.setCommPort(serialPort());
    generic.setLinkAddress(1);
    generic.setCommonAddress(1);
    QByteArray genReadFrame;
    CHECK(generic.encodeGenericReadSingle(3, 0, Iec103KodActualValue, 0x2A, 0, &genReadFrame)
          == SessionOk);
    CHECK(generic.hasOutstanding());
    generic.cancelOutstanding();
    Iec103Session subPeer(nameOf("IEC 60870-5-103"));
    subPeer.setCommPort(serialPort());
    subPeer.setLinkAddress(1);
    subPeer.setCommonAddress(1);
    CHECK(subPeer.feed(genReadFrame) == SessionOk);
    CHECK(subPeer.takeFrame(&frame) && frame.error == SessionOk);
    CHECK(frame.typeId == Iec103GenericCommand && frame.cot == Iec103CotGenericRead
          && frame.fun == kIec103FunGeneric && frame.inf == Iec103InfReadGroupValues
          && frame.sinOrRii == 0x2A && frame.genericQueries.size() == 1
          && frame.genericQueries.at(0).group == 3 && frame.genericQueries.at(0).entry == 0);

    QVector<Iec103GenericItem> genItems;
    genItems.append(Iec103GenericItem::makeFloat32(3, 1, 50.25f));
    genItems.append(Iec103GenericItem::makeInt16(3, 2, -125));
    genItems.append(Iec103GenericItem::makeDpi(4, 1, 2));
    QByteArray genDataFrame;
    CHECK(subPeer.encodeGenericData(Iec103InfReadGroupValues, Iec103CotGenericRead, 0x2A, genItems,
                                    &genDataFrame)
          == SessionOk);
    CHECK(generic.feed(genDataFrame) == SessionOk);
    CHECK(generic.takeFrame(&frame) && frame.error == SessionOk);
    CHECK(frame.typeId == Iec103GenericData && frame.cot == Iec103CotGenericRead
          && frame.sinOrRii == 0x2A && frame.genericItems.size() == 3);
    CHECK(frame.genericItems.at(0).hasNumeric
          && std::fabs(frame.genericItems.at(0).numericValue - 50.25) < 1e-4);
    CHECK(frame.genericItems.at(1).hasNumeric
          && frame.genericItems.at(1).numericValue == -125.0);
    CHECK(frame.genericItems.at(2).hasDigital && frame.genericItems.at(2).dpi == 2);

    QByteArray poll1;
    CHECK(session.encodeResetLink(0, &poll1) == SessionOk);
    session.feed(hex("E5"));
    CHECK(session.takeFrame(&frame));
    CHECK(session.encodeClassPoll(2, 10, &poll1) == SessionOk);
    CHECK(byteAt(poll1, 1) == 0x7B);  // FCB=1
    // 子站回 NACK（0x01），下一次召唤 FCB 必须仍为 1（0x7B）。
    session.feed(hex("10 01 01 02 16"));
    CHECK(session.takeFrame(&frame) && frame.error == SessionOk);
    QByteArray poll2;
    CHECK(session.encodeClassPoll(2, 20, &poll2) == SessionOk);
    CHECK(byteAt(poll2, 1) == 0x7B);

    // 校验错的假变长帧紧接一个合法固定帧（嵌入在假帧体位置内），按 1 字节重同步可找回真帧。
    Iec103Session resync(nameOf("IEC 60870-5-103"));
    resync.setCommPort(serialPort());
    resync.setLinkAddress(1);
    resync.feed(hex("68 04 04 68 10 0B 01 0C 16 16"));
    int goodFixed = 0;
    while (resync.takeFrame(&frame)) {
        if (frame.kind == Iec103FrameFixed && frame.error == SessionOk && frame.control == 0x0B) {
            ++goodFixed;
        }
    }
    CHECK(goodFixed == 1);
}

// Modbus TCP Unit ID 0/255 单播、异常应答功能码核对、RTU 噪声假大长度重同步、cancelOutstanding 停重发。
void testModbusAndCanFixes()
{
    CommPortLink net = serialPort();
    net.PORTTYPE = CommPortTypeNetwork;
    net.PORTPROTOCOLID = 502;
    net.net.PARANETPORT = 502;
    net.net.PARANETADDR = QString::fromLatin1("caller-supplied");

    ModbusTcpSession tcp(nameOf("Modbus TCP"));
    tcp.setCommPort(net);
    TimeoutConfig tc;
    tc.ackTimeoutMs = 100;
    tc.retryLimit = 2;
    tcp.setTimeoutConfig(tc);

    // Unit ID 0 与 255 在 TCP 上均为合法单播并挂等应答。
    ModbusRequest req0;
    CHECK(ModbusTcpSession::bindRead(ModbusRtuSession::analogPoint(0, 501),
                                     ModbusReadHoldingRegisters, 0, 1, &req0)
          == SessionOk);
    QByteArray frame;
    CHECK(tcp.sendRequest(req0, 0, &frame) == SessionOk);
    CHECK(tcp.hasOutstanding());
    tcp.cancelOutstanding();
    CHECK(!tcp.hasOutstanding());
    CHECK(tcp.onTick(500).sendFrames.isEmpty());

    ModbusRequest req255;
    CHECK(ModbusTcpSession::bindRead(ModbusRtuSession::analogPoint(0, 502),
                                     ModbusReadHoldingRegisters, 255, 1, &req255)
          == SessionOk);
    CHECK(tcp.sendRequest(req255, 10, &frame) == SessionOk);
    CHECK(tcp.hasOutstanding());
    // 异常应答功能码不对（发 FC=3 却回 0x84）：必须判 SessionUnexpected。
    tcp.feed(frame.left(2) + hex("00 00 00 03 FF 84 02"));
    ModbusMessage msg;
    CHECK(tcp.takeMessage(&msg) && msg.error == SessionUnexpected);
    CHECK(!tcp.hasOutstanding());

    // RTU 噪声假大长度（01 03 C8）后面紧跟合法应答（01 03 02 00 0A 38 43）：不能被 0xC8 卡死。
    ModbusRtuSession* rtu = newRtuSession();
    CHECK(rtu->sendRequest(readOne(0, 520), 0, &frame) == SessionOk);
    rtu->feed(hex("01 03 C8 01 03 02 00 0A 38 43"));
    CHECK(takeValue(rtu, 520) == 10);
    // RTU cancelOutstanding 停止后续重发，且在旧应答窗口内仅拦同从站同形状读、放行异从站读。
    CHECK(rtu->sendRequest(readOne(1, 521), 100, &frame) == SessionOk);
    rtu->cancelOutstanding();
    CHECK(!rtu->hasOutstanding());
    CHECK(rtu->sendRequest(readOne(2, 522), 110, &frame) == SessionBusy);
    ModbusRequest otherSlave;
    CHECK(ModbusRtuSession::bindRead(ModbusRtuSession::analogPoint(2, 523),
                                     ModbusReadHoldingRegisters, 2, 1, &otherSlave)
          == SessionOk);
    CHECK(rtu->sendRequest(otherSlave, 110, &frame) == SessionOk);
    rtu->cancelOutstanding();
    CHECK(rtu->onTick(1000).sendFrames.isEmpty());
    CHECK(rtu->sendRequest(readOne(2, 522), 1000, &frame) == SessionOk);
    rtu->cancelOutstanding();
    // RTU 广播地址 0 严禁读请求（FC01..04），仅支持写广播；TCP Unit ID 0 与事务号 0 均合法。
    ModbusRequest rtuBroadcastRead;
    CHECK(ModbusRtuSession::bindRead(ModbusRtuSession::analogPoint(0, 524),
                                     ModbusReadHoldingRegisters, 0, 1, &rtuBroadcastRead)
          == SessionOk);
    CHECK(rtu->sendRequest(rtuBroadcastRead, 1100, &frame) == SessionRejected);
    QByteArray tcpTx0;
    CHECK(ModbusTcpSession::encodeRequest(req0, 0, &tcpTx0) == SessionOk);
    delete rtu;

    // CAN cancelOutstanding 停止后续重发。
    CanSession can(nameOf("CAN"));
    can.setCommPort(serialPort());
    can.setTimeoutConfig(tc);
    CanFrame cf;
    cf.identifier = 0x123;
    cf.dlc = 1;
    cf.data[0] = 1;
    CHECK(can.encode(cf, 0, true, &frame) == SessionOk);
    CHECK(can.hasOutstanding());
    can.cancelOutstanding();
    CHECK(!can.hasOutstanding());
    CHECK(can.onTick(500).sendFrames.isEmpty());

    // COMM-01: cancelUnsent 撤销发送失败的请求，不留重发槽；RTU 未发出的读不置旧应答防撞窗口；
    // 103 encodeResetLink 失败时不污染 FCB。
    {
        ModbusTcpSession tcpUnsent(nameOf("MODBUS-TCP"));
        tcpUnsent.setCommPort(net);
        tcpUnsent.setTimeoutConfig(tc);
        ModbusRequest writeCoil;
        CHECK(ModbusTcpSession::bindWriteCoils(ModbusRtuSession::controlPoint(1, 0, 701),
                                               ModbusWriteSingleCoil, 1, QVector<quint8>(1, 1),
                                               &writeCoil)
              == SessionOk);
        CHECK(tcpUnsent.sendRequest(writeCoil, 0, &frame) == SessionOk);
        CHECK(tcpUnsent.hasOutstanding());
        tcpUnsent.cancelUnsent();
        CHECK(!tcpUnsent.hasOutstanding());
        CHECK(tcpUnsent.onTick(500).sendFrames.isEmpty());
    }
    {
        ModbusRtuSession rtuUnsent(nameOf("MODBUS-RTU"));
        rtuUnsent.setCommPort(serialPort());
        rtuUnsent.setTimeoutConfig(tc);
        CHECK(rtuUnsent.sendRequest(readOne(1, 525), 0, &frame) == SessionOk);
        CHECK(rtuUnsent.hasOutstanding());
        rtuUnsent.cancelUnsent();
        CHECK(!rtuUnsent.hasOutstanding());
        CHECK(rtuUnsent.onTick(500).sendFrames.isEmpty());
        // 未曾发上总线的读被 cancelUnsent 后，立即可重试同从站同形状读（不被 stale 窗口误拦）。
        CHECK(rtuUnsent.sendRequest(readOne(1, 525), 10, &frame) == SessionOk);
        rtuUnsent.cancelUnsent();
    }
    {
        Iec103Session s103(nameOf("IEC103"));
        s103.setCommPort(serialPort());
        s103.setTimeoutConfig(tc);
        s103.setLinkAddress(1);
        s103.setCommonAddress(1);
        s103.setFcb(false);
        CHECK(s103.encodeGeneralCommand(160, 1, 2, 1, 0, &frame) == SessionOk);
        CHECK(s103.hasOutstanding());
        // 在途未结束时调用 encodeResetLink 失败，不得提前把 FCB 改成 true。
        CHECK(s103.encodeResetLink(10, &frame) == SessionBusy);
        CHECK(!s103.fcb());
        s103.cancelUnsent();
        CHECK(!s103.hasOutstanding());
        CHECK(s103.onTick(500).sendFrames.isEmpty());
    }
    {
        CanSession canUnsent(nameOf("CAN"));
        canUnsent.setCommPort(serialPort());
        canUnsent.setTimeoutConfig(tc);
        CHECK(canUnsent.encode(cf, 0, true, &frame) == SessionOk);
        CHECK(canUnsent.hasOutstanding());
        canUnsent.cancelUnsent();
        CHECK(!canUnsent.hasOutstanding());
        CHECK(canUnsent.onTick(500).sendFrames.isEmpty());
    }
}

}  // namespace

int main(int argc, char* argv[])
{
    arp::core::Cli cli(kProgram,
                       "用法：arp_protocol_link_check [选项]\n"
                       "按手算字节核对 103、Modbus RTU、CAN 的链路行为与取值，全部通过返回 0。");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    testIec103Measurands();
    testIec103FcbAfterReset();
    testRtuLateReplyAfterRetry();
    testRtuDrainEndsAfterLastSend();
    testRtuMalformedReply();
    testRtuExceptionReply();
    testRtuWriteEcho();
    testCanRemoteNotReply();
    testCanBadFlagsResync();
    testIec103Fixes();
    testModbusAndCanFixes();
    if (g_fails != 0) {
        std::fprintf(stderr, "%s: %d check(s) failed\n", kProgram, g_fails);
        return 1;
    }
    std::printf("link (103, Modbus RTU, CAN) ok\n");
    return 0;
}
