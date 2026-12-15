#include "arp/protocol/cp56time.h"
#include "arp/protocol/protocol.h"

#include <QtCore/QDate>
#include <QtCore/QDateTime>
#include <QtCore/QTime>

#include <cstdio>
#include <cstring>

static int g_fails = 0;

static void fail(const char* file, int line, const char* text)
{
    std::fprintf(stderr, "FAIL %s:%d %s\n", file, line, text);
    ++g_fails;
}

#define CHECK(cond) do { if (!(cond)) fail(__FILE__, __LINE__, #cond); } while (0)

static void checkBytes(const QByteArray& got, const quint8* expected, int size, const char* what)
{
    if (got.size() != size) {
        std::fprintf(stderr, "FAIL %s size %d want %d\n", what, got.size(), size);
        ++g_fails;
        return;
    }
    for (int i = 0; i < size; ++i) {
        const quint8 byte = static_cast<quint8>(got.at(i));
        if (byte != expected[i]) {
            std::fprintf(stderr, "FAIL %s at %d got %02X want %02X\n", what, i, byte, expected[i]);
            ++g_fails;
            return;
        }
    }
}

static arp::protocol::ProtocolName nameOf(qint64 id, qint64 protocolId, const char* name, const char* realId, const char* tag)
{
    arp::protocol::ProtocolName value;
    value.protocolsId = id;
    value.protocolId = protocolId;
    value.protocolName = QString::fromLatin1(name);
    value.realProtocolId = QString::fromLatin1(realId);
    value.tagInfo = QString::fromLatin1(tag);
    return value;
}

