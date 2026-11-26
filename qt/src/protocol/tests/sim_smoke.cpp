#include "sim_peer.h"

#include <QtCore/QDate>
#include <QtCore/QDateTime>
#include <QtCore/QTime>

#include <cstdio>

namespace {

int g_fails = 0;

void fail(const char* file, int line, const char* text)
{
    std::fprintf(stderr, "FAIL %s:%d %s\n", file, line, text);
    ++g_fails;
}

#define CHECK(cond) \
    do { \
        if (!(cond)) { \
            fail(__FILE__, __LINE__, #cond); \
        } \
    } while (0)

arp::protocol::ProtocolName nameOf(qint64 id, qint64 protocolId, const char* name, const char* realId, const char* tag)
{
    arp::protocol::ProtocolName value;
    value.protocolsId = id;
    value.protocolId = protocolId;
    value.protocolName = QString::fromLatin1(name);
    value.realProtocolId = QString::fromLatin1(realId);
    value.tagInfo = QString::fromLatin1(tag);
    return value;
}

arp::protocol::CommPortLink serialPort()
{
    arp::protocol::CommPortLink port;
    port.PORTID = 1;
    port.PORTLOGICID = 1;
    port.IFOPENED = 1;
    port.PORTUSAGE = arp::protocol::CommPortUsageAcquisition;
    port.NODEALIAID = 1;
    port.SITEID = 1;
    port.PORTINSECTID = 4;
    port.SLAVEPORTINSECTID = 5;
    port.MAINSLAVE = 1;
    port.PORTTYPE = arp::protocol::CommPortTypeSerial;
    port.PORTPROTOCOLID = 103;
    port.POLLINGINTV = 1000;
    port.IDLEINTV = 500;
    port.serial.PARAASYNMODE = 0;
    port.serial.PARAASYNBAUD = 9600;
    port.serial.PARAASYNDATABIT = 8;
    port.serial.PARAASYNSTOPBIT = arp::protocol::SerialStopBitsOne;
    port.serial.PARAASYNCHECKBIT = 2;
    return port;
}

arp::protocol::CommPortLink netPort(int portNumber, bool backup)
{
    arp::protocol::CommPortLink port = serialPort();
    port.PORTTYPE = arp::protocol::CommPortTypeNetwork;
    port.PORTPROTOCOLID = portNumber == 2404 ? 104 : 502;
    port.net.PARANETPORT = portNumber;
    port.net.useBackup = backup;
    port.net.PARANETADDR = QString::fromLatin1("caller-supplied");
    port.net.PARANETADDRB = QString::fromLatin1("caller-supplied");
    return port;
}

arp::protocol::CommPortLink canPort(int mode, int speed)
{
    arp::protocol::CommPortLink port = serialPort();
    port.PORTTYPE = arp::protocol::CommPortTypeCan;
    port.PORTPROTOCOLID = 5;
    port.can.PARACANMODE = mode;
    port.can.PARACANSPEED = speed;
    return port;
}

QDateTime sampleTime()
{
    return QDateTime(QDate(2020, 1, 2), QTime(8, 4, 5, 6), Qt::UTC);
}

arp::protocol::DualNetBinding abBinding(qint64 protocolsId, bool parallel)
{
    arp::protocol::DualNetBinding binding;
    binding.doubleNet = 1;
    binding.bDoubleNet = 1;
    binding.doubleMainOrMainSlave = parallel ? 1 : 0;
    binding.protocolsId = protocolsId;
    binding.aYxId = 11;
    binding.bYxId = 12;
    binding.aChannelUsingYxId = 13;
    binding.bChannelUsingYxId = 14;
    binding.card1YxId = 15;
    binding.card2YxId = 16;
    return binding;
}

void sendFromMaster(arp::protocol::test::LoopbackPipe* pipe,
                    const arp::protocol::Session& session,
                    const QByteArray& frame)
{
    const QVector<int> sides = session.transmitSides();
    if (sides.isEmpty()) {
        pipe->sendToPeer(frame, arp::protocol::NetSideNone);
        return;
    }
    for (int i = 0; i < sides.size(); ++i) {
        pipe->sendToPeer(frame, sides.at(i));
    }
}

void sendFromMaster(arp::protocol::test::LoopbackPipe* pipe, const arp::protocol::SessionTick& tick)
{
    pipe->sendToPeer(tick.sendFrames, tick.netSides);
}

bool pump103(arp::protocol::Iec103Session* master,
             arp::protocol::test::Iec103SimPeer* peer,
             arp::protocol::test::LoopbackPipe* pipe,
             QVector<arp::protocol::Iec103Frame>* frames)
{
    QByteArray bytes;
    int side = arp::protocol::NetSideNone;
    bool delivered = false;
    int spins = 0;
    while (spins < 32) {
        ++spins;
        bool progress = false;
        while (pipe->recvForPeer(&bytes, &side)) {
            QVector<QByteArray> replies;
            const arp::protocol::SessionError error = peer->reply(bytes, side, &replies);
            if (error != arp::protocol::SessionOk && error != arp::protocol::SessionNeedMore) {
                return false;
            }
            pipe->sendToMaster(replies, side);
            progress = true;
        }
        while (pipe->recvForMaster(&bytes, &side)) {
            const arp::protocol::SessionError error = master->feed(bytes, side);
            if (error != arp::protocol::SessionOk && error != arp::protocol::SessionNeedMore) {
                return false;
            }
            arp::protocol::Iec103Frame frame;
            while (master->takeFrame(&frame)) {
                if (frames != 0) {
                    frames->append(frame);
                }
                if (frame.error != arp::protocol::SessionOk) {
                    return false;
                }
            }
            delivered = true;
            progress = true;
        }
        if (!progress) {
            break;
        }
    }
    return delivered;
}

const arp::protocol::Iec103Frame* find103(const QVector<arp::protocol::Iec103Frame>& frames, int typeId)
{
    for (int i = 0; i < frames.size(); ++i) {
        if (frames.at(i).typeId == typeId) {
            return &frames.at(i);
        }
    }
    return 0;
}

bool pump104(arp::protocol::Iec104Session* master,
             arp::protocol::test::Iec104SimPeer* peer,
             arp::protocol::test::LoopbackPipe* pipe,
             qint64 nowMs,
             QVector<arp::protocol::Iec104Apdu>* apdus)
{
    QByteArray bytes;
    int side = arp::protocol::NetSideNone;
    bool delivered = false;
    int spins = 0;
    while (spins < 32) {
        ++spins;
        bool progress = false;
        while (pipe->recvForPeer(&bytes, &side)) {
            QVector<QByteArray> replies;
            const arp::protocol::SessionError error = peer->reply(bytes, side, nowMs, &replies);
            if (error != arp::protocol::SessionOk && error != arp::protocol::SessionNeedMore) {
                return false;
            }
            pipe->sendToMaster(replies, side);
            progress = true;
        }
        while (pipe->recvForMaster(&bytes, &side)) {
            const arp::protocol::SessionError error = master->feed(bytes, nowMs, side);
            if (error != arp::protocol::SessionOk && error != arp::protocol::SessionNeedMore) {
                return false;
            }
            arp::protocol::Iec104Apdu apdu;
            while (master->takeApdu(&apdu)) {
                if (apdus != 0) {
                    apdus->append(apdu);
                }
                if (apdu.error != arp::protocol::SessionOk) {
                    return false;
                }
            }
            delivered = true;
            progress = true;
        }
        const QVector<QByteArray> extra = master->pullOutgoing();
        for (int i = 0; i < extra.size(); ++i) {
            sendFromMaster(pipe, *master, extra.at(i));
            progress = true;
        }
        if (!progress) {
            break;
        }
    }
    return delivered;
}

const arp::protocol::Iec104Apdu* find104(const QVector<arp::protocol::Iec104Apdu>& apdus, int typeId, quint8 cot)
{
    for (int i = 0; i < apdus.size(); ++i) {
        if (apdus.at(i).typeId == typeId && apdus.at(i).cot == cot) {
            return &apdus.at(i);
        }
    }
    return 0;
}

void test103()
{
    const int before = g_fails;
    using namespace arp::protocol;
    using namespace arp::protocol::test;
    const ProtocolName name = nameOf(1, 103, "IEC 60870-5-103", "IEC60870-5-103", "103");
    const CommPortLink port = serialPort();
    Iec103Session master(name);
    Iec103SimPeer peer(name, port, 0x0C, sampleTime());
    LoopbackPipe pipe;
    master.setCommPort(port);
    master.setLinkAddress(0x0C);
    master.setCommonAddress(0x0C);

    QByteArray status;
    CHECK(master.encodeRequestLinkStatus(0, &status) == SessionOk);
    sendFromMaster(&pipe, master, status);
    QVector<Iec103Frame> frames;
    CHECK(pump103(&master, &peer, &pipe, &frames));
    CHECK(!frames.isEmpty());
    CHECK(frames.last().kind == Iec103FrameFixed);
    CHECK(frames.last().functionCode == 11);
    CHECK(master.linkState() == LinkStateUp);
    CHECK(!master.hasOutstanding());

    frames.clear();
    QByteArray reset;
    CHECK(master.encodeResetLink(10, &reset) == SessionOk);
    sendFromMaster(&pipe, master, reset);
    CHECK(pump103(&master, &peer, &pipe, &frames));
    CHECK(!frames.isEmpty());
    CHECK(frames.last().kind == Iec103FrameSingle);
    CHECK(!master.hasOutstanding());

    frames.clear();
    QByteArray class1;
    CHECK(master.encodeClassPoll(1, 20, &class1) == SessionOk);
    sendFromMaster(&pipe, master, class1);
    CHECK(pump103(&master, &peer, &pipe, &frames));
    CHECK(!master.hasOutstanding());

    frames.clear();
    QByteArray class2;
    CHECK(master.encodeClassPoll(2, 30, &class2) == SessionOk);
    sendFromMaster(&pipe, master, class2);
    CHECK(pump103(&master, &peer, &pipe, &frames));
    CHECK(!master.hasOutstanding());

    frames.clear();
    QByteArray gi;
    CHECK(master.encodeGeneralInterrogation(5, 50, &gi) == SessionOk);
    sendFromMaster(&pipe, master, gi);
    CHECK(pump103(&master, &peer, &pipe, &frames));
    CHECK(!master.hasOutstanding());
    const Iec103Frame* digital = find103(frames, Iec103TimeTagged);
    CHECK(digital != 0);
    CHECK(digital->fun == 160);
    CHECK(digital->inf == 1);
    CHECK(digital->dpi == 2);
    CHECK(digital->role == RoleDigital);
    const Iec103Frame* analog = find103(frames, Iec103Measurand);
    CHECK(analog != 0);
    CHECK(analog->fun == 160);
    CHECK(analog->inf == 8);
    CHECK(analog->measurand == 1234);
    CHECK(analog->role == RoleAnalog);
    const Iec103Frame* end = find103(frames, Iec103InterrogationEnd);
    CHECK(end != 0);
    CHECK(end->scn == 5);
    CHECK(end->cot == 10);

    frames.clear();
    QByteArray timed;
    CHECK(master.encodeTimeSync(sampleTime(), 60, &timed) == SessionOk);
    sendFromMaster(&pipe, master, timed);
    CHECK(pump103(&master, &peer, &pipe, &frames));
    CHECK(!master.hasOutstanding());

    frames.clear();
    QByteArray command;
    CHECK(master.encodeGeneralCommand(11, 22, 2, 5, 70, &command) == SessionOk);
    sendFromMaster(&pipe, master, command);
    CHECK(pump103(&master, &peer, &pipe, &frames));
    CHECK(!master.hasOutstanding());
    CHECK(master.linkState() == LinkStateUp);

    if (g_fails == before) {
        std::printf("IEC 60870-5-103 sim ok\n");
    }
}

void test104()
{
    const int before = g_fails;
    using namespace arp::protocol;
    using namespace arp::protocol::test;
    const ProtocolName name = nameOf(2, 104, "IEC 60870-5-104", "IEC60870-5-104", "104");
    const CommPortLink port = netPort(2404, false);
    Iec104Session master(name);
    Iec104SimPeer peer(name, port, 7);
    LoopbackPipe pipe;
    master.setCommPort(port);
    master.setCommonAddress(7);

    QByteArray start;
    CHECK(master.encodeStartDt(0, &start) == SessionOk);
    sendFromMaster(&pipe, master, start);
    QVector<Iec104Apdu> apdus;
    CHECK(pump104(&master, &peer, &pipe, 0, &apdus));
    CHECK(!apdus.isEmpty());
    CHECK(apdus.last().format == Iec104FormatU);
    CHECK(apdus.last().uControl == Iec104StartDtCon);
    CHECK(master.linkState() == LinkStateUp);
    CHECK(!master.hasOutstanding());

    apdus.clear();
    QByteArray gi;
    CHECK(master.encodeGeneralInterrogation(20, 6, 10, &gi) == SessionOk);
    sendFromMaster(&pipe, master, gi);
    CHECK(pump104(&master, &peer, &pipe, 10, &apdus));
    const Iec104Apdu* confirm = find104(apdus, C_IC_NA_1, 7);
    CHECK(confirm != 0);
    CHECK(confirm->infoByte == 20);
    const Iec104Apdu* digital = find104(apdus, M_SP_NA_1, 20);
    CHECK(digital != 0);
    CHECK(digital->pointId == 1001);
    CHECK(digital->role == RoleDigital);
    const Iec104Apdu* analog = find104(apdus, M_ME_NA_1, 20);
    CHECK(analog != 0);
    CHECK(analog->pointId == 1003);
    CHECK(analog->integerValue == 1000);
    const Iec104Apdu* end = find104(apdus, C_IC_NA_1, 10);
    CHECK(end != 0);
    CHECK(!master.hasOutstanding());

    apdus.clear();
    QByteArray command;
    CHECK(master.encodeSingleCommand(2002, makeSco(true, false), 6, 20, &command) == SessionOk);
    sendFromMaster(&pipe, master, command);
    CHECK(pump104(&master, &peer, &pipe, 20, &apdus));
    const Iec104Apdu* cmdCon = find104(apdus, C_SC_NA_1, 7);
    CHECK(cmdCon != 0);
    CHECK(cmdCon->pointId == 2002);
    CHECK(cmdCon->infoByte == makeSco(true, false));
    CHECK(!master.hasOutstanding());

    apdus.clear();
    QByteArray clock;
    CHECK(master.encodeTimeSync(sampleTime(), 6, 30, &clock) == SessionOk);
    sendFromMaster(&pipe, master, clock);
    CHECK(pump104(&master, &peer, &pipe, 30, &apdus));
    const Iec104Apdu* clockCon = find104(apdus, C_CS_NA_1, 7);
    CHECK(clockCon != 0);
    CHECK(clockCon->hasTime);
    CHECK(clockCon->absoluteTime == sampleTime());
    CHECK(!master.hasOutstanding());

    apdus.clear();
    QByteArray testfr;
    CHECK(master.encodeTestFr(40, &testfr) == SessionOk);
    sendFromMaster(&pipe, master, testfr);
    CHECK(pump104(&master, &peer, &pipe, 40, &apdus));
    bool sawTestCon = false;
    for (int i = 0; i < apdus.size(); ++i) {
        if (apdus.at(i).format == Iec104FormatU && apdus.at(i).uControl == Iec104TestFrCon) {
            sawTestCon = true;
        }
    }
    CHECK(sawTestCon);
    CHECK(!master.hasOutstanding());

    apdus.clear();
    QByteArray stop;
    CHECK(master.encodeStopDt(50, &stop) == SessionOk);
    sendFromMaster(&pipe, master, stop);
    CHECK(pump104(&master, &peer, &pipe, 50, &apdus));
    bool sawStopCon = false;
    for (int i = 0; i < apdus.size(); ++i) {
        if (apdus.at(i).format == Iec104FormatU && apdus.at(i).uControl == Iec104StopDtCon) {
            sawStopCon = true;
        }
    }
    CHECK(sawStopCon);
    CHECK(master.linkState() == LinkStateStopped);
    CHECK(!master.hasOutstanding());

    if (g_fails == before) {
        std::printf("IEC 60870-5-104 sim ok\n");
    }
}

void testRtu()
{
    const int before = g_fails;
    using namespace arp::protocol;
    using namespace arp::protocol::test;
    const ProtocolName name = nameOf(3, 3, "Modbus RTU", "MODBUS-RTU", "RTU");
    CommPortLink port = serialPort();
    port.PORTPROTOCOLID = 3;
    ModbusRtuSession master(name);
    ModbusSimPeer peer(1);
    master.setCommPort(port);

    ModbusRequest holding;
    CHECK(ModbusRtuSession::bindRead(ModbusRtuSession::analogPoint(0, 501), ModbusReadHoldingRegisters, 1, 10, &holding) == SessionOk);
    QByteArray request;
    CHECK(master.sendRequest(holding, 0, &request) == SessionOk);
    QByteArray reply;
    CHECK(peer.replyRtu(request, &reply) == SessionOk);
    CHECK(!reply.isEmpty());
    CHECK(master.feed(reply) == SessionOk);
    ModbusMessage got;
    CHECK(master.takeMessage(&got));
    CHECK(got.error == SessionOk);
    CHECK(got.role == RoleAnalog);
    CHECK(got.signalId == 501);
    CHECK(got.registers.size() == 10);
    CHECK(got.registers.at(0) == 100);
    CHECK(got.registers.at(9) == 109);
    CHECK(master.linkState() == LinkStateUp);
    CHECK(!master.hasOutstanding());

    ModbusRequest coils;
    CHECK(ModbusRtuSession::bindRead(ModbusRtuSession::digitalPoint(19, 601), ModbusReadCoils, 1, 1, &coils) == SessionOk);
    CHECK(master.sendRequest(coils, 10, &request) == SessionOk);
    CHECK(peer.replyRtu(request, &reply) == SessionOk);
    CHECK(master.feed(reply) == SessionOk);
    CHECK(master.takeMessage(&got));
    CHECK(got.coils.size() == 1);
    CHECK(got.coils.at(0) == 1);
    CHECK(got.signalId == 601);
    CHECK(!master.hasOutstanding());

    ModbusRequest input;
    CHECK(ModbusRtuSession::bindRead(ModbusRtuSession::powerPoint(4, 701), ModbusReadInputRegisters, 1, 1, &input) == SessionOk);
    CHECK(master.sendRequest(input, 20, &request) == SessionOk);
    CHECK(peer.replyRtu(request, &reply) == SessionOk);
    CHECK(master.feed(reply) == SessionOk);
    CHECK(master.takeMessage(&got));
    CHECK(got.registers.size() == 1);
    CHECK(got.registers.at(0) == 0x1234);
    CHECK(got.role == RolePower);

    QVector<quint8> on;
    on.append(1);
    ModbusRequest coilWrite;
    CHECK(ModbusRtuSession::bindWriteCoils(ModbusRtuSession::controlPoint(10, 3, 801), ModbusWriteSingleCoil, 1, on, &coilWrite) == SessionOk);
    CHECK(master.sendRequest(coilWrite, 30, &request) == SessionOk);
    CHECK(peer.replyRtu(request, &reply) == SessionOk);
    CHECK(master.feed(reply) == SessionOk);
    CHECK(master.takeMessage(&got));
    CHECK(got.function == ModbusWriteSingleCoil);
    CHECK(got.signalId == 801);
    CHECK(!master.hasOutstanding());

    QVector<quint16> oneReg;
    oneReg.append(0x0003);
    ModbusRequest regWrite;
    CHECK(ModbusRtuSession::bindWriteRegisters(ModbusRtuSession::setpointPoint(12, 4, 901), ModbusWriteSingleRegister, 1, oneReg, &regWrite) == SessionOk);
    CHECK(master.sendRequest(regWrite, 40, &request) == SessionOk);
    CHECK(peer.replyRtu(request, &reply) == SessionOk);
    CHECK(master.feed(reply) == SessionOk);
    CHECK(master.takeMessage(&got));
    CHECK(got.function == ModbusWriteSingleRegister);
    CHECK(got.registers.size() == 1);
    CHECK(got.registers.at(0) == 0x0003);

    QVector<quint8> several;
    several.append(1);
    several.append(0);
    several.append(1);
    ModbusRequest multiCoil;
    CHECK(ModbusRtuSession::bindWriteCoils(ModbusRtuSession::controlPoint(20, 3, 802), ModbusWriteMultipleCoils, 1, several, &multiCoil) == SessionOk);
    CHECK(master.sendRequest(multiCoil, 50, &request) == SessionOk);
    CHECK(peer.replyRtu(request, &reply) == SessionOk);
    CHECK(master.feed(reply) == SessionOk);
    CHECK(master.takeMessage(&got));
    CHECK(got.function == ModbusWriteMultipleCoils);
    CHECK(got.quantity == 3);
    CHECK(got.channel == 20);

    QVector<quint16> twoRegs;
    twoRegs.append(0x1111);
    twoRegs.append(0x2222);
    ModbusRequest multiReg;
    CHECK(ModbusRtuSession::bindWriteRegisters(ModbusRtuSession::setpointPoint(30, 4, 902), ModbusWriteMultipleRegisters, 1, twoRegs, &multiReg) == SessionOk);
    CHECK(master.sendRequest(multiReg, 60, &request) == SessionOk);
    CHECK(peer.replyRtu(request, &reply) == SessionOk);
    CHECK(master.feed(reply) == SessionOk);
    CHECK(master.takeMessage(&got));
    CHECK(got.function == ModbusWriteMultipleRegisters);
    CHECK(got.quantity == 2);

    ModbusRequest missing;
    CHECK(ModbusRtuSession::bindRead(ModbusRtuSession::analogPoint(60, 599), ModbusReadHoldingRegisters, 1, 8, &missing) == SessionOk);
    CHECK(master.sendRequest(missing, 70, &request) == SessionOk);
    CHECK(peer.replyRtu(request, &reply) == SessionOk);
    CHECK(master.feed(reply) == SessionOk);
    CHECK(master.takeMessage(&got));
    CHECK(got.exception);
    CHECK(got.exceptionCode == 2);
    CHECK(master.linkState() == LinkStateUp);

    ModbusRequest broadcast;
    CHECK(ModbusRtuSession::bindWriteCoils(ModbusRtuSession::controlPoint(10, 3, 801), ModbusWriteSingleCoil, 0, on, &broadcast) == SessionOk);
    CHECK(master.sendRequest(broadcast, 80, &request) == SessionOk);
    CHECK(!master.hasOutstanding());
    CHECK(peer.replyRtu(request, &reply) == SessionOk);
    CHECK(reply.isEmpty());

    if (g_fails == before) {
        std::printf("Modbus RTU sim ok\n");
    }
}

void testTcp()
{
    const int before = g_fails;
    using namespace arp::protocol;
    using namespace arp::protocol::test;
    const ProtocolName name = nameOf(4, 4, "Modbus TCP", "MODBUS-TCP", "TCP");
    const CommPortLink port = netPort(502, false);
    ModbusTcpSession master(name);
    ModbusSimPeer peer(1);
    master.setCommPort(port);

    ModbusRequest holding;
    CHECK(ModbusRtuSession::bindRead(ModbusRtuSession::analogPoint(0, 501), ModbusReadHoldingRegisters, 1, 10, &holding) == SessionOk);
    QByteArray request;
    CHECK(master.sendRequest(holding, 0, &request) == SessionOk);
    CHECK(master.nextTransactionId() == 2);
    QByteArray reply;
    CHECK(peer.replyTcp(request, &reply) == SessionOk);
    CHECK(!reply.isEmpty());
    CHECK(master.feed(reply) == SessionOk);
    ModbusMessage got;
    CHECK(master.takeMessage(&got));
    CHECK(got.error == SessionOk);
    CHECK(got.transactionId == 1);
    CHECK(got.registers.size() == 10);
    CHECK(got.registers.at(0) == 100);
    CHECK(master.linkState() == LinkStateUp);
    CHECK(!master.hasOutstanding());

    ModbusRequest coils;
    CHECK(ModbusRtuSession::bindRead(ModbusRtuSession::digitalPoint(19, 601), ModbusReadCoils, 1, 1, &coils) == SessionOk);
    CHECK(master.sendRequest(coils, 10, &request) == SessionOk);
    CHECK(peer.replyTcp(request, &reply) == SessionOk);
    CHECK(master.feed(reply) == SessionOk);
    CHECK(master.takeMessage(&got));
    CHECK(got.transactionId == 2);
    CHECK(got.coils.at(0) == 1);
    CHECK(!master.hasOutstanding());

    QVector<quint16> oneReg;
    oneReg.append(0x00AB);
    ModbusRequest regWrite;
    CHECK(ModbusRtuSession::bindWriteRegisters(ModbusRtuSession::setpointPoint(12, 4, 901), ModbusWriteSingleRegister, 1, oneReg, &regWrite) == SessionOk);
    CHECK(master.sendRequest(regWrite, 20, &request) == SessionOk);
    CHECK(peer.replyTcp(request, &reply) == SessionOk);
    CHECK(master.feed(reply) == SessionOk);
    CHECK(master.takeMessage(&got));
    CHECK(got.function == ModbusWriteSingleRegister);
    CHECK(got.registers.at(0) == 0x00AB);

    ModbusRequest missing;
    CHECK(ModbusRtuSession::bindRead(ModbusRtuSession::analogPoint(60, 599), ModbusReadHoldingRegisters, 1, 8, &missing) == SessionOk);
    CHECK(master.sendRequest(missing, 30, &request) == SessionOk);
    CHECK(peer.replyTcp(request, &reply) == SessionOk);
    CHECK(master.feed(reply) == SessionOk);
    CHECK(master.takeMessage(&got));
    CHECK(got.exception);
    CHECK(got.exceptionCode == 2);

    if (g_fails == before) {
        std::printf("Modbus TCP sim ok\n");
    }
}

void testCan()
{
    const int before = g_fails;
    using namespace arp::protocol;
    using namespace arp::protocol::test;
    const ProtocolName name = nameOf(5, 5, "CAN", "CAN", "CAN");
    CanSession master(name);
    CanSimPeer peer(name, canPort(0, 250000));
    master.setCommPort(canPort(0, 250000));

    CanFrame standard;
    standard.identifier = 0x123;
    standard.extended = false;
    standard.dlc = 8;
    standard.channel = 0x123;
    standard.role = RoleDigital;
    for (int i = 0; i < 8; ++i) {
        standard.data[i] = static_cast<quint8>(i + 1);
    }
    QByteArray request;
    CHECK(master.encode(standard, 0, true, &request) == SessionOk);
    CHECK(master.hasOutstanding());
    QByteArray reply;
    CHECK(peer.reply(request, 1, &reply) == SessionOk);
    CHECK(!reply.isEmpty());
    CHECK(master.feed(reply) == SessionOk);
    CanFrame got;
    CHECK(master.takeFrame(&got));
    CHECK(got.error == SessionOk);
    CHECK(got.identifier == 0x123);
    CHECK(!got.extended);
    CHECK(got.dlc == 8);
    CHECK(got.data[7] == 9);
    CHECK(master.linkState() == LinkStateUp);
    CHECK(!master.hasOutstanding());

    CanSession extended(name);
    CanSimPeer extPeer(name, canPort(1, 125000));
    extended.setCommPort(canPort(1, 125000));
    CanFrame ext;
    ext.identifier = 0x1ABCDE;
    ext.extended = true;
    ext.dlc = 2;
    ext.channel = 0x1ABCDE;
    ext.data[0] = 0xAA;
    ext.data[1] = 0x55;
    QByteArray extReq;
    CHECK(extended.encode(ext, 0, true, &extReq) == SessionOk);
    QByteArray extReply;
    CHECK(extPeer.reply(extReq, 1, &extReply) == SessionOk);
    CHECK(extended.feed(extReply) == SessionOk);
    CHECK(extended.takeFrame(&got));
    CHECK(got.extended);
    CHECK(got.identifier == 0x1ABCDE);
    CHECK(got.dlc == 2);
    CHECK(got.data[0] == 0xAA);
    CHECK(got.data[1] == 0x56);
    CHECK(!extended.hasOutstanding());

    CanFrame remote;
    remote.identifier = 0x123;
    remote.extended = false;
    remote.remote = true;
    remote.dlc = 4;
    remote.channel = 0x123;
    QByteArray rtr;
    CHECK(master.encode(remote, 10, true, &rtr) == SessionOk);
    QByteArray rtrReply;
    CHECK(peer.reply(rtr, 11, &rtrReply) == SessionOk);
    CHECK(master.feed(rtrReply) == SessionOk);
    CHECK(master.takeFrame(&got));
    CHECK(!got.remote);
    CHECK(got.identifier == 0x123);
    CHECK(got.dlc == 4);
    CHECK(got.data[0] == 0xA0);
    CHECK(!master.hasOutstanding());

    if (g_fails == before) {
        std::printf("CAN sim ok\n");
    }
}

void testDualNet()
{
    const int before = g_fails;
    using namespace arp::protocol;
    using namespace arp::protocol::test;
    const CommPortLink port = netPort(2404, false);

    Iec104Session iec104(nameOf(2, 104, "IEC 60870-5-104", "IEC60870-5-104", "104"));
    Iec104SimPeer peer104(iec104.protocolName(), port, 7);
    LoopbackPipe pipe104;
    iec104.setCommPort(port);
    iec104.setCommonAddress(7);
    iec104.setDualNet(abBinding(2, false));
    CHECK(iec104.dualNet().mode() == DualRunSwitch);
    CHECK(iec104.dualNet().active() == NetSideA);

    QByteArray start;
    CHECK(iec104.encodeStartDt(0, &start) == SessionOk);
    CHECK(iec104.transmitSides().size() == 1);
    CHECK(iec104.transmitSides().at(0) == NetSideA);
    sendFromMaster(&pipe104, iec104, start);
    QVector<Iec104Apdu> apdus;
    CHECK(pump104(&iec104, &peer104, &pipe104, 0, &apdus));
    CHECK(iec104.linkState() == LinkStateUp);
    CHECK(!iec104.hasOutstanding());

    SessionTick toB = iec104.notePathDown(NetSideA, 10);
    CHECK(toB.error == SessionOk);
    CHECK(toB.sendFrames.size() == 1);
    CHECK(toB.netSides.at(0) == NetSideB);
    sendFromMaster(&pipe104, toB);
    apdus.clear();
    CHECK(pump104(&iec104, &peer104, &pipe104, 10, &apdus));
    CHECK(iec104.linkState() == LinkStateUp);
    CHECK(iec104.dualNet().active() == NetSideB);
    CHECK(!iec104.hasOutstanding());
    const quint8 startCon[] = {0x68, 0x04, 0x0B, 0x00, 0x00, 0x00};
    CHECK(iec104.feed(QByteArray(reinterpret_cast<const char*>(startCon), 6), 20, NetSideA) == SessionUnexpected);

    QByteArray gi;
    CHECK(iec104.encodeGeneralInterrogation(20, 6, 30, &gi) == SessionOk);
    sendFromMaster(&pipe104, iec104, gi);
    apdus.clear();
    CHECK(pump104(&iec104, &peer104, &pipe104, 30, &apdus));
    CHECK(find104(apdus, M_SP_NA_1, 20) != 0);
    CHECK(!iec104.hasOutstanding());

    Iec103Session iec103(nameOf(1, 103, "IEC 60870-5-103", "IEC60870-5-103", "103"));
    CommPortLink serial = serialPort();
    serial.net.PARANETPORT = 2404;
    serial.net.PARANETADDR = QString::fromLatin1("caller-supplied");
    serial.net.PARANETADDRB = QString::fromLatin1("caller-supplied");
    Iec103SimPeer peer103(iec103.protocolName(), serial, 1, sampleTime());
    LoopbackPipe pipe103;
    iec103.setCommPort(serial);
    iec103.setLinkAddress(1);
    iec103.setCommonAddress(1);
    iec103.setDualNet(abBinding(1, false));
    QByteArray polled;
    CHECK(iec103.encodeClassPoll(1, 0, &polled) == SessionOk);
    CHECK(iec103.transmitSides().at(0) == NetSideA);
    CHECK(iec103.hasOutstanding());
    SessionTick moved = iec103.notePathDown(NetSideA, 1);
    CHECK(moved.error == SessionOk);
    CHECK(moved.sendFrames.size() == 1);
    CHECK(moved.netSides.at(0) == NetSideB);
    sendFromMaster(&pipe103, moved);
    QVector<Iec103Frame> frames;
    CHECK(pump103(&iec103, &peer103, &pipe103, &frames));
    CHECK(iec103.linkState() == LinkStateUp);
    CHECK(!iec103.hasOutstanding());
    QByteArray ack;
    ack.append(static_cast<char>(0xE5));
    CHECK(iec103.feed(ack, NetSideA) == SessionUnexpected);

    ModbusTcpSession tcp(nameOf(4, 4, "Modbus TCP", "MODBUS-TCP", "TCP"));
    const CommPortLink tcpPort = netPort(502, false);
    ModbusSimPeer peerTcp(1);
    LoopbackPipe pipeTcp;
    tcp.setCommPort(tcpPort);
    tcp.setDualNet(abBinding(4, false));
    ModbusRequest holding;
    CHECK(ModbusRtuSession::bindRead(ModbusRtuSession::analogPoint(0, 501), ModbusReadHoldingRegisters, 1, 1, &holding) == SessionOk);
    QByteArray request;
    CHECK(tcp.sendRequest(holding, 0, &request) == SessionOk);
    CHECK(tcp.transmitSides().at(0) == NetSideA);
    CHECK(tcp.hasOutstanding());
    SessionTick tcpMove = tcp.notePathDown(NetSideA, 5);
    CHECK(tcpMove.error == SessionOk);
    CHECK(tcpMove.sendFrames.size() == 1);
    CHECK(tcpMove.netSides.at(0) == NetSideB);
    sendFromMaster(&pipeTcp, tcpMove);
    QByteArray bytes;
    int side = NetSideNone;
    CHECK(pipeTcp.recvForPeer(&bytes, &side));
    CHECK(side == NetSideB);
    QByteArray reply;
    CHECK(peerTcp.replyTcp(bytes, &reply) == SessionOk);
    pipeTcp.sendToMaster(reply, side);
    CHECK(pipeTcp.recvForMaster(&bytes, &side));
    CHECK(tcp.feed(bytes, NetSideA) == SessionUnexpected);
    CHECK(tcp.hasOutstanding());
    CHECK(tcp.feed(bytes, NetSideB) == SessionOk);
    ModbusMessage got;
    CHECK(tcp.takeMessage(&got));
    CHECK(got.error == SessionOk);
    CHECK(got.registers.at(0) == 100);
    CHECK(tcp.linkState() == LinkStateUp);
    CHECK(!tcp.hasOutstanding());
    CHECK(tcp.dualNet().aYxStatus() == 0);
    CHECK(tcp.dualNet().bYxStatus() == 1);

    if (g_fails == before) {
        std::printf("A/B net sim ok\n");
    }
}

}  // namespace

int main()
{
#if !defined(_MSC_VER)  /* MSVC 最低是 C++14，C++11 锁定由 g++ 检查 */
    static_assert(__cplusplus == 201103L, "sim smoke is C++11");
#endif
    test103();
    test104();
    testRtu();
    testTcp();
    testCan();
    testDualNet();
    if (g_fails != 0) {
        std::fprintf(stderr, "%d checks failed\n", g_fails);
        return 1;
    }
    std::printf("protocol sim smoke ok\n");
    return 0;
}