static arp::protocol::CommPortLink serialPort()
{
    arp::protocol::CommPortLink port;
    port.PORTID = 11;
    port.PORTLOGICID = 12;
    port.IFOPENED = 1;
    port.PORTUSAGE = arp::protocol::CommPortUsageAcquisition;
    port.NODEALIAID = 21;
    port.SITEID = 3;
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

static arp::protocol::CommPortLink netPort(int portNumber, bool backup)
{
    arp::protocol::CommPortLink port;
    port.IFOPENED = 1;
    port.PORTPROTOCOLID = portNumber == 2404 ? 104 : 502;
    port.MAINSLAVE = backup ? 2 : 1;
    port.POLLINGINTV = 2000;
    port.IDLEINTV = 800;
    port.net.PARANETPORT = portNumber;
    port.net.useBackup = backup;
    port.net.PARANETADDR = QString::fromLatin1("caller-supplied");
    port.net.PARANETADDRB = QString::fromLatin1("caller-supplied");
    return port;
}

static arp::protocol::CommPortLink canPort(int mode, int speed)
{
    arp::protocol::CommPortLink port;
    port.IFOPENED = 1;
    port.PORTPROTOCOLID = 5;
    port.can.PARACANMODE = mode;
    port.can.PARACANSPEED = speed;
    return port;
}

static void shortTimeout(arp::protocol::Session* session)
{
    arp::protocol::TimeoutConfig timing;
    timing.ackTimeoutMs = 100;
    timing.retryLimit = 1;
    timing.ackDelayMs = 100000;
    timing.idleTimeoutMs = 100000;
    session->setTimeoutConfig(timing);
}

static QDateTime sampleTime()
{
    return QDateTime(QDate(2026, 11, 9), QTime(8, 4, 5, 6), Qt::UTC);
}

static void test103()
{
    const int before = g_fails;
    using namespace arp::protocol;
    Iec103Session bare(nameOf(1, 103, "IEC 60870-5-103", "IEC60870-5-103", "103"));
    QByteArray ignored;
    CHECK(bare.encodeRequestLinkStatus(0, &ignored) == SessionNotConfigured);

    Iec103Session link(bare.protocolName());
    Iec103Session peer(bare.protocolName());
    link.setCommPort(serialPort());
    peer.setCommPort(serialPort());
    link.setLinkAddress(0x0C);
    link.setCommonAddress(0x0C);
    peer.setLinkAddress(0x0C);
    peer.setCommonAddress(0x0C);
    CHECK(link.protocolName().protocolName == QString::fromLatin1("IEC 60870-5-103"));
    CHECK(link.protocolName().tagInfo == QString::fromLatin1("103"));
    CHECK(link.commPort().serial.PARAASYNBAUD == 9600);
    CHECK(link.commPort().serial.PARAASYNDATABIT == 8);
    CHECK(link.commPort().serial.PARAASYNSTOPBIT == SerialStopBitsOne);
    {
        SerialLink s = link.commPort().serial;
        s.PARAASYNSTOPBIT = SerialStopBitsOne;
        CHECK(serialLinkUsable(s));
        s.PARAASYNSTOPBIT = SerialStopBitsOneAndHalf;
        CHECK(serialLinkUsable(s));
        s.PARAASYNSTOPBIT = SerialStopBitsTwo;
        CHECK(serialLinkUsable(s));
        s.PARAASYNSTOPBIT = 3;
        CHECK(!serialLinkUsable(s));
        s.PARAASYNSTOPBIT = -1;
        CHECK(!serialLinkUsable(s));
    }
    CHECK(serialParity(link.commPort().serial) == SerialParityEven);
    CHECK(link.commPort().POLLINGINTV == 1000);
    CHECK(link.commPort().IDLEINTV == 500);
    CHECK(link.commPort().PORTPROTOCOLID == 103);

    const quint8 statusBytes[] = {0x10, 0x49, 0x0C, 0x55, 0x16};
    QByteArray status;
    CHECK(link.encodeRequestLinkStatus(0, &status) == SessionOk);
    checkBytes(status, statusBytes, 5, "103 link status");
    CHECK(link.linkState() == LinkStateOpening);
    CHECK(link.hasOutstanding());

    QByteArray statusReply;
    CHECK(peer.encodeSecondaryFixed(11, false, false, &statusReply) == SessionOk);
    CHECK(link.feed(statusReply.left(1)) == SessionNeedMore);
    CHECK(link.feed(statusReply.mid(1)) == SessionOk);
    Iec103Frame reply;
    CHECK(link.takeFrame(&reply));
    CHECK(reply.error == SessionOk);
    CHECK(reply.kind == Iec103FrameFixed);
    CHECK(reply.functionCode == 11);
    CHECK(reply.linkAddress == 0x0C);
    CHECK(!reply.prm);
    CHECK(link.linkState() == LinkStateUp);
    CHECK(!link.hasOutstanding());

    const quint8 resetBytes[] = {0x10, 0x40, 0x0C, 0x4C, 0x16};
    QByteArray reset;
    CHECK(link.encodeResetLink(10, &reset) == SessionOk);
    checkBytes(reset, resetBytes, 5, "103 reset");
    const quint8 e5[] = {0xE5};
    const QByteArray e5Frame(reinterpret_cast<const char*>(e5), 1);
    const auto confirm = [&link, &e5Frame]() {
        CHECK(link.feed(e5Frame) == SessionOk);
        Iec103Frame ackFrame;
        CHECK(link.takeFrame(&ackFrame));
        CHECK(ackFrame.kind == Iec103FrameSingle);
        CHECK(!link.hasOutstanding());
    };
    confirm();
    CHECK(link.linkState() == LinkStateUp);

    // 复位后第一个 FCV=1 的帧 FCB 为 1（IEC 60870-5-2 5.1.2），之后交替。
    const quint8 class1Bytes[] = {0x10, 0x7A, 0x0C, 0x86, 0x16};
    QByteArray class1;
    CHECK(link.encodeClassPoll(1, 20, &class1) == SessionOk);
    checkBytes(class1, class1Bytes, 5, "103 class 1");
    confirm();

    const quint8 class2Bytes[] = {0x10, 0x5B, 0x0C, 0x67, 0x16};
    QByteArray class2;
    CHECK(link.encodeClassPoll(2, 30, &class2) == SessionOk);
    checkBytes(class2, class2Bytes, 5, "103 class 2");
    confirm();
    CHECK(link.encodeClassPoll(3, 40, &ignored) == SessionRejected);

    QByteArray gi;
    CHECK(link.encodeGeneralInterrogation(5, 50, &gi) == SessionOk);
    CHECK(gi.size() > 8);
    CHECK(static_cast<quint8>(gi.at(0)) == 0x68);
    CHECK(static_cast<quint8>(gi.at(3)) == 0x68);
    CHECK(static_cast<quint8>(gi.at(gi.size() - 1)) == 0x16);
    CHECK(peer.feed(gi) == SessionOk);
    Iec103Frame giFrame;
    CHECK(peer.takeFrame(&giFrame));
    CHECK(giFrame.error == SessionOk);
    CHECK(giFrame.typeId == Iec103GeneralInterrogation);
    CHECK(giFrame.fun == 255);
    CHECK(giFrame.inf == 0);
    CHECK(giFrame.scn == 5);
    CHECK(giFrame.cot == 9);
    confirm();

    QByteArray timed;
    CHECK(link.encodeTimeSync(sampleTime(), 60, &timed) == SessionOk);
    CHECK(peer.feed(timed) == SessionOk);
    Iec103Frame timeFrame;
    CHECK(peer.takeFrame(&timeFrame));
    CHECK(timeFrame.typeId == Iec103TimeSync);
    CHECK(timeFrame.hasCp56);
    CHECK(timeFrame.absoluteTime == sampleTime());
    confirm();

    QByteArray command;
    CHECK(link.encodeGeneralCommand(256, 1, 2, 5, 70, &command) == SessionRejected);
    CHECK(link.encodeGeneralCommand(11, 22, 2, 5, 70, &command) == SessionOk);
    CHECK(peer.feed(command) == SessionOk);
    Iec103Frame commandFrame;
    CHECK(peer.takeFrame(&commandFrame));
    CHECK(commandFrame.typeId == Iec103GeneralCommand);
    CHECK(commandFrame.role == RoleCommand);
    CHECK(commandFrame.fun == 11);
    CHECK(commandFrame.inf == 22);
    CHECK(commandFrame.dpi == 2);
    CHECK(commandFrame.sinOrRii == 5);
    CHECK(commandFrame.cot == 20);
    confirm();

    QByteArray digital;
    CHECK(peer.encodeDigitalStatus(160, 1, 2, sampleTime(), 4, 1, &digital) == SessionOk);
    CHECK(link.feed(digital) == SessionOk);
    Iec103Frame digitalFrame;
    CHECK(link.takeFrame(&digitalFrame));
    CHECK(digitalFrame.role == RoleDigital);
    CHECK(digitalFrame.fun == 160);
    CHECK(digitalFrame.inf == 1);
    CHECK(digitalFrame.dpi == 2);
    CHECK(digitalFrame.hasCp32);
    CHECK(digitalFrame.hour == 8);
    CHECK(digitalFrame.minute == 4);
    CHECK(digitalFrame.millisecond == 5006);
    CHECK(digitalFrame.sinOrRii == 4);

    QByteArray protection;
    CHECK(peer.encodeProtectionEvent(178, 19, 2, 30, 9, sampleTime(), 6, 1, &protection) == SessionOk);
    CHECK(link.feed(protection) == SessionOk);
    Iec103Frame protectionFrame;
    CHECK(link.takeFrame(&protectionFrame));
    CHECK(protectionFrame.role == RoleProtection);
    CHECK(protectionFrame.fun == 178);
    CHECK(protectionFrame.inf == 19);
    CHECK(protectionFrame.relativeTime == 30);
    CHECK(protectionFrame.faultNumber == 9);

    QByteArray analog;
    CHECK(peer.encodeAnalog(160, 8, 1234, false, 2, &analog) == SessionOk);
    CHECK(link.feed(analog) == SessionOk);
    Iec103Frame analogFrame;
    CHECK(link.takeFrame(&analogFrame));
    CHECK(analogFrame.role == RoleAnalog);
    CHECK(analogFrame.fun == 160);
    CHECK(analogFrame.inf == 8);
    CHECK(analogFrame.measurandValid);
    CHECK(analogFrame.measurand == 1234);
    CHECK(!analogFrame.measurandOverflow);
    CHECK(!analogFrame.measurandError);

    QByteArray measurandI;
    CHECK(peer.encodeMeasurandI(160, 9, 50, false, 2, &measurandI) == SessionOk);
    CHECK(link.feed(measurandI) == SessionOk);
    Iec103Frame measurandIFrame;
    CHECK(link.takeFrame(&measurandIFrame));
    CHECK(measurandIFrame.typeId == Iec103MeasurandI);
    CHECK(measurandIFrame.role == RoleAnalog);
    CHECK(measurandIFrame.fun == 160);
    CHECK(measurandIFrame.inf == 9);
    CHECK(measurandIFrame.measurand == 50);

    QByteArray measurandRel;
    CHECK(peer.encodeMeasurandRelative(160, 10, 80, 12, 3, sampleTime(), 2, &measurandRel) == SessionOk);
    CHECK(link.feed(measurandRel) == SessionOk);
    Iec103Frame measurandRelFrame;
    CHECK(link.takeFrame(&measurandRelFrame));
    CHECK(measurandRelFrame.typeId == Iec103MeasurandRelative);
    CHECK(measurandRelFrame.measurand == 80);
    CHECK(measurandRelFrame.relativeTime == 12);
    CHECK(measurandRelFrame.faultNumber == 3);
    CHECK(measurandRelFrame.hasCp32);

    QByteArray badFc;
    CHECK(peer.encodeSecondaryFixed(2, false, false, &badFc) == SessionRejected);
    CHECK(peer.encodeSecondaryFixed(Iec103SecAck, false, false, &badFc) == SessionOk);

    QByteArray end;
    CHECK(peer.encodeInterrogationEnd(5, 10, &end) == SessionOk);
    CHECK(link.feed(end) == SessionOk);
    Iec103Frame endFrame;
    CHECK(link.takeFrame(&endFrame));
    CHECK(endFrame.typeId == Iec103InterrogationEnd);
    CHECK(endFrame.scn == 5);
    CHECK(endFrame.cot == 10);

    Iec103Session again(bare.protocolName());
    again.setCommPort(serialPort());
    again.setLinkAddress(0x0C);
    again.setCommonAddress(0x0C);
    shortTimeout(&again);
    QByteArray polled;
    CHECK(again.encodeClassPoll(1, 0, &polled) == SessionOk);
    SessionTick quiet = again.onTick(50);
    CHECK(quiet.sendFrames.isEmpty());
    CHECK(again.linkState() == LinkStateOpening);
    SessionTick resent = again.onTick(100);
    CHECK(resent.sendFrames.size() == 1);
    CHECK(resent.sendFrames.at(0) == polled);
    SessionTick gaveUp = again.onTick(200);
    CHECK(gaveUp.error == SessionRetryExceeded);
    CHECK(gaveUp.linkState == LinkStateTimeout);
    CHECK(!again.hasOutstanding());

    if (g_fails == before) {
        std::printf("IEC 60870-5-103 ok\n");
    }
}

static arp::protocol::Iec104Apdu takeOne(arp::protocol::Iec104Session* session, const QByteArray& frame, qint64 nowMs)
{
    arp::protocol::Iec104Apdu apdu;
    CHECK(session->feed(frame, nowMs) == arp::protocol::SessionOk);
    CHECK(session->takeApdu(&apdu));
    return apdu;
}

static void test104()
{
    const int before = g_fails;
    using namespace arp::protocol;
    Iec104Session master(nameOf(2, 104, "IEC 60870-5-104", "IEC60870-5-104", "104"));
    Iec104Session slave(master.protocolName());
    const CommPortLink port = netPort(2404, false);
    master.setCommPort(port);
    slave.setCommPort(port);
    master.setCommonAddress(7);
    slave.setCommonAddress(7);
    CHECK(std::strcmp(master.commPort().net.activeColumn(), "PARANETADDR") == 0);
    CHECK(std::strcmp(master.commPort().net.portColumn(), "PARANETPORT") == 0);
    CHECK(std::strcmp(master.commPort().net.mainSlaveColumn(), "MAINSLAVE") == 0);
    CHECK(master.commPort().net.PARANETPORT == 2404);
    CHECK(master.commPort().MAINSLAVE == 1);
    CHECK(master.protocolName().realProtocolId == QString::fromLatin1("IEC60870-5-104"));

    const quint8 startBytes[] = {0x68, 0x04, 0x07, 0x00, 0x00, 0x00};
    QByteArray start;
    CHECK(master.encodeStartDt(0, &start) == SessionOk);
    checkBytes(start, startBytes, 6, "104 STARTDT");
    CHECK(master.linkState() == LinkStateOpening);
    const quint8 startCon[] = {0x68, 0x04, 0x0B, 0x00, 0x00, 0x00};
    CHECK(master.feed(QByteArray(reinterpret_cast<const char*>(startCon), 4), 0) == SessionNeedMore);
    CHECK(master.feed(QByteArray(reinterpret_cast<const char*>(startCon) + 4, 2), 0) == SessionOk);
    Iec104Apdu started;
    CHECK(master.takeApdu(&started));
    CHECK(started.format == Iec104FormatU);
    CHECK(started.uControl == Iec104StartDtCon);
    CHECK(master.linkState() == LinkStateUp);
    CHECK(!master.hasOutstanding());

    QByteArray slaveStart;
    CHECK(slave.encodeStartDtCon(0, &slaveStart) == SessionOk);
    CHECK(slave.linkState() == LinkStateUp);

    const quint8 singleBytes[] = {
        0x68, 0x0E, 0x00, 0x00, 0x00, 0x00,
        0x01, 0x01, 0x03, 0x00, 0x07, 0x00, 0xE9, 0x03, 0x00, 0x01
    };
    QByteArray single;
    CHECK(master.encodeSinglePoint(1001, makeSiq(true, false), 3, 0, &single) == SessionOk);
    checkBytes(single, singleBytes, 16, "104 single point");
    CHECK(master.encodeSinglePoint(0x1000000u, 1, 3, 0, &single) == SessionRejected);

    QByteArray dual;
    CHECK(master.encodeDoublePoint(1002, makeDiq(2, false), 3, 1, &dual) == SessionOk);
    QByteArray normalized;
    CHECK(master.encodeNormalized(1003, 1000, makeQds(false, false), 3, 2, &normalized) == SessionOk);
    QByteArray scaled;
    CHECK(master.encodeScaled(1004, -25, makeQds(false, false), 20, 3, &scaled) == SessionOk);
    QByteArray floating;
    CHECK(master.encodeShortFloat(1005, 1.0f, makeQds(false, false), 3, 4, &floating) == SessionOk);
    QByteArray timed;
    CHECK(master.encodeSinglePointTime(1006, makeSiq(true, false), sampleTime(), 3, 5, &timed) == SessionOk);
    QByteArray singleCommand;
    CHECK(master.encodeSingleCommand(2002, makeSco(true, false), 6, 6, &singleCommand) == SessionOk);
    QByteArray doubleCommand;
    CHECK(master.encodeDoubleCommand(2003, makeDco(2, true), 6, 7, &doubleCommand) == SessionOk);
    QByteArray gi;
    CHECK(master.encodeGeneralInterrogation(20, 6, 8, &gi) == SessionOk);
    QByteArray clock;
    CHECK(master.encodeTimeSync(sampleTime(), 6, 9, &clock) == SessionOk);
    CHECK(master.sendSequence() == 10);

    Iec104Apdu parsed = takeOne(&slave, single, 10);
    CHECK(parsed.error == SessionOk);
    CHECK(parsed.format == Iec104FormatI);
    CHECK(parsed.sendSeq == 0);
    CHECK(parsed.typeId == M_SP_NA_1);
    CHECK(parsed.role == RoleDigital);
    CHECK(parsed.pointId == 1001);
    CHECK(parsed.infoByte == 1);
    CHECK(parsed.commonAddress == 7);
    CHECK(parsed.cot == 3);

    parsed = takeOne(&slave, dual, 11);
    CHECK(parsed.typeId == M_DP_NA_1);
    CHECK(parsed.pointId == 1002);
    CHECK(parsed.infoByte == 2);
    CHECK(parsed.role == RoleDigital);

    parsed = takeOne(&slave, normalized, 12);
    CHECK(parsed.typeId == M_ME_NA_1);
    CHECK(parsed.role == RoleAnalog);
    CHECK(parsed.pointId == 1003);
    CHECK(parsed.hasInteger);
    CHECK(parsed.integerValue == 1000);

    parsed = takeOne(&slave, scaled, 13);
    CHECK(parsed.typeId == M_ME_NB_1);
    CHECK(parsed.integerValue == -25);
    CHECK(parsed.cot == 20);

    parsed = takeOne(&slave, floating, 14);
    CHECK(parsed.typeId == M_ME_NC_1);
    CHECK(parsed.hasReal);
    CHECK(parsed.realValue == 1.0f);
    CHECK(parsed.pointId == 1005);

    parsed = takeOne(&slave, timed, 15);
    CHECK(parsed.typeId == M_SP_TB_1);
    CHECK(parsed.hasTime);
    CHECK(parsed.absoluteTime == sampleTime());
    CHECK(parsed.pointId == 1006);

    parsed = takeOne(&slave, singleCommand, 16);
    CHECK(parsed.typeId == C_SC_NA_1);
    CHECK(parsed.role == RoleCommand);
    CHECK(parsed.pointId == 2002);
    CHECK(parsed.infoByte == makeSco(true, false));

    parsed = takeOne(&slave, doubleCommand, 17);
    CHECK(parsed.typeId == C_DC_NA_1);
    CHECK(parsed.infoByte == makeDco(2, true));
    CHECK(parsed.pointId == 2003);

    parsed = takeOne(&slave, gi, 18);
    CHECK(parsed.typeId == C_IC_NA_1);
    CHECK(parsed.pointId == 0);
    CHECK(parsed.infoByte == 20);
    CHECK(parsed.cot == 6);
    CHECK(parsed.role == RoleNone);

    parsed = takeOne(&slave, clock, 19);
    CHECK(parsed.typeId == C_CS_NA_1);
    CHECK(parsed.hasTime);
    CHECK(parsed.absoluteTime == sampleTime());
    CHECK(slave.receiveSequence() == 10);

    Iec104Session more(master.protocolName());
    Iec104Session morePeer(master.protocolName());
    more.setCommPort(port);
    morePeer.setCommPort(port);
    more.setCommonAddress(7);
    morePeer.setCommonAddress(7);
    CHECK(more.setWindow(12, 8) == SessionOk);
    QByteArray moreStart;
    CHECK(more.encodeStartDt(0, &moreStart) == SessionOk);
    CHECK(more.feed(QByteArray(reinterpret_cast<const char*>(startCon), 6), 0) == SessionOk);
    CHECK(morePeer.encodeStartDtCon(0, &moreStart) == SessionOk);

    QByteArray total;
    CHECK(more.encodeIntegratedTotal(3001, 123456, 0x05, 3, 20, &total) == SessionOk);
    QByteArray step;
    CHECK(more.encodeRegulatingStep(2004, 0x81, 6, 21, &step) == SessionOk);
    QByteArray setNorm;
    CHECK(more.encodeNormalizedSetpoint(4001, 250, 0, 6, 22, &setNorm) == SessionOk);
    QByteArray setScaled;
    CHECK(more.encodeScaledSetpoint(4002, -8, 0x80, 6, 23, &setScaled) == SessionOk);
    QByteArray setFloat;
    CHECK(more.encodeShortFloatSetpoint(4003, 2.5f, 0, 6, 24, &setFloat) == SessionOk);
    QByteArray counterGi;
    CHECK(more.encodeCounterInterrogation(5, 6, 25, &counterGi) == SessionOk);

    parsed = takeOne(&morePeer, total, 30);
    CHECK(parsed.typeId == M_IT_NA_1);
    CHECK(parsed.role == RolePower);
    CHECK(parsed.pointId == 3001);
    CHECK(parsed.hasCounter);
    CHECK(parsed.counterValue == 123456);
    CHECK(parsed.infoByte == 0x05);

    parsed = takeOne(&morePeer, step, 31);
    CHECK(parsed.typeId == C_RC_NA_1);
    CHECK(parsed.role == RoleCommand);
    CHECK(parsed.pointId == 2004);
    CHECK(parsed.infoByte == 0x81);

    parsed = takeOne(&morePeer, setNorm, 32);
    CHECK(parsed.typeId == C_SE_NA_1);
    CHECK(parsed.role == RoleSetpoint);
    CHECK(parsed.pointId == 4001);
    CHECK(parsed.hasInteger);
    CHECK(parsed.integerValue == 250);

    parsed = takeOne(&morePeer, setScaled, 33);
    CHECK(parsed.typeId == C_SE_NB_1);
    CHECK(parsed.integerValue == -8);
    CHECK(parsed.infoByte == 0x80);

    parsed = takeOne(&morePeer, setFloat, 34);
    CHECK(parsed.typeId == C_SE_NC_1);
    CHECK(parsed.hasReal);
    CHECK(parsed.realValue == 2.5f);
    CHECK(parsed.pointId == 4003);

    parsed = takeOne(&morePeer, counterGi, 35);
    CHECK(parsed.typeId == C_CI_NA_1);
    CHECK(parsed.role == RolePower);
    CHECK(parsed.infoByte == 5);
    CHECK(parsed.pointId == 0);

    Iec104Session ackMaster(master.protocolName());
    ackMaster.setCommPort(port);
    ackMaster.setCommonAddress(7);
    TimeoutConfig slow;
    slow.ackTimeoutMs = 100000;
    slow.retryLimit = 1;
    slow.ackDelayMs = 200;
    slow.idleTimeoutMs = 100000;
    ackMaster.setTimeoutConfig(slow);
    QByteArray ackStart;
    CHECK(ackMaster.encodeStartDt(0, &ackStart) == SessionOk);
    CHECK(ackMaster.feed(QByteArray(reinterpret_cast<const char*>(startCon), 6), 0) == SessionOk);
    Iec104Session ackSlave(master.protocolName());
    ackSlave.setCommPort(port);
    ackSlave.setCommonAddress(7);
    ackSlave.setTimeoutConfig(slow);
    CHECK(ackSlave.encodeStartDtCon(0, &ackStart) == SessionOk);
    QByteArray reported;
    CHECK(ackSlave.encodeSinglePoint(42, 1, 3, 10, &reported) == SessionOk);
    CHECK(ackMaster.feed(reported, 10) == SessionOk);
    SessionTick beforeT2 = ackMaster.onTick(209);
    CHECK(beforeT2.sendFrames.isEmpty());
    SessionTick atT2 = ackMaster.onTick(210);
    const quint8 sBytes[] = {0x68, 0x04, 0x01, 0x00, 0x02, 0x00};
    CHECK(atT2.sendFrames.size() == 1);
    checkBytes(atT2.sendFrames.at(0), sBytes, 6, "104 S");
    CHECK(!ackMaster.hasOutstanding());

    Iec104Session window(master.protocolName());
    window.setCommPort(port);
    window.setCommonAddress(7);
    window.setTimeoutConfig(slow);
    CHECK(window.setWindow(12, 1) == SessionOk);
    CHECK(window.encodeStartDt(0, &ackStart) == SessionOk);
    CHECK(window.feed(QByteArray(reinterpret_cast<const char*>(startCon), 6), 0) == SessionOk);
    CHECK(window.feed(reported, 10) == SessionOk);
    const QVector<QByteArray> supervised = window.pullOutgoing();
    CHECK(supervised.size() == 1);
    checkBytes(supervised.at(0), sBytes, 6, "104 S by w");

    Iec104Session starter(master.protocolName());
    starter.setCommPort(port);
    shortTimeout(&starter);
    QByteArray firstStart;
    CHECK(starter.encodeStartDt(0, &firstStart) == SessionOk);
    // IEC 60870-5-104 第 5.2 节：U 帧激活在 t1 内没有确认就关闭连接，不重发。
    SessionTick startWait = starter.onTick(99);
    CHECK(startWait.sendFrames.isEmpty());
    CHECK(startWait.linkState == LinkStateOpening);
    SessionTick startFail = starter.onTick(100);
    CHECK(startFail.sendFrames.isEmpty());
    CHECK(startFail.error == SessionRetryExceeded);
    CHECK(startFail.linkState == LinkStateTimeout);

    Iec104Session sender(master.protocolName());
    sender.setCommPort(port);
    sender.setCommonAddress(7);
    shortTimeout(&sender);
    CHECK(sender.encodeStartDt(0, &firstStart) == SessionOk);
    CHECK(sender.feed(QByteArray(reinterpret_cast<const char*>(startCon), 6), 0) == SessionOk);
    QByteArray once;
    CHECK(sender.encodeSinglePoint(7, 1, 3, 0, &once) == SessionOk);
    CHECK(sender.setWindow(1, 8) == SessionOk);
    QByteArray blocked;
    CHECK(sender.encodeSinglePoint(8, 1, 3, 0, &blocked) == SessionBusy);
    // I 帧在 t1 内没有确认同样关闭连接：用同一 N(S) 重发，对端会判序号错。
    SessionTick iWait = sender.onTick(99);
    CHECK(iWait.sendFrames.isEmpty());
    CHECK(iWait.error == SessionOk);
    SessionTick iFail = sender.onTick(100);
    CHECK(iFail.sendFrames.isEmpty());
    CHECK(iFail.error == SessionRetryExceeded);
    CHECK(iFail.linkState == LinkStateTimeout);
    CHECK(!sender.hasOutstanding());

    Iec104Session idle(master.protocolName());
    idle.setCommPort(port);
    TimeoutConfig keepalive;
    keepalive.ackTimeoutMs = 10000;
    keepalive.retryLimit = 1;
    keepalive.ackDelayMs = 10000;
    keepalive.idleTimeoutMs = 500;
    idle.setTimeoutConfig(keepalive);
    CHECK(idle.encodeStartDt(0, &firstStart) == SessionOk);
    CHECK(idle.feed(QByteArray(reinterpret_cast<const char*>(startCon), 6), 0) == SessionOk);
    CHECK(idle.onTick(499).sendFrames.isEmpty());
    SessionTick tested = idle.onTick(500);
    const quint8 testAct[] = {0x68, 0x04, 0x43, 0x00, 0x00, 0x00};
    CHECK(tested.sendFrames.size() == 1);
    checkBytes(tested.sendFrames.at(0), testAct, 6, "104 TESTFR");
    const quint8 testCon[] = {0x68, 0x04, 0x83, 0x00, 0x00, 0x00};
    CHECK(idle.feed(QByteArray(reinterpret_cast<const char*>(testCon), 6), 600) == SessionOk);
    CHECK(idle.linkState() == LinkStateUp);
    CHECK(!idle.hasOutstanding());
    CHECK(idle.feed(QByteArray(reinterpret_cast<const char*>(testAct), 6), 700) == SessionOk);
    const QVector<QByteArray> autoCon = idle.pullOutgoing();
    CHECK(autoCon.size() == 1);
    checkBytes(autoCon.at(0), testCon, 6, "104 TESTFR con");

    Iec104Session stopping(master.protocolName());
    stopping.setCommPort(port);
    stopping.setCommonAddress(7);
    stopping.setTimeoutConfig(slow);
    CHECK(stopping.encodeStartDt(0, &firstStart) == SessionOk);
    CHECK(stopping.feed(QByteArray(reinterpret_cast<const char*>(startCon), 6), 0) == SessionOk);
    QByteArray stop;
    CHECK(stopping.encodeStopDt(10, &stop) == SessionOk);
    CHECK(stopping.linkState() == LinkStateUp);
    const quint8 stopCon[] = {0x68, 0x04, 0x23, 0x00, 0x00, 0x00};
    CHECK(stopping.feed(QByteArray(reinterpret_cast<const char*>(stopCon), 6), 20) == SessionOk);
    CHECK(stopping.linkState() == LinkStateStopped);
    CHECK(stopping.encodeSinglePoint(1, 1, 3, 30, &once) == SessionRejected);

    if (g_fails == before) {
        std::printf("IEC 60870-5-104 ok\n");
    }
}

static void testRtu()
{
    const int before = g_fails;
    using namespace arp::protocol;
    ModbusRtuSession session(nameOf(3, 3, "Modbus RTU", "MODBUS-RTU", "RTU"));
    CommPortLink port = serialPort();
    port.PORTPROTOCOLID = 3;
    session.setCommPort(port);
    CHECK(session.protocolName().protocolName == QString::fromLatin1("Modbus RTU"));
    CHECK(session.commPort().serial.PARAASYNBAUD == 9600);

    ModbusPoint analog = ModbusRtuSession::analogPoint(0, 501);
    ModbusRequest holding;
    CHECK(ModbusRtuSession::bindRead(analog, ModbusReadHoldingRegisters, 1, 10, &holding) == SessionOk);
    QByteArray known;
    CHECK(ModbusRtuSession::encodeRequest(holding, &known) == SessionOk);
    const quint8 knownBytes[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x0A, 0xC5, 0xCD};
    checkBytes(known, knownBytes, 8, "modbus rtu fc03");

    ModbusPoint digital = ModbusRtuSession::digitalPoint(19, 601);
    CHECK(ModbusRtuSession::bindRead(digital, ModbusReadHoldingRegisters, 1, 1, &holding) == SessionRejected);
    ModbusRequest coils;
    CHECK(ModbusRtuSession::bindRead(digital, ModbusReadCoils, 1, 1, &coils) == SessionOk);
    CHECK(coils.channel == 19);
    CHECK(coils.signalId == 601);
    QByteArray coilReq;
    CHECK(session.sendRequest(coils, 0, &coilReq) == SessionOk);
    CHECK(session.linkState() == LinkStateOpening);
    ModbusMessage coilResp;
    coilResp.slaveAddress = 1;
    coilResp.function = ModbusReadCoils;
    coilResp.quantity = 1;
    coilResp.coils.append(1);
    coilResp.isResponse = true;
    QByteArray coilReply;
    CHECK(ModbusRtuSession::encodeResponse(coilResp, &coilReply) == SessionOk);
    CHECK(session.feed(coilReply) == SessionOk);
    ModbusMessage got;
    CHECK(session.takeMessage(&got));
    CHECK(got.error == SessionOk);
    CHECK(got.role == RoleDigital);
    CHECK(got.signalId == 601);
    CHECK(got.channel == 19);
    CHECK(got.coils.size() == 1);
    CHECK(got.coils.at(0) == 1);
    CHECK(session.linkState() == LinkStateUp);
    CHECK(!session.hasOutstanding());

    ModbusPoint discrete = ModbusRtuSession::digitalPoint(19, 602);
    ModbusRequest discreteReq;
    CHECK(ModbusRtuSession::bindRead(discrete, ModbusReadDiscreteInputs, 1, 1, &discreteReq) == SessionOk);
    QByteArray discreteFrame;
    CHECK(ModbusRtuSession::encodeRequest(discreteReq, &discreteFrame) == SessionOk);
    ModbusMessage discreteDecoded;
    CHECK(ModbusRtuSession::decodeFrame(discreteFrame, false, -1, &discreteDecoded) == SessionOk);
    CHECK(discreteDecoded.function == ModbusReadDiscreteInputs);
    CHECK(discreteDecoded.channel == 19);

    ModbusPoint power = ModbusRtuSession::powerPoint(4, 701);
    ModbusRequest inputReq;
    CHECK(ModbusRtuSession::bindRead(power, ModbusReadInputRegisters, 1, 1, &inputReq) == SessionOk);
    QByteArray inputFrame;
    CHECK(session.sendRequest(inputReq, 10, &inputFrame) == SessionOk);
    ModbusMessage inputResp;
    inputResp.slaveAddress = 1;
    inputResp.function = ModbusReadInputRegisters;
    inputResp.quantity = 1;
    inputResp.registers.append(0x1234);
    inputResp.isResponse = true;
    QByteArray inputReply;
    CHECK(ModbusRtuSession::encodeResponse(inputResp, &inputReply) == SessionOk);
    CHECK(session.feed(inputReply) == SessionOk);
    CHECK(session.takeMessage(&got));
    CHECK(got.role == RolePower);
    CHECK(got.registers.size() == 1);
    CHECK(got.registers.at(0) == 0x1234);
    CHECK(got.signalId == 701);

    ModbusPoint control = ModbusRtuSession::controlPoint(10, 3, 801);
    QVector<quint8> on;
    on.append(1);
    ModbusRequest coilWrite;
    CHECK(ModbusRtuSession::bindWriteCoils(control, ModbusWriteSingleCoil, 1, on, &coilWrite) == SessionOk);
    CHECK(coilWrite.channelType == 3);
    QByteArray coilWriteFrame;
    CHECK(ModbusRtuSession::encodeRequest(coilWrite, &coilWriteFrame) == SessionOk);
    ModbusMessage coilWriteDecoded;
    CHECK(ModbusRtuSession::decodeFrame(coilWriteFrame, false, -1, &coilWriteDecoded) == SessionOk);
    CHECK(coilWriteDecoded.function == ModbusWriteSingleCoil);
    CHECK(coilWriteDecoded.channel == 10);
    CHECK(coilWriteDecoded.coils.at(0) == 1);

    ModbusPoint setpoint = ModbusRtuSession::setpointPoint(12, 4, 901);
    QVector<quint16> oneReg;
    oneReg.append(0x0003);
    ModbusRequest regWrite;
    CHECK(ModbusRtuSession::bindWriteRegisters(setpoint, ModbusWriteSingleRegister, 1, oneReg, &regWrite) == SessionOk);
    QByteArray regWriteFrame;
    CHECK(ModbusRtuSession::encodeRequest(regWrite, &regWriteFrame) == SessionOk);
    ModbusMessage regDecoded;
    CHECK(ModbusRtuSession::decodeFrame(regWriteFrame, false, -1, &regDecoded) == SessionOk);
    CHECK(regDecoded.function == ModbusWriteSingleRegister);
    CHECK(regDecoded.registers.at(0) == 0x0003);

    QVector<quint8> several;
    several.append(1);
    several.append(0);
    several.append(1);
    ModbusPoint multiControl = ModbusRtuSession::controlPoint(20, 3, 802);
    ModbusRequest multiCoil;
    CHECK(ModbusRtuSession::bindWriteCoils(multiControl, ModbusWriteMultipleCoils, 1, several, &multiCoil) == SessionOk);
    QByteArray multiCoilFrame;
    CHECK(ModbusRtuSession::encodeRequest(multiCoil, &multiCoilFrame) == SessionOk);
    ModbusMessage multiCoilDecoded;
    CHECK(ModbusRtuSession::decodeFrame(multiCoilFrame, false, -1, &multiCoilDecoded) == SessionOk);
    CHECK(multiCoilDecoded.quantity == 3);
    CHECK(multiCoilDecoded.coils.at(0) == 1);
    CHECK(multiCoilDecoded.coils.at(1) == 0);
    CHECK(multiCoilDecoded.coils.at(2) == 1);
    ModbusMessage multiCoilResp;
    multiCoilResp.slaveAddress = 1;
    multiCoilResp.function = ModbusWriteMultipleCoils;
    multiCoilResp.channel = 20;
    multiCoilResp.quantity = 3;
    multiCoilResp.isResponse = true;
    QByteArray multiCoilReply;
    CHECK(ModbusRtuSession::encodeResponse(multiCoilResp, &multiCoilReply) == SessionOk);
    CHECK(session.sendRequest(multiCoil, 20, &multiCoilFrame) == SessionOk);
    CHECK(session.feed(multiCoilReply) == SessionOk);
    CHECK(session.takeMessage(&got));
    CHECK(got.function == ModbusWriteMultipleCoils);
    CHECK(got.channel == 20);
    CHECK(got.quantity == 3);
    CHECK(got.signalId == 802);

    QVector<quint16> twoRegs;
    twoRegs.append(0x1111);
    twoRegs.append(0x2222);
    ModbusPoint multiSet = ModbusRtuSession::setpointPoint(30, 4, 902);
    ModbusRequest multiReg;
    CHECK(ModbusRtuSession::bindWriteRegisters(multiSet, ModbusWriteMultipleRegisters, 1, twoRegs, &multiReg) == SessionOk);
    QByteArray multiRegFrame;
    CHECK(ModbusRtuSession::encodeRequest(multiReg, &multiRegFrame) == SessionOk);
    ModbusMessage multiRegDecoded;
    CHECK(ModbusRtuSession::decodeFrame(multiRegFrame, false, -1, &multiRegDecoded) == SessionOk);
    CHECK(multiRegDecoded.registers.at(0) == 0x1111);
    CHECK(multiRegDecoded.registers.at(1) == 0x2222);

    ModbusMessage exception;
    exception.slaveAddress = 1;
    exception.function = ModbusReadHoldingRegisters;
    exception.exception = true;
    exception.exceptionCode = 2;
    exception.isResponse = true;
    ModbusRequest readOne;
    CHECK(ModbusRtuSession::bindRead(ModbusRtuSession::analogPoint(8, 503), ModbusReadHoldingRegisters, 1, 1, &readOne) == SessionOk);
    QByteArray readFrame;
    CHECK(session.sendRequest(readOne, 30, &readFrame) == SessionOk);
    QByteArray exceptionFrame;
    CHECK(ModbusRtuSession::encodeResponse(exception, &exceptionFrame) == SessionOk);
    CHECK(session.feed(exceptionFrame) == SessionOk);
    CHECK(session.takeMessage(&got));
    CHECK(got.exception);
    CHECK(got.exceptionCode == 2);
    CHECK(got.function == ModbusReadHoldingRegisters);
    CHECK(got.signalId == 503);
    CHECK(session.linkState() == LinkStateUp);

    ModbusRequest broadcast;
    CHECK(ModbusRtuSession::bindWriteCoils(control, ModbusWriteSingleCoil, 0, on, &broadcast) == SessionOk);
    QByteArray broadcastFrame;
    CHECK(session.sendRequest(broadcast, 40, &broadcastFrame) == SessionOk);
    CHECK(!session.hasOutstanding());

    ModbusRtuSession timing(session.protocolName());
    timing.setCommPort(port);
    shortTimeout(&timing);
    QByteArray waiting;
    CHECK(timing.sendRequest(coils, 0, &waiting) == SessionOk);
    CHECK(timing.onTick(50).sendFrames.isEmpty());
    SessionTick resent = timing.onTick(100);
    CHECK(resent.sendFrames.size() == 1);
    CHECK(resent.sendFrames.at(0) == waiting);
    SessionTick gaveUp = timing.onTick(200);
    CHECK(gaveUp.error == SessionRetryExceeded);
    CHECK(gaveUp.linkState == LinkStateTimeout);

    port.serial.PARAASYNBAUD = 0;
    timing.setCommPort(port);
    CHECK(timing.sendRequest(coils, 0, &waiting) == SessionNotConfigured);

    if (g_fails == before) {
        std::printf("Modbus RTU ok\n");
    }
}

static void testTcp()
{
    const int before = g_fails;
    using namespace arp::protocol;
    ModbusTcpSession session(nameOf(4, 4, "Modbus TCP", "MODBUS-TCP", "TCP"));
    CommPortLink port = netPort(502, false);
    session.setCommPort(port);
    CHECK(std::strcmp(session.commPort().net.activeColumn(), "PARANETADDR") == 0);
    port.net.useBackup = true;
    session.setCommPort(port);
    CHECK(std::strcmp(session.commPort().net.activeColumn(), "PARANETADDRB") == 0);
    CHECK(session.commPort().net.PARANETPORT == 502);
    CHECK(session.commPort().MAINSLAVE == 1);
    CHECK(session.protocolName().tagInfo == QString::fromLatin1("TCP"));

    ModbusRequest holding;
    CHECK(ModbusRtuSession::bindRead(ModbusRtuSession::analogPoint(0, 501), ModbusReadHoldingRegisters, 1, 10, &holding) == SessionOk);
    QByteArray known;
    CHECK(session.sendRequest(holding, 0, &known) == SessionOk);
    const quint8 knownBytes[] = {0x00, 0x01, 0x00, 0x00, 0x00, 0x06, 0x01, 0x03, 0x00, 0x00, 0x00, 0x0A};
    checkBytes(known, knownBytes, 12, "modbus tcp fc03");
    CHECK(session.hasOutstanding());

    ModbusMessage mismatch;
    mismatch.slaveAddress = 1;
    mismatch.function = ModbusReadHoldingRegisters;
    mismatch.quantity = 10;
    for (int i = 0; i < 10; ++i) {
        mismatch.registers.append(0);
    }
    mismatch.isResponse = true;
    QByteArray wrong;
    CHECK(ModbusTcpSession::encodeResponse(mismatch, 2, &wrong) == SessionOk);
    CHECK(session.feed(wrong) == SessionOk);
    ModbusMessage got;
    CHECK(session.takeMessage(&got));
    CHECK(got.error == SessionTransactionMismatch);
    CHECK(session.hasOutstanding());

    QByteArray right;
    CHECK(ModbusTcpSession::encodeResponse(mismatch, 1, &right) == SessionOk);
    CHECK(session.feed(right) == SessionOk);
    CHECK(session.takeMessage(&got));
    CHECK(got.error == SessionOk);
    CHECK(got.transactionId == 1);
    CHECK(got.protocolId == 0);
    CHECK(got.role == RoleAnalog);
    CHECK(got.signalId == 501);
    CHECK(got.registers.size() == 10);
    CHECK(session.linkState() == LinkStateUp);
    CHECK(!session.hasOutstanding());

    QByteArray second;
    ModbusRequest next;
    CHECK(ModbusRtuSession::bindRead(ModbusRtuSession::digitalPoint(19, 601), ModbusReadCoils, 1, 1, &next) == SessionOk);
    CHECK(session.sendRequest(next, 50, &second) == SessionOk);
    CHECK(static_cast<quint8>(second.at(0)) == 0x00);
    CHECK(static_cast<quint8>(second.at(1)) == 0x02);

    ModbusTcpSession timing(session.protocolName());
    timing.setCommPort(port);
    shortTimeout(&timing);
    QByteArray waiting;
    CHECK(timing.sendRequest(holding, 0, &waiting) == SessionOk);
    const SessionTick resent = timing.onTick(100);
    CHECK(resent.sendFrames.size() == 1);
    CHECK(resent.sendFrames.at(0) == waiting);
    CHECK(timing.onTick(200).error == SessionRetryExceeded);

    QByteArray badProtocol = known;
    badProtocol[2] = 0x00;
    badProtocol[3] = 0x01;
    ModbusMessage bad;
    CHECK(ModbusTcpSession::decodeFrame(badProtocol, true, 10, &bad) == SessionBadFrame);

    if (g_fails == before) {
        std::printf("Modbus TCP ok\n");
    }
}

static void testCan()
{
    const int before = g_fails;
    using namespace arp::protocol;
    CHECK(canIdentifierBits(0) == 11);
    CHECK(canIdentifierBits(1) == 29);
    CanSession session(nameOf(5, 5, "CAN", "CAN", "CAN"));
    session.setCommPort(canPort(0, 250000));
    CHECK(session.commPort().can.PARACANMODE == 0);
    CHECK(session.commPort().can.PARACANSPEED == 250000);
    CHECK(session.protocolName().protocolName == QString::fromLatin1("CAN"));

    CanFrame standard;
    standard.identifier = 0x123;
    standard.extended = false;
    standard.dlc = 8;
    standard.channel = 0x123;
    standard.role = RoleDigital;
    for (int i = 0; i < 8; ++i) {
        standard.data[i] = static_cast<quint8>(i + 1);
    }
    QByteArray encoded;
    CHECK(session.encode(standard, 0, true, &encoded) == SessionOk);
    const quint8 standardBytes[] = {0xCA, 0x00, 0x00, 0x00, 0x01, 0x23, 0x08, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08};
    checkBytes(encoded, standardBytes, 15, "can standard");
    CHECK(session.linkState() == LinkStateOpening);
    CHECK(session.hasOutstanding());

    CanSession peer(session.protocolName());
    peer.setCommPort(canPort(0, 250000));
    CHECK(peer.feed(encoded) == SessionOk);
    CanFrame decoded;
    CHECK(peer.takeFrame(&decoded));
    CHECK(decoded.error == SessionOk);
    CHECK(decoded.identifier == 0x123);
    CHECK(!decoded.extended);
    CHECK(decoded.dlc == 8);
    CHECK(decoded.data[7] == 8);
    CHECK(decoded.PARACANMODE == 0);
    CHECK(decoded.PARACANSPEED == 250000);
    CHECK(decoded.channel == 0x123);
    CHECK(session.feed(encoded) == SessionOk);
    CHECK(session.takeFrame(&decoded));
    CHECK(session.linkState() == LinkStateUp);
    CHECK(!session.hasOutstanding());

    CanFrame remote;
    remote.identifier = 0x123;
    remote.extended = false;
    remote.remote = true;
    remote.dlc = 4;
    remote.channel = 0x123;
    QByteArray remoteBytesOut;
    CHECK(session.encode(remote, 10, false, &remoteBytesOut) == SessionOk);
    const quint8 remoteBytes[] = {0xCA, 0x02, 0x00, 0x00, 0x01, 0x23, 0x04};
    checkBytes(remoteBytesOut, remoteBytes, 7, "can rtr");

    CanFrame tooLong = standard;
    tooLong.dlc = 9;
    CHECK(session.encode(tooLong, 20, false, &encoded) == SessionBadLength);
    CanFrame wide = standard;
    wide.identifier = 0x800;
    wide.channel = -1;
    CHECK(session.encode(wide, 20, false, &encoded) == SessionRejected);

    CanSession extended(session.protocolName());
    extended.setCommPort(canPort(1, 125000));
    CanFrame ext;
    ext.identifier = 0x1ABCDE;
    ext.extended = true;
    ext.dlc = 2;
    ext.channel = 0x1ABCDE;
    ext.data[0] = 0xAA;
    ext.data[1] = 0x55;
    QByteArray extBytesOut;
    CHECK(extended.encode(ext, 0, true, &extBytesOut) == SessionOk);
    const quint8 extBytes[] = {0xCA, 0x01, 0x00, 0x1A, 0xBC, 0xDE, 0x02, 0xAA, 0x55};
    checkBytes(extBytesOut, extBytes, 9, "can extended");
    CanSession extPeer(session.protocolName());
    extPeer.setCommPort(canPort(1, 125000));
    CHECK(extPeer.feed(extBytesOut) == SessionOk);
    CHECK(extPeer.takeFrame(&decoded));
    CHECK(decoded.extended);
    CHECK(decoded.identifier == 0x1ABCDE);
    CHECK(decoded.PARACANMODE == 1);
    CHECK(decoded.PARACANSPEED == 125000);
    CHECK(decoded.dlc == 2);
    CHECK(decoded.data[0] == 0xAA);

    CanFrame classicOnExtended = ext;
    classicOnExtended.extended = false;
    CHECK(extended.encode(classicOnExtended, 5, false, &encoded) == SessionUnexpected);
    CanFrame maxId;
    maxId.identifier = 0x1FFFFFFF;
    maxId.extended = true;
    maxId.dlc = 0;
    maxId.channel = -1;
    CHECK(extended.encode(maxId, 6, false, &encoded) == SessionOk);
    maxId.identifier = 0x20000000u;
    CHECK(extended.encode(maxId, 7, false, &encoded) == SessionRejected);

    CanSession slow(session.protocolName());
    slow.setCommPort(canPort(0, 0));
    CHECK(slow.encode(standard, 0, false, &encoded) == SessionNotConfigured);

    CanSession timing(session.protocolName());
    timing.setCommPort(canPort(0, 250000));
    shortTimeout(&timing);
    QByteArray waiting;
    CHECK(timing.encode(standard, 0, true, &waiting) == SessionOk);
    const SessionTick resent = timing.onTick(100);
    CHECK(resent.sendFrames.size() == 1);
    CHECK(resent.sendFrames.at(0) == waiting);
    CHECK(timing.onTick(200).error == SessionRetryExceeded);
    CHECK(timing.linkState() == LinkStateTimeout);

    if (g_fails == before) {
        std::printf("CAN ok\n");
    }
}

static arp::protocol::DualNetBinding abBinding(qint64 protocolsId, bool parallel)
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

static const arp::protocol::YxFieldWrite* findWrite(const QVector<arp::protocol::YxFieldWrite>& rows, const char* column)
{
    for (int i = 0; i < rows.size(); ++i) {
        if (std::strcmp(rows.at(i).sourceColumn, column) == 0) {
            return &rows.at(i);
        }
    }
    return 0;
}

static void testDualNet()
{
    const int before = g_fails;
    using namespace arp::protocol;
    const quint8 startCon[] = {0x68, 0x04, 0x0B, 0x00, 0x00, 0x00};

    Iec104Session switched(nameOf(2, 104, "IEC 60870-5-104", "IEC60870-5-104", "104"));
    CommPortLink port = netPort(2404, false);
    switched.setCommPort(port);
    switched.setCommonAddress(7);
    switched.setDualNet(abBinding(2, false));
    CHECK(switched.dualNet().enabled());
    CHECK(switched.dualNet().mode() == DualRunSwitch);
    CHECK(switched.dualNet().protocolsId() == 2);
    CHECK(switched.protocolName().protocolId == 104);
    CHECK(std::strcmp(switched.dualNet().columnFor(NetSideA), "PARANETADDR") == 0);
    CHECK(std::strcmp(switched.dualNet().columnFor(NetSideB), "PARANETADDRB") == 0);
    CHECK(std::strcmp(switched.dualNet().bYxStatusColumn(), "BYXSTAUTS") == 0);
    CHECK(switched.dualNet().active() == NetSideA);
    const QVector<YxFieldWrite> initial = switched.dualNet().takeWrites();
    const YxFieldWrite* aComm = findWrite(initial, "AYXID");
    CHECK(aComm != 0);
    CHECK(aComm->yxSignalId == 11);
    CHECK(aComm->valueOld == 0);
    CHECK(aComm->realValue == 1);
    CHECK(aComm->dValue == 1);
    CHECK(aComm->status == 0);
    CHECK(switched.dualNet().card1Status() == 1);
    CHECK(switched.dualNet().card2Status() == 1);
    CHECK(switched.dualNet().aYxStatus() == 1);
    CHECK(switched.dualNet().bYxStatus() == 1);

    QByteArray start;
    CHECK(switched.encodeStartDt(0, &start) == SessionOk);
    CHECK(switched.transmitSides().size() == 1);
    CHECK(switched.transmitSides().at(0) == NetSideA);
    SessionTick toB = switched.notePathDown(NetSideA, 10);
    CHECK(toB.error == SessionOk);
    CHECK(toB.sendFrames.size() == 1);
    CHECK(toB.netSides.size() == 1);
    CHECK(toB.netSides.at(0) == NetSideB);
    CHECK(toB.sendFrames.at(0) == start);
    CHECK(switched.dualNet().active() == NetSideB);
    CHECK(switched.dualNet().card1Status() == 0);
    CHECK(switched.dualNet().card2Status() == 1);
    CHECK(switched.linkState() == LinkStateOpening);
    const YxFieldWrite* card1 = findWrite(toB.yxWrites, "CARD1YXID");
    CHECK(card1 != 0);
    CHECK(card1->yxSignalId == 15);
    CHECK(card1->valueOld == 1);
    CHECK(card1->realValue == 0);
    CHECK(card1->status == 0);
    const YxFieldWrite* usingB = findWrite(toB.yxWrites, "BCHANNELUSINGYXID");
    CHECK(usingB != 0);
    CHECK(usingB->yxSignalId == 14);
    CHECK(usingB->realValue == 1);
    CHECK(usingB->valueOld == 0);
    CHECK(switched.feed(QByteArray(reinterpret_cast<const char*>(startCon), 6), 20, NetSideA) == SessionUnexpected);
    CHECK(switched.feed(QByteArray(reinterpret_cast<const char*>(startCon), 6), 20, NetSideB) == SessionOk);
    CHECK(switched.linkState() == LinkStateUp);

    Iec104Session held(nameOf(2, 104, "IEC 60870-5-104", "IEC60870-5-104", "104"));
    held.setCommPort(port);
    held.setCommonAddress(7);
    held.setDualNet(abBinding(2, false));
    CHECK(held.encodeStartDt(0, &start) == SessionOk);
    CHECK(held.feed(QByteArray(reinterpret_cast<const char*>(startCon), 6), 0, NetSideA) == SessionOk);
    QByteArray point;
    CHECK(held.encodeSinglePoint(9, 1, 3, 5, &point) == SessionOk);
    SessionTick restart = held.notePathDown(NetSideA, 6);
    CHECK(restart.error == SessionOk);
    CHECK(restart.netSides.size() == 1);
    CHECK(restart.netSides.at(0) == NetSideB);
    CHECK(held.feed(QByteArray(reinterpret_cast<const char*>(startCon), 6), 7, NetSideB) == SessionOk);
    const QVector<QByteArray> again = held.pullOutgoing();
    CHECK(again.size() == 1);
    CHECK(again.at(0) == point);
    SessionTick dead = held.notePathDown(NetSideB, 8);
    CHECK(dead.error == SessionRetryExceeded);
    CHECK(dead.linkState == LinkStateTimeout);
    CHECK(held.dualNet().card1Status() == 0);
    CHECK(held.dualNet().card2Status() == 0);

    Iec104Session parallel(nameOf(2, 104, "IEC 60870-5-104", "IEC60870-5-104", "104"));
    parallel.setCommPort(port);
    parallel.setCommonAddress(7);
    parallel.setDualNet(abBinding(2, true));
    CHECK(parallel.dualNet().mode() == DualRunParallel);
    CHECK(parallel.encodeStartDt(0, &start) == SessionOk);
    CHECK(parallel.transmitSides().size() == 2);
    CHECK(parallel.transmitSides().at(0) == NetSideA);
    CHECK(parallel.transmitSides().at(1) == NetSideB);
    SessionTick dropA = parallel.notePathDown(NetSideA, 1);
    CHECK(dropA.error == SessionOk);
    CHECK(dropA.sendFrames.size() == 1);
    CHECK(dropA.netSides.at(0) == NetSideB);
    CHECK(parallel.dualNet().card1Status() == 0);
    CHECK(parallel.dualNet().aYxStatus() == 0);
    CHECK(parallel.dualNet().bYxStatus() == 1);
    CHECK(parallel.linkState() != LinkStateTimeout);

    Iec103Session iec103(nameOf(1, 103, "IEC 60870-5-103", "IEC60870-5-103", "103"));
    CommPortLink serial = serialPort();
    serial.net.PARANETPORT = 2404;
    serial.net.PARANETADDR = QString::fromLatin1("caller-supplied");
    serial.net.PARANETADDRB = QString::fromLatin1("caller-supplied");
    iec103.setCommPort(serial);
    iec103.setLinkAddress(1);
    iec103.setCommonAddress(1);
    iec103.setDualNet(abBinding(1, false));
    CHECK(iec103.dualNet().protocolsId() == 1);
    CHECK(iec103.dualNet().takeWrites().size() == 6);
    QByteArray polled;
    CHECK(iec103.encodeClassPoll(1, 0, &polled) == SessionOk);
    CHECK(iec103.transmitSides().size() == 1);
    CHECK(iec103.transmitSides().at(0) == NetSideA);
    SessionTick moved = iec103.notePathDown(NetSideA, 1);
    CHECK(moved.error == SessionOk);
    CHECK(moved.sendFrames.size() == 1);
    CHECK(moved.sendFrames.at(0) == polled);
    CHECK(moved.netSides.at(0) == NetSideB);
    QByteArray ack;
    ack.append(static_cast<char>(0xE5));
    CHECK(iec103.feed(ack, NetSideA) == SessionUnexpected);
    CHECK(iec103.hasOutstanding());
    CHECK(iec103.feed(ack, NetSideB) == SessionOk);
    CHECK(iec103.linkState() == LinkStateUp);
    CHECK(!iec103.hasOutstanding());

    Iec103Session iec103Timing(iec103.protocolName());
    iec103Timing.setCommPort(serial);
    iec103Timing.setLinkAddress(1);
    iec103Timing.setCommonAddress(1);
    iec103Timing.setDualNet(abBinding(1, false));
    shortTimeout(&iec103Timing);
    CHECK(iec103Timing.encodeClassPoll(2, 0, &polled) == SessionOk);
    SessionTick stillA = iec103Timing.onTick(100);
    CHECK(stillA.sendFrames.size() == 1);
    CHECK(stillA.netSides.at(0) == NetSideA);
    SessionTick switchedByTimeout = iec103Timing.onTick(200);
    CHECK(switchedByTimeout.error == SessionOk);
    CHECK(switchedByTimeout.linkState == LinkStateOpening);
    CHECK(switchedByTimeout.netSides.size() == 1);
    CHECK(switchedByTimeout.netSides.at(0) == NetSideB);
    CHECK(iec103Timing.dualNet().card1Status() == 0);
    CHECK(iec103Timing.dualNet().card2Status() == 1);

    ModbusTcpSession tcp(nameOf(4, 4, "Modbus TCP", "MODBUS-TCP", "TCP"));
    CommPortLink tcpPort = netPort(502, false);
    tcp.setCommPort(tcpPort);
    tcp.setDualNet(abBinding(4, false));
    CHECK(tcp.protocolName().realProtocolId == QString::fromLatin1("MODBUS-TCP"));
    ModbusRequest holding;
    CHECK(ModbusRtuSession::bindRead(ModbusRtuSession::analogPoint(0, 501), ModbusReadHoldingRegisters, 1, 1, &holding) == SessionOk);
    QByteArray request;
    CHECK(tcp.sendRequest(holding, 0, &request) == SessionOk);
    CHECK(tcp.transmitSides().size() == 1);
    CHECK(tcp.transmitSides().at(0) == NetSideA);
    SessionTick tcpMove = tcp.notePathDown(NetSideA, 5);
    CHECK(tcpMove.error == SessionOk);
    CHECK(tcpMove.sendFrames.size() == 1);
    CHECK(tcpMove.sendFrames.at(0) == request);
    CHECK(tcpMove.netSides.at(0) == NetSideB);
    const YxFieldWrite* bComm = findWrite(tcpMove.yxWrites, "BYXID");
    CHECK(bComm != 0);
    CHECK(bComm->realValue == 1);
    CHECK(bComm->yxSignalId == 12);
    ModbusMessage answer;
    answer.slaveAddress = 1;
    answer.function = ModbusReadHoldingRegisters;
    answer.quantity = 1;
    answer.registers.append(7);
    answer.isResponse = true;
    QByteArray response;
    CHECK(ModbusTcpSession::encodeResponse(answer, 1, &response) == SessionOk);
    CHECK(tcp.feed(response, NetSideA) == SessionUnexpected);
    CHECK(tcp.hasOutstanding());
    CHECK(tcp.feed(response, NetSideB) == SessionOk);
    ModbusMessage got;
    CHECK(tcp.takeMessage(&got));
    CHECK(got.error == SessionOk);
    CHECK(got.transactionId == 1);
    CHECK(got.role == RoleAnalog);
    CHECK(got.signalId == 501);
    CHECK(tcp.linkState() == LinkStateUp);
    CHECK(tcp.dualNet().aYxStatus() == 0);
    CHECK(tcp.dualNet().bYxStatus() == 1);

    ModbusTcpSession tcpParallel(tcp.protocolName());
    tcpParallel.setCommPort(tcpPort);
    tcpParallel.setDualNet(abBinding(4, true));
    CHECK(tcpParallel.dualNet().mode() == DualRunParallel);
    CHECK(tcpParallel.sendRequest(holding, 0, &request) == SessionOk);
    CHECK(tcpParallel.transmitSides().size() == 2);
    // COMM-07: 双网并行模式下 B 侧断连而 A 侧仍存活时，不得立即在存活侧重复重发在途命令。
    SessionTick tcpDrop = tcpParallel.notePathDown(NetSideB, 2);
    CHECK(tcpDrop.error == SessionOk);
    CHECK(tcpDrop.sendFrames.isEmpty());
    CHECK(tcpDrop.netSides.isEmpty());
    CHECK(tcpParallel.transmitSides().size() == 1);
    CHECK(tcpParallel.transmitSides().at(0) == NetSideA);
    CHECK(tcpParallel.dualNet().card2Status() == 0);
    CHECK(tcpParallel.hasOutstanding());

    // COMM-07: 双网并行 A/B 分片交错到达时 m_rx 与 m_rxB 独立缓存，互不破坏 MBAP 帧界。
    ModbusTcpSession tcpInterleaved(tcp.protocolName());
    tcpInterleaved.setCommPort(tcpPort);
    tcpInterleaved.setDualNet(abBinding(4, true));
    CHECK(tcpInterleaved.sendRequest(holding, 100, &request) == SessionOk);
    CHECK(tcpInterleaved.feed(response.left(4), NetSideA) == SessionNeedMore);
    CHECK(!tcpInterleaved.takeMessage(&got));
    CHECK(tcpInterleaved.feed(response.left(5), NetSideB) == SessionNeedMore);
    CHECK(!tcpInterleaved.takeMessage(&got));
    CHECK(tcpInterleaved.feed(response.mid(4), NetSideA) == SessionOk);
    CHECK(tcpInterleaved.takeMessage(&got));
    CHECK(got.error == SessionOk);
    CHECK(got.transactionId == 1);
    CHECK(!tcpInterleaved.hasOutstanding());
    // 迟到的 B 侧剩余半帧已被清理，不会污染下一笔事务。
    CHECK(tcpInterleaved.sendRequest(holding, 120, &request) == SessionOk);
    QByteArray response2 = response;
    response2[1] = static_cast<char>(0x02);
    CHECK(tcpInterleaved.feed(response2, NetSideB) == SessionOk);
    CHECK(tcpInterleaved.takeMessage(&got));
    CHECK(got.error == SessionOk);
    CHECK(got.transactionId == 2);

    // COMM-10: 单网网口模式下的 IEC 103 会话允许编码发帧。
    Iec103Session net103(nameOf(103, 103, "IEC 103", "IEC103", "103"));
    CommPortLink singleNet103;
    singleNet103.IFOPENED = 1;
    singleNet103.PORTTYPE = CommPortTypeNetwork;
    singleNet103.net.PARANETADDR = QStringLiteral("192.0.2.103");
    singleNet103.net.PARANETPORT = 2403;
    net103.setCommPort(singleNet103);
    net103.setLinkAddress(1);
    QByteArray reset103;
    CHECK(net103.encodeResetLink(200, &reset103) == SessionOk);
    CHECK(reset103.size() == 5);

    if (g_fails == before) {
        std::printf("A/B net ok\n");
    }
}

// CP56Time2a 毫秒边界：编码再解码必须逐位还原同一时刻（毫秒、秒、分、日、年、闰日、2000 和 2099 两端）。
// 本地时间输入也按同一时刻比较。每个日期的一分钟内全部 60000 个毫秒值都走一遍。
static void checkCp56Round(const QDateTime& when, const char* what)
{
    quint8 raw[7];
    QDateTime back;
    CHECK(arp::protocol::encodeCp56(when, raw) == arp::protocol::SessionOk);
    CHECK(arp::protocol::decodeCp56(raw, &back, 0) == arp::protocol::SessionOk);
    if (back.toMSecsSinceEpoch() != when.toMSecsSinceEpoch()) {
        std::fprintf(stderr, "cp56 %s: %s != %s\n", what, qPrintable(back.toString(Qt::ISODateWithMs)),
                     qPrintable(when.toString(Qt::ISODateWithMs)));
        CHECK(false);
    }
}

static void testCp56Boundaries()
{
    const int before = g_fails;
    const QDate days[] = {QDate(2020, 1, 2), QDate(2020, 12, 31), QDate(2024, 2, 29), QDate(2000, 1, 1),
                          QDate(2099, 12, 31)};
    for (unsigned d = 0; d < sizeof(days) / sizeof(days[0]); ++d) {
        for (int ms = 0; ms < 60000; ++ms) {
            const QTime clock(23, 59, ms / 1000, ms % 1000);
            checkCp56Round(QDateTime(days[d], clock, Qt::UTC), "minute sweep");
        }
    }
    // 固定边界点：000、999、跨秒、跨分、跨日、跨年、闰日。
    checkCp56Round(QDateTime(QDate(2020, 1, 2), QTime(8, 4, 5, 0), Qt::UTC), "000 ms");
    checkCp56Round(QDateTime(QDate(2020, 1, 2), QTime(8, 4, 5, 999), Qt::UTC), "999 ms");
    checkCp56Round(QDateTime(QDate(2020, 1, 2), QTime(8, 4, 59, 999), Qt::UTC), "second rollover");
    checkCp56Round(QDateTime(QDate(2020, 1, 2), QTime(8, 5, 0, 0), Qt::UTC), "minute rollover");
    checkCp56Round(QDateTime(QDate(2020, 1, 2), QTime(23, 59, 59, 999), Qt::UTC), "day rollover");
    checkCp56Round(QDateTime(QDate(2021, 1, 1), QTime(0, 0, 0, 0), Qt::UTC), "year rollover");
    checkCp56Round(QDateTime(QDate(2000, 1, 1), QTime(0, 0, 0, 0), Qt::UTC), "year 2000");
    checkCp56Round(QDateTime(QDate(2099, 12, 31), QTime(23, 59, 59, 999), Qt::UTC), "year 2099");
    // 本地时间输入：编码按 UTC 处理，解码后是同一时刻。
    checkCp56Round(QDateTime(QDate(2026, 11, 10), QTime(10, 30, 15, 123)), "local time");
    if (g_fails == before) {
        std::printf("CP56Time2a boundary round-trip ok\n");
    }
}

int main()
{
#if !defined(_MSC_VER)  /* MSVC 最低是 C++14，C++11 锁定由 g++ 检查 */
    static_assert(__cplusplus == 201103L, "roundtrip is C++11");
#endif
    test103();
    test104();
    testRtu();
    testTcp();
    testCan();
    testDualNet();
    testCp56Boundaries();
    if (g_fails != 0) {
        std::fprintf(stderr, "%d checks failed\n", g_fails);
        return 1;
    }
    std::printf("protocol roundtrip ok\n");
    return 0;
}
