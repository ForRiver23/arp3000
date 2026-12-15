// arp_protocol_iec104_vectors_check：IEC 60870-5-104 一致性自检。
// 期望字节全部按 IEC 60870-5-101/104 的帧格式手算后写成十六进制常量，不经本仓库的编码器生成，
// 主站和子站两边对称的错误也查得出来。覆盖：VSQ 数目与 SQ 位、各类型信息元素、品质位与 CP56Time2a、
// 半帧与粘包、垃圾字节后重新同步、超过 1 KB 和 32 帧的突发、15 位序号回绕、N(S)/N(R) 错误断开、
// t1/t2/t3 与 k/w、启动与停止状态下的 TESTFR，以及子站的启动、总召唤应答字节、k 窗口排队、
// 撤销确认、未知类型/传送原因/公共地址的否定应答。全部通过返回 0。

#include "arp/core/cli.h"
#include "arp/protocol/iec104_session.h"
#include "arp/protocol/iec104_slave_session.h"

#include <QtCore/QByteArray>
#include <QtCore/QDate>
#include <QtCore/QDateTime>
#include <QtCore/QTime>

#include <cstdio>
#include <iostream>

namespace {

using namespace arp::protocol;

const char kProgram[] = "arp_protocol_iec104_vectors_check";
int g_fails = 0;

void fail(int line, const char* text)
{
    std::fprintf(stderr, "%s: iec104_vectors_check.cpp:%d: %s\n", kProgram, line, text);
    ++g_fails;
}

#define CHECK(cond)                \
    do {                           \
        if (!(cond)) {             \
            fail(__LINE__, #cond); \
        }                          \
    } while (0)

// 十六进制常量转字节，空格只为好读。
QByteArray hex(const char* text)
{
    return QByteArray::fromHex(QByteArray(text));
}

void checkFrame(int line, const QByteArray& got, const char* expected)
{
    const QByteArray want = hex(expected);
    if (got != want) {
        std::fprintf(stderr, "%s: iec104_vectors_check.cpp:%d: frame %s, want %s\n", kProgram, line,
                     got.toHex(' ').constData(), want.toHex(' ').constData());
        ++g_fails;
    }
}

#define CHECK_FRAME(got, expected) checkFrame(__LINE__, (got), (expected))

CommPortLink netPort()
{
    CommPortLink port;
    port.IFOPENED = 1;
    port.PORTPROTOCOLID = 104;
    port.net.PARANETPORT = 2404;
    port.net.PARANETADDR = QString::fromLatin1("caller-supplied");
    return port;
}

ProtocolName name104()
{
    ProtocolName name;
    name.protocolId = 104;
    name.protocolName = QString::fromLatin1("IEC 60870-5-104");
    return name;
}

TimeoutConfig timing(int t1, int t2, int t3)
{
    TimeoutConfig config;
    config.ackTimeoutMs = t1;
    config.ackDelayMs = t2;
    config.idleTimeoutMs = t3;
    return config;
}

// 已启动（收到 STARTDT 确认）的主站会话，公共地址 1。
void startMaster(Iec104Session* master, const TimeoutConfig& config)
{
    master->setCommPort(netPort());
    master->setCommonAddress(1);
    master->setTimeoutConfig(config);
    QByteArray start;
    master->encodeStartDt(0, &start);
    CHECK_FRAME(start, "68 04 07 00 00 00");
    master->feed(hex("68 04 0B 00 00 00"), 0);
    Iec104Apdu drop;
    while (master->takeApdu(&drop)) {
    }
    master->pullOutgoing();
}

QVector<Iec104Apdu> takeAll(Iec104Session* session)
{
    QVector<Iec104Apdu> list;
    Iec104Apdu apdu;
    while (session->takeApdu(&apdu)) {
        list.append(apdu);
    }
    return list;
}

// 按规约拼一个只带一个单点的 I 帧（M_SP_NA_1，COT 3，公共地址 1），N(S) 由参数给。
QByteArray singlePointFrame(int ns, int nr, quint32 ioa, quint8 siq)
{
    QByteArray frame;
    frame.append(static_cast<char>(0x68));
    frame.append(static_cast<char>(14));
    frame.append(static_cast<char>((ns << 1) & 0xFF));
    frame.append(static_cast<char>((ns >> 7) & 0xFF));
    frame.append(static_cast<char>((nr << 1) & 0xFF));
    frame.append(static_cast<char>((nr >> 7) & 0xFF));
    frame.append(hex("01 01 03 00 01 00"));
    frame.append(static_cast<char>(ioa & 0xFF));
    frame.append(static_cast<char>((ioa >> 8) & 0xFF));
    frame.append(static_cast<char>((ioa >> 16) & 0xFF));
    frame.append(static_cast<char>(siq));
    return frame;
}

// 主站收的 8 帧，N(S) 0..7，N(R) 0。
const char* const kMonitorFrames[] = {
    // 0：总召唤应答，M_SP_NA_1，SQ=1，3 个单点，地址 1001 起（E9 03 00），合、分、合且无效。
    "68 10 00 00 00 00 01 83 14 00 01 00 E9 03 00 01 00 81",
    // 1：M_ME_NC_1，SQ=0，3 个短浮点，地址 16385、16400、70000；1.0 有效、-2.5 溢出、100.25 无效。
    "68 22 02 00 00 00 0D 03 03 00 01 00 01 40 00 00 00 80 3F 00 10 40 00 00 00 20 C0 01"
    " 70 11 01 00 80 C8 42 80",
    // 2：M_DP_TB_1，地址 2001，合，2026-11-13 08:04:05.006（星期字段为 0）。
    "68 15 04 00 00 00 1F 01 03 00 01 00 D1 07 00 02 8E 13 04 08 0D 0B 1A",
    // 3：M_SP_TB_1，地址 5，合，时标 IV 置位且日、月为 0。
    "68 15 06 00 00 00 1E 01 03 00 01 00 05 00 00 01 00 00 80 00 00 00 00",
    // 4：M_ME_TF_1，地址 300，1.0，2026-01-02 03:04:05.678。
    "68 19 08 00 00 00 24 01 03 00 01 00 2C 01 00 00 00 80 3F 00 2E 16 04 03 02 01 1A",
    // 5：M_IT_NA_1，SQ=1，2 个累计量，地址 25601 起，123456 顺序号 1；-1 无效、顺序号 2；COT 37。
    "68 17 0A 00 00 00 0F 82 25 00 01 00 01 64 00 40 E2 01 00 01 FF FF FF FF 82",
    // 6：M_ST_NA_1，地址 7，VTI 0xFF（值 -1，瞬变）。
    "68 0F 0C 00 00 00 05 01 03 00 01 00 07 00 00 FF 00",
    // 7：M_ME_NA_1，VSQ 说 2 个、实际只有 1 个：长度不符，内容不用，序号照记。
    "68 10 0E 00 00 00 09 02 03 00 01 00 01 00 00 00 40 00",
};
const int kMonitorFrameCount = 8;

void checkMonitorDecoding(const QVector<Iec104Apdu>& list)
{
    CHECK(list.size() == kMonitorFrameCount);
    if (list.size() != kMonitorFrameCount) {
        return;
    }
    const Iec104Apdu& sp = list.at(0);
    CHECK(sp.error == SessionOk && sp.typeId == M_SP_NA_1 && sp.sequence && sp.cot == 20);
    CHECK(sp.objects.size() == 3);
    if (sp.objects.size() == 3) {
        CHECK(sp.objects.at(0).pointId == 1001 && sp.objects.at(0).infoByte == 0x01);
        CHECK(sp.objects.at(1).pointId == 1002 && sp.objects.at(1).infoByte == 0x00);
        CHECK(sp.objects.at(2).pointId == 1003 && sp.objects.at(2).infoByte == 0x81);
    }
    const Iec104Apdu& fl = list.at(1);
    CHECK(fl.error == SessionOk && fl.typeId == M_ME_NC_1 && !fl.sequence
          && fl.objects.size() == 3);
    if (fl.objects.size() == 3) {
        CHECK(fl.objects.at(0).pointId == 16385 && fl.objects.at(0).realValue == 1.0f);
        CHECK(fl.objects.at(0).infoByte == 0x00);
        CHECK(fl.objects.at(1).pointId == 16400 && fl.objects.at(1).realValue == -2.5f);
        CHECK(fl.objects.at(1).infoByte == 0x01);
        CHECK(fl.objects.at(2).pointId == 70000 && fl.objects.at(2).realValue == 100.25f);
        CHECK(fl.objects.at(2).infoByte == 0x80);
    }
    const Iec104Apdu& dp = list.at(2);
    CHECK(dp.error == SessionOk && dp.typeId == M_DP_TB_1 && dp.objects.size() == 1);
    if (dp.objects.size() == 1) {
        const Iec104Object& o = dp.objects.at(0);
        CHECK(o.pointId == 2001 && (o.infoByte & 0x03) == 2 && o.hasTime && !o.timeInvalid);
        CHECK(o.absoluteTime == QDateTime(QDate(2026, 11, 13), QTime(8, 4, 5, 6), Qt::UTC));
    }
    const Iec104Apdu& bad = list.at(3);
    CHECK(bad.error == SessionOk && bad.objects.size() == 1);
    if (bad.objects.size() == 1) {
        CHECK(bad.objects.at(0).infoByte == 0x01 && !bad.objects.at(0).hasTime
              && bad.objects.at(0).timeInvalid);
    }
    const Iec104Apdu& tf = list.at(4);
    CHECK(tf.error == SessionOk && tf.typeId == M_ME_TF_1 && tf.objects.size() == 1);
    if (tf.objects.size() == 1) {
        CHECK(tf.objects.at(0).pointId == 300 && tf.objects.at(0).realValue == 1.0f);
        CHECK(tf.objects.at(0).absoluteTime
              == QDateTime(QDate(2026, 1, 2), QTime(3, 4, 5, 678), Qt::UTC));
    }
    const Iec104Apdu& it = list.at(5);
    CHECK(it.error == SessionOk && it.typeId == M_IT_NA_1 && it.cot == 37
          && it.objects.size() == 2);
    if (it.objects.size() == 2) {
        CHECK(it.objects.at(0).pointId == 25601 && it.objects.at(0).counterValue == 123456);
        CHECK(it.objects.at(0).infoByte == 0x01);
        CHECK(it.objects.at(1).pointId == 25602 && it.objects.at(1).counterValue == -1);
        CHECK(it.objects.at(1).infoByte == 0x82);
    }
    const Iec104Apdu& st = list.at(6);
    CHECK(st.error == SessionOk && st.objects.size() == 1);
    if (st.objects.size() == 1) {
        CHECK(st.objects.at(0).integerValue == -1 && st.objects.at(0).transient);
    }
    CHECK(list.at(7).error == SessionBadLength && list.at(7).objects.isEmpty());
}

QByteArray monitorStream()
{
    QByteArray stream;
    for (int i = 0; i < kMonitorFrameCount; ++i) {
        stream.append(hex(kMonitorFrames[i]));
    }
    return stream;
}

// 粘包：8 帧一次喂入；半帧：逐字节喂入；垃圾：帧前有乱码和假启动字符。
void testMonitorDecoding()
{
    const TimeoutConfig slow = timing(100000, 100000, 100000);
    Iec104Session sticky(name104());
    startMaster(&sticky, slow);
    CHECK(sticky.feed(monitorStream(), 10) == SessionOk);
    checkMonitorDecoding(takeAll(&sticky));
    CHECK(sticky.receiveSequence() == 8);
    // 收满 w=8 个 I 帧立即回 S 帧，N(R)=8。
    const QVector<QByteArray> acks = sticky.pullOutgoing();
    CHECK(acks.size() == 1);
    if (acks.size() == 1) {
        CHECK_FRAME(acks.at(0), "68 04 01 00 10 00");
    }

    Iec104Session split(name104());
    startMaster(&split, slow);
    const QByteArray stream = monitorStream();
    for (int i = 0; i < stream.size(); ++i) {
        split.feed(stream.mid(i, 1), 10);
    }
    checkMonitorDecoding(takeAll(&split));

    Iec104Session noisy(name104());
    startMaster(&noisy, slow);
    // 0x68 后长度 2、254 都不是合法 APDU，跳过这个启动字符继续找。
    QByteArray garbage = hex("11 22 68 02 33 68 FE 44");
    garbage.append(stream);
    CHECK(noisy.feed(garbage, 10) == SessionOk);
    checkMonitorDecoding(takeAll(&noisy));
}

// 一段 200 帧（3 KB）一次交来，以及按 1000 字节、4096 字节分段交来，都必须全部解出。
void testBurst()
{
    const int frames = 200;
    QByteArray stream;
    for (int i = 0; i < frames; ++i) {
        stream.append(
            singlePointFrame(i, 0, static_cast<quint32>(100 + i), static_cast<quint8>(i & 1)));
    }
    const int chunks[] = {static_cast<int>(stream.size()), 1000, 4096, 7};
    for (size_t c = 0; c < sizeof(chunks) / sizeof(chunks[0]); ++c) {
        Iec104Session session(name104());
        startMaster(&session, timing(100000, 100000, 100000));
        CHECK(session.setWindow(12, 32767) == SessionOk);
        int good = 0;
        int ordered = 0;
        for (int off = 0; off < stream.size(); off += chunks[c]) {
            session.feed(stream.mid(off, chunks[c]), 10);
            Iec104Apdu apdu;
            while (session.takeApdu(&apdu)) {
                if (apdu.error == SessionOk && apdu.objects.size() == 1) {
                    if (apdu.objects.at(0).pointId == static_cast<quint32>(100 + good)) {
                        ++ordered;
                    }
                    ++good;
                }
            }
        }
        if (good != frames || ordered != frames) {
            std::fprintf(stderr, "%s: burst chunk %d decoded %d of %d (in order %d)\n", kProgram,
                         chunks[c], good, frames, ordered);
            ++g_fails;
        }
        CHECK(session.linkState() == LinkStateUp);
    }
}

// 15 位序号回绕：收方向 N(S) 32767 之后是 0；发方向 N(S) 32767 的控制域是 FE FF，之后是 00 00。
void testSequenceWrap()
{
    Iec104Session receiver(name104());
    startMaster(&receiver, timing(100000, 100000, 100000));
    CHECK(receiver.setWindow(12, 32767) == SessionOk);
    QByteArray stream;
    for (int ns = 0; ns < 32767; ++ns) {
        stream.append(singlePointFrame(ns, 0, 1, 1));
    }
    receiver.feed(stream, 10);
    takeAll(&receiver);
    CHECK(receiver.receiveSequence() == 32767);
    CHECK(receiver.feed(hex("68 0E FE FF 00 00 01 01 03 00 01 00 01 00 00 01"), 20) == SessionOk);
    CHECK(receiver.receiveSequence() == 0);
    CHECK(receiver.feed(hex("68 0E 00 00 00 00 01 01 03 00 01 00 01 00 00 00"), 30) == SessionOk);
    CHECK(receiver.receiveSequence() == 1);
    const QVector<Iec104Apdu> wrapped = takeAll(&receiver);
    CHECK(wrapped.size() == 2 && wrapped.at(0).error == SessionOk
          && wrapped.at(1).error == SessionOk);
    CHECK(receiver.linkState() == LinkStateUp);

    Iec104Session sender(name104());
    startMaster(&sender, timing(100000, 100000, 100000));
    QByteArray frame;
    for (int i = 0; i < 32767; ++i) {
        sender.encodeGeneralInterrogation(20, 6, 0, &frame);
        if (i % 8 == 7) {
            // 对端按 N(R) 确认；N(R) 用 15 位，左移一位放进两个字节。
            const int nr = (i + 1) & 0x7FFF;
            QByteArray ack = hex("68 04 01 00");
            ack.append(static_cast<char>((nr << 1) & 0xFF));
            ack.append(static_cast<char>((nr >> 7) & 0xFF));
            sender.feed(ack, 0);
        }
    }
    CHECK(sender.sendSequence() == 32767);
    CHECK(sender.encodeGeneralInterrogation(20, 6, 0, &frame) == SessionOk);
    CHECK_FRAME(frame, "68 0E FE FF 00 00 64 01 06 00 01 00 00 00 00 14");
    CHECK(sender.encodeGeneralInterrogation(20, 6, 0, &frame) == SessionOk);
    CHECK_FRAME(frame, "68 0E 00 00 00 00 64 01 06 00 01 00 00 00 00 14");
    // N(R)=0 确认到回绕前后的全部帧。
    CHECK(sender.feed(hex("68 04 01 00 00 00"), 0) == SessionOk);
    CHECK(sender.unackedCount() == 1);
    CHECK(sender.feed(hex("68 04 01 00 02 00"), 0) == SessionOk);
    CHECK(sender.unackedCount() == 0 && sender.linkState() == LinkStateUp);
}

// N(S) 不等于 V(R)、N(R) 确认了没发过的帧：按规约关闭连接，后面的字节不再解释。
void testSequenceErrors()
{
    Iec104Session gap(name104());
    startMaster(&gap, timing(100000, 100000, 100000));
    CHECK(gap.feed(hex("68 0E 00 00 00 00 01 01 03 00 01 00 01 00 00 01"), 10) == SessionOk);
    CHECK(gap.feed(hex("68 0E 04 00 00 00 01 01 03 00 01 00 01 00 00 01"
                       "68 0E 02 00 00 00 01 01 03 00 01 00 01 00 00 01"),
                   20)
          == SessionUnexpected);
    CHECK(gap.linkState() == LinkStateTimeout);
    const QVector<Iec104Apdu> list = takeAll(&gap);
    CHECK(list.size() == 2 && list.at(1).error == SessionUnexpected);

    Iec104Session ack(name104());
    startMaster(&ack, timing(100000, 100000, 100000));
    QByteArray frame;
    ack.encodeGeneralInterrogation(20, 6, 0, &frame);
    // 只发了 N(S)=0 一帧，对端确认到 N(R)=2 不可能。
    CHECK(ack.feed(hex("68 04 01 00 04 00"), 10) == SessionUnexpected);
    CHECK(ack.linkState() == LinkStateTimeout);
}

// t1/t2/t3、k/w，以及停止状态下的 TESTFR。
void testTimers()
{
    // t2：收到 I 帧 200 ms 内没有可捎带的 I 帧就回 S 帧。
    Iec104Session t2(name104());
    startMaster(&t2, timing(100000, 200, 100000));
    t2.feed(singlePointFrame(0, 0, 1, 1), 10);
    CHECK(t2.onTick(209).sendFrames.isEmpty());
    const SessionTick acked = t2.onTick(210);
    CHECK(acked.sendFrames.size() == 1);
    if (acked.sendFrames.size() == 1) {
        CHECK_FRAME(acked.sendFrames.at(0), "68 04 01 00 02 00");
    }

    // k=12：第 13 帧被拒；对端确认 5 帧（N(R)=5）后又能发 5 帧。
    Iec104Session k(name104());
    startMaster(&k, timing(100000, 100000, 100000));
    QByteArray frame;
    for (int i = 0; i < 12; ++i) {
        CHECK(k.encodeGeneralInterrogation(20, 6, 0, &frame) == SessionOk);
    }
    CHECK(k.encodeGeneralInterrogation(20, 6, 0, &frame) == SessionBusy);
    CHECK(k.feed(hex("68 04 01 00 0A 00"), 0) == SessionOk);
    CHECK(k.unackedCount() == 7);
    for (int i = 0; i < 5; ++i) {
        CHECK(k.encodeGeneralInterrogation(20, 6, 0, &frame) == SessionOk);
    }
    CHECK(k.encodeGeneralInterrogation(20, 6, 0, &frame) == SessionBusy);

    // t3：500 ms 没收到任何帧发 TESTFR；TESTFR 在 t1 内没确认就关闭连接。
    Iec104Session t3(name104());
    startMaster(&t3, timing(300, 100000, 500));
    CHECK(t3.onTick(499).sendFrames.isEmpty());
    const SessionTick tested = t3.onTick(500);
    CHECK(tested.sendFrames.size() == 1);
    if (tested.sendFrames.size() == 1) {
        CHECK_FRAME(tested.sendFrames.at(0), "68 04 43 00 00 00");
    }
    CHECK(t3.onTick(799).linkState == LinkStateUp);
    const SessionTick dead = t3.onTick(800);
    CHECK(dead.error == SessionRetryExceeded && dead.linkState == LinkStateTimeout);

    // 停止状态：对端的 TESTFR 激活照样确认，t3 照样发 TESTFR。
    Iec104Session stopped(name104());
    startMaster(&stopped, timing(100000, 100000, 500));
    CHECK(stopped.encodeStopDt(0, &frame) == SessionOk);
    CHECK_FRAME(frame, "68 04 13 00 00 00");
    stopped.feed(hex("68 04 23 00 00 00"), 10);
    CHECK(stopped.linkState() == LinkStateStopped);
    stopped.feed(hex("68 04 43 00 00 00"), 20);
    const QVector<QByteArray> answer = stopped.pullOutgoing();
    CHECK(answer.size() == 1);
    if (answer.size() == 1) {
        CHECK_FRAME(answer.at(0), "68 04 83 00 00 00");
    }
    const SessionTick idle = stopped.onTick(520);
    CHECK(idle.sendFrames.size() == 1);
    if (idle.sendFrames.size() == 1) {
        CHECK_FRAME(idle.sendFrames.at(0), "68 04 43 00 00 00");
    }
}

QVector<QByteArray> slaveFeed(Iec104SlaveSession* slave, const char* bytes, qint64 nowMs,
                              QVector<Iec104SlaveEvent>* events)
{
    QVector<QByteArray> out;
    slave->feed(hex(bytes), nowMs, NetSideNone, &out);
    Iec104SlaveEvent event;
    while (slave->takeEvent(&event)) {
        events->append(event);
    }
    return out;
}

// 子站：STARTDT 与总召唤在同一段里到达；总召唤应答的每个字节；k 窗口排队。
void testSlaveInterrogation()
{
    Iec104SlaveSession slave(name104(), netPort(), 1);
    slave.setTimeoutConfig(timing(100000, 100000, 100000));
    QVector<Iec104SlaveEvent> events;
    QVector<QByteArray> out = slaveFeed(&slave,
                                        "68 04 07 00 00 00"
                                        "68 0E 00 00 00 00 64 01 06 00 01 00 00 00 00 14",
                                        0, &events);
    CHECK(out.size() == 1);
    if (out.size() == 1) {
        CHECK_FRAME(out.at(0), "68 04 0B 00 00 00");
    }
    CHECK(slave.started());
    CHECK(events.size() == 1 && events.at(0).kind == Iec104EventGi && events.at(0).qoi == 20);

    QVector<Iec104SlavePoint> points;
    const quint32 singles[] = {3, 1, 10, 2};
    const bool values[] = {true, true, true, false};
    for (int i = 0; i < 4; ++i) {
        Iec104SlavePoint point;
        point.pointId = singles[i];
        point.kind = Iec104PointSingle;
        point.on = values[i];
        points.append(point);
    }
    Iec104SlavePoint analog;
    analog.pointId = 100;
    analog.kind = Iec104PointShortFloat;
    analog.shortFloat = 1.0f;
    points.append(analog);
    CHECK(slave.answerGeneralInterrogation(20, points, 1, &out) == SessionOk);
    CHECK(out.size() == 5);
    if (out.size() == 5) {
        // 激活确认；单点 1..3 用 SQ=1；单点 10 单独一个 SQ=0；浮点 100；激活终止。N(R) 都是 1。
        CHECK_FRAME(out.at(0), "68 0E 00 00 02 00 64 01 07 00 01 00 00 00 00 14");
        CHECK_FRAME(out.at(1), "68 10 02 00 02 00 01 83 14 00 01 00 01 00 00 01 00 01");
        CHECK_FRAME(out.at(2), "68 0E 04 00 02 00 01 01 14 00 01 00 0A 00 00 01");
        CHECK_FRAME(out.at(3), "68 12 06 00 02 00 0D 01 14 00 01 00 64 00 00 00 00 80 3F 00");
        CHECK_FRAME(out.at(4), "68 0E 08 00 02 00 64 01 0A 00 01 00 00 00 00 14");
    }

    // k=2：5 个 ASDU 先只发 2 个，主站每确认 2 个再发 2 个，激活终止最后一定发出。
    Iec104SlaveSession narrow(name104(), netPort(), 1);
    narrow.setTimeoutConfig(timing(100000, 100000, 100000));
    CHECK(narrow.setWindow(2, 8) == SessionOk);
    events.clear();
    slaveFeed(&narrow, "68 04 07 00 00 00 68 0E 00 00 00 00 64 01 06 00 01 00 00 00 00 14", 0,
              &events);
    CHECK(narrow.answerGeneralInterrogation(20, points, 1, &out) == SessionOk);
    CHECK(out.size() == 2 && narrow.queuedCount() == 3);
    out = slaveFeed(&narrow, "68 04 01 00 04 00", 2, &events);
    CHECK(out.size() == 2 && narrow.queuedCount() == 1);
    out = slaveFeed(&narrow, "68 04 01 00 08 00", 3, &events);
    CHECK(out.size() == 1 && narrow.queuedCount() == 0);
    if (out.size() == 1) {
        CHECK_FRAME(out.at(0), "68 0E 08 00 02 00 64 01 0A 00 01 00 00 00 00 14");
    }
}

// 子站：撤销、遥设、未知类型、未知传送原因、公共地址不对；t2 回 S；STARTDT 不复位序号。
void testSlaveCommands()
{
    Iec104SlaveSession slave(name104(), netPort(), 1);
    slave.setTimeoutConfig(timing(100000, 200, 100000));
    QVector<Iec104SlaveEvent> events;
    slaveFeed(&slave, "68 04 07 00 00 00", 0, &events);

    // 单命令撤销（COT 8），确认用 COT 9，镜像原 ASDU。
    QVector<QByteArray> out
        = slaveFeed(&slave, "68 0E 00 00 00 00 2D 01 08 00 01 00 03 00 00 00", 10, &events);
    CHECK(events.size() == 1 && events.at(0).kind == Iec104EventCommand
          && events.at(0).command.deactivate);
    if (events.size() == 1) {
        CHECK(slave.confirmCommand(events.at(0).command, true, 11, &out) == SessionOk);
        CHECK(out.size() == 1);
        if (out.size() == 1) {
            CHECK_FRAME(out.at(0), "68 0E 00 00 02 00 2D 01 09 00 01 00 03 00 00 00");
        }
    }
    events.clear();

    // 短浮点遥设 12.5，地址 20：交给上层的是遥设，不是分合闸。
    slaveFeed(&slave, "68 12 02 00 02 00 32 01 06 00 01 00 14 00 00 00 00 48 41 00", 20, &events);
    CHECK(events.size() == 1 && events.at(0).command.typeId == C_SE_NC_1
          && events.at(0).command.hasReal && events.at(0).command.realValue == 12.5f
          && events.at(0).command.pointId == 20);
    events.clear();

    // 未知类型 127：COT 44 + P/N。
    out = slaveFeed(&slave, "68 0E 04 00 02 00 7F 01 06 00 01 00 01 00 00 00", 30, &events);
    CHECK(events.isEmpty() && out.size() == 1);
    if (out.size() == 1) {
        CHECK_FRAME(out.at(0), "68 0E 02 00 06 00 7F 01 6C 00 01 00 01 00 00 00");
    }
    // 总召唤用了传送原因 3：COT 45 + P/N。
    out = slaveFeed(&slave, "68 0E 06 00 04 00 64 01 03 00 01 00 00 00 00 14", 40, &events);
    CHECK(out.size() == 1);
    if (out.size() == 1) {
        CHECK_FRAME(out.at(0), "68 0E 04 00 08 00 64 01 6D 00 01 00 00 00 00 14");
    }
    // 公共地址 2：COT 46 + P/N。
    out = slaveFeed(&slave, "68 0E 08 00 06 00 64 01 06 00 02 00 00 00 00 14", 50, &events);
    CHECK(out.size() == 1);
    if (out.size() == 1) {
        CHECK_FRAME(out.at(0), "68 0E 06 00 0A 00 64 01 6E 00 02 00 00 00 00 14");
    }
    CHECK(events.isEmpty());

    // 主站再发一帧，子站没有可捎带的 I 帧：t2 后回 S 帧，N(R)=6。
    slaveFeed(&slave, "68 0E 0A 00 08 00 64 01 06 00 01 00 00 00 00 14", 60, &events);
    events.clear();
    QVector<QByteArray> ticked;
    CHECK(slave.onTick(259, &ticked) == SessionOk && ticked.isEmpty());
    CHECK(slave.onTick(260, &ticked) == SessionOk);
    CHECK(ticked.size() == 1);
    if (ticked.size() == 1) {
        CHECK_FRAME(ticked.at(0), "68 04 01 00 0C 00");
    }

    // STOPDT、STARTDT 不复位序号：之后主站的 N(S)=6 照常接受。
    out = slaveFeed(&slave, "68 04 13 00 00 00", 300, &events);
    CHECK(out.size() == 1 && !slave.started());
    if (out.size() == 1) {
        CHECK_FRAME(out.at(0), "68 04 23 00 00 00");
    }
    slaveFeed(&slave, "68 04 07 00 00 00", 310, &events);
    CHECK(slave.started());
    slaveFeed(&slave, "68 0E 0C 00 08 00 64 01 06 00 01 00 00 00 00 14", 320, &events);
    CHECK(events.size() == 1 && events.at(0).kind == Iec104EventGi && !slave.connectionLost());
}

// 子站 SOE：M_SP_TB_1，时标 2026-11-13 08:04:05.006 UTC（星期五，日字节 0xAD）。
void testSlaveSoe()
{
    Iec104SlaveSession slave(name104(), netPort(), 1);
    QVector<Iec104SlaveEvent> events;
    slaveFeed(&slave, "68 04 07 00 00 00", 0, &events);
    QVector<QByteArray> out;
    CHECK(slave.sendSinglePointTime(
              5, true, QDateTime(QDate(2026, 11, 13), QTime(8, 4, 5, 6), Qt::UTC), 1, &out)
          == SessionOk);
    CHECK(out.size() == 1);
    if (out.size() == 1) {
        CHECK_FRAME(out.at(0),
                    "68 15 00 00 00 00 1E 01 03 00 01 00 05 00 00 01 8E 13 04 08 AD 0B 1A");
    }
}

// 正向隔离：发送方只发（不等 STARTDT、N(R) 恒 0、k 不阻塞、t1/t3 不断链），接收方只收
// （不检查 N(S)、从不发帧、超时只报通信中断）。
void testOneWay()
{
    Iec104SlaveSession sender(name104(), netPort(), 1);
    sender.setTimeoutConfig(timing(1000, 500, 2000));
    sender.setDirection(Iec104SendOnly);
    CHECK(sender.started());
    QVector<Iec104SlavePoint> points;
    for (int i = 1; i <= 3; ++i) {
        Iec104SlavePoint point;
        point.pointId = static_cast<quint32>(i);
        point.on = i != 2;
        points.append(point);
    }
    QVector<QByteArray> out;
    CHECK(sender.answerGeneralInterrogation(20, points, 0, &out) == SessionOk);
    CHECK(out.size() == 3);
    if (out.size() == 3) {
        CHECK_FRAME(out.at(0), "68 0E 00 00 00 00 64 01 07 00 01 00 00 00 00 14");
        CHECK_FRAME(out.at(1), "68 10 02 00 00 00 01 83 14 00 01 00 01 00 00 01 00 01");
        CHECK_FRAME(out.at(2), "68 0E 04 00 00 00 64 01 0A 00 01 00 00 00 00 14");
    }
    // 30 个变化远超 k=12，一个不压；第 30 个的 N(S)=32，控制域 40 00 00 00。
    int sent = 0;
    QByteArray last;
    for (int i = 0; i < 30; ++i) {
        Iec104SlavePoint change;
        change.pointId = 7;
        change.on = (i % 2) == 0;
        CHECK(sender.sendChange(change, 1, &out) == SessionOk);
        sent += out.size();
        if (!out.isEmpty()) {
            last = out.last();
        }
    }
    CHECK(sent == 30);
    CHECK_FRAME(last, "68 0E 40 00 00 00 01 01 03 00 01 00 07 00 00 00");
    // 远超 t1、t3 也不断链、不发 TESTFR；反方向来的字节丢弃，不回任何帧。
    QVector<QByteArray> ticked;
    CHECK(sender.onTick(100000, &ticked) == SessionOk && ticked.isEmpty()
          && !sender.connectionLost());
    sender.feed(hex("68 04 07 00 00 00 68 04 01 00 02 00"), 100001, NetSideNone, &out);
    Iec104SlaveEvent event;
    CHECK(out.isEmpty() && !sender.takeEvent(&event));

    Iec104Session receiver(name104());
    receiver.setCommPort(netPort());
    receiver.setCommonAddress(1);
    receiver.setDirection(Iec104ReceiveOnly);
    receiver.setOneWayTimeoutMs(1000);
    QByteArray frame;
    CHECK(receiver.encodeStartDt(0, &frame) == SessionRejected);
    CHECK(receiver.encodeGeneralInterrogation(20, 6, 0, &frame) == SessionRejected);
    CHECK(receiver.linkState() == LinkStateDown);
    // N(S) 0、5、6：跳号只计数，三帧内容都用；TESTFR 激活不回。
    CHECK(receiver.feed(hex("68 0E 00 00 00 00 01 01 03 00 01 00 01 00 00 01"
                            "68 0E 0A 00 00 00 01 01 03 00 01 00 02 00 00 01"
                            "68 04 43 00 00 00"
                            "68 0E 0C 00 00 00 01 01 03 00 01 00 03 00 00 00"),
                        10)
          == SessionOk);
    int good = 0;
    Iec104Apdu apdu;
    while (receiver.takeApdu(&apdu)) {
        good += apdu.format == Iec104FormatI && apdu.error == SessionOk ? 1 : 0;
    }
    CHECK(good == 3 && receiver.sequenceGaps() == 1);
    CHECK(receiver.linkState() == LinkStateUp && receiver.pullOutgoing().isEmpty());
    const SessionTick quiet = receiver.onTick(1009);
    CHECK(quiet.sendFrames.isEmpty() && quiet.linkState == LinkStateUp);
    const SessionTick lost = receiver.onTick(1010);
    CHECK(lost.sendFrames.isEmpty() && lost.linkState == LinkStateDown);
    receiver.feed(hex("68 0E 0E 00 00 00 01 01 03 00 01 00 04 00 00 01"), 2000);
    CHECK(receiver.linkState() == LinkStateUp);
}

// 双网切换方式：工作侧 A 正常收发，备用侧 B 只按 t3 收发 TESTFR；B 的确认不影响 A；
// B 在 t1 内不确认就判故障，回写 B 侧通道遥信（BYXID 置 0）并要求上层断开重连 B。
void testStandbySupervision()
{
    Iec104Session session(name104());
    CommPortLink port = netPort();
    port.net.PARANETADDRB = QString::fromLatin1("caller-supplied");
    session.setCommPort(port);
    session.setCommonAddress(1);
    session.setTimeoutConfig(timing(300, 100000, 1000));
    DualNetBinding binding;
    binding.doubleNet = 1;
    binding.bDoubleNet = 1;
    binding.protocolsId = 2;
    binding.aYxId = 11;
    binding.bYxId = 12;
    session.setDualNet(binding);
    session.dualNet().takeWrites();
    session.notePathUp(NetSideA, 0);
    session.notePathUp(NetSideB, 0);
    QByteArray frame;
    CHECK(session.encodeStartDt(0, &frame) == SessionOk);
    CHECK(session.feed(hex("68 04 0B 00 00 00"), 0, NetSideA) == SessionOk);
    session.onTick(0);
    // t3 到期：工作侧 A 与备用侧 B 各发一个 TESTFR 激活。
    const SessionTick tested = session.onTick(1000);
    int onB = 0;
    for (int i = 0; i < tested.sendFrames.size(); ++i) {
        if (tested.netSides.at(i) == NetSideB) {
            CHECK_FRAME(tested.sendFrames.at(i), "68 04 43 00 00 00");
            ++onB;
        }
    }
    CHECK(onB == 1);
    // B 的确认只结束 B 的监视，A 照常（A 自己的 TESTFR 也确认掉）。
    CHECK(session.feed(hex("68 04 83 00 00 00"), 1100, NetSideB) == SessionOk);
    CHECK(session.feed(hex("68 04 83 00 00 00"), 1100, NetSideA) == SessionOk);
    CHECK(session.onTick(1500).closeSides.isEmpty());
    // 下一轮 B 不确认：t1（300 ms）后判 B 故障。
    session.onTick(2100);
    session.feed(hex("68 04 83 00 00 00"), 2150, NetSideA);
    const SessionTick dead = session.onTick(2400);
    CHECK(dead.closeSides.size() == 1 && dead.closeSides.at(0) == NetSideB);
    bool bDown = false;
    for (int i = 0; i < dead.yxWrites.size(); ++i) {
        bDown
            = bDown || (dead.yxWrites.at(i).yxSignalId == 12 && dead.yxWrites.at(i).realValue == 0);
    }
    CHECK(bDown);
    CHECK(session.linkState() == LinkStateUp && session.dualNet().active() == NetSideA);
}

// 审查回归：带时标禁止 SQ=1、SOE 保序与越界时标兜底、OA 透传、非法 DCS 拒绝、
// 未请求 STARTDT/STOPDT CON 忽略、被控站 STOPDT 等待未确认 I 帧清空。
void testProtocolFixes()
{
    // 1. Iec104AsduBuilder 拒绝带时标类型使用 SQ=1。
    Iec104AsduBuilder badSq(M_SP_TB_1, Iec104CotSpontaneous, 1, true, Qt::UTC);
    Iec104Object obj;
    obj.pointId = 10;
    obj.infoByte = 1;
    obj.absoluteTime = QDateTime(QDate(2026, 11, 13), QTime(8, 0, 0, 0), Qt::UTC);
    CHECK(!badSq.fits(obj));
    CHECK(!badSq.append(obj));

    // 2. 子站 sendChanges：连续地址的 SOE（M_SP_TB_1）必须用 SQ=0 且按发生顺序发送；非法年份不丢点而置 IV=1。
    Iec104SlaveSession slave(name104(), netPort(), 1);
    slave.setTimeoutConfig(timing(100000, 100000, 100000));
    QVector<Iec104SlaveEvent> events;
    slaveFeed(&slave, "68 04 07 00 00 00", 0, &events);

    QVector<Iec104SlavePoint> soes;
    const quint32 ids[3] = {102, 101, 103};
    for (int i = 0; i < 3; ++i) {
        Iec104SlavePoint pt;
        pt.pointId = ids[i];
        pt.kind = Iec104PointSingle;
        pt.on = (i % 2) == 0;
        pt.hasTime = true;
        pt.time = i == 2 ? QDateTime(QDate(1999, 1, 1), QTime(0, 0, 0), Qt::UTC)
                         : QDateTime(QDate(2026, 11, 13), QTime(8, 0, i, 0), Qt::UTC);
        soes.append(pt);
    }
    QVector<QByteArray> out;
    CHECK(slave.sendChanges(soes, 1794556800000LL, &out) == SessionOk);
    CHECK(out.size() == 1);
    if (out.size() == 1) {
        Iec104Session parser(name104());
        startMaster(&parser, timing(100000, 100000, 100000));
        CHECK(parser.feed(out.at(0), 10) == SessionOk);
        Iec104Apdu apdu;
        CHECK(parser.takeApdu(&apdu));
        CHECK(apdu.error == SessionOk && apdu.typeId == M_SP_TB_1 && !apdu.sequence);
        CHECK(apdu.objects.size() == 3);
        if (apdu.objects.size() == 3) {
            CHECK(apdu.objects.at(0).pointId == 102 && !apdu.objects.at(0).timeInvalid);
            CHECK(apdu.objects.at(1).pointId == 101 && !apdu.objects.at(1).timeInvalid);
            CHECK(apdu.objects.at(2).pointId == 103 && apdu.objects.at(2).timeInvalid);
        }
    }

    // 3. 非法双命令 DCS=0 与 DCS=3 必须直接回否定确认，不得进入事件队列被当成分闸。
    events.clear();
    out = slaveFeed(&slave, "68 0E 00 00 02 00 2E 01 06 05 01 00 0A 00 00 00", 20, &events);
    CHECK(events.isEmpty() && out.size() == 1);
    if (out.size() == 1) {
        // 镜像回否定 ACTCON（0x47）并保留 OA=0x05。
        CHECK_FRAME(out.at(0), "68 0E 02 00 02 00 2E 01 47 05 01 00 0A 00 00 00");
    }
    out = slaveFeed(&slave, "68 0E 02 00 04 00 2E 01 06 05 01 00 0A 00 00 03", 21, &events);
    CHECK(events.isEmpty() && out.size() == 1);
    if (out.size() == 1) {
        CHECK_FRAME(out.at(0), "68 0E 04 00 04 00 2E 01 47 05 01 00 0A 00 00 03");
    }

    // 4. OA 透传：主站带 OA=0x09 发总召唤，应答的 ACTCON、数据、ACTTERM 均回填 OA=0x09。
    events.clear();
    slaveFeed(&slave, "68 0E 04 00 06 00 64 01 06 09 01 00 00 00 00 14", 30, &events);
    CHECK(events.size() == 1 && events.at(0).kind == Iec104EventGi
          && events.at(0).command.originator == 0x09);
    QVector<Iec104SlavePoint> onePt;
    Iec104SlavePoint sp;
    sp.pointId = 1;
    sp.on = true;
    onePt.append(sp);
    CHECK(slave.answerGeneralInterrogation(20, onePt, 31, &out, events.at(0).command.originator)
          == SessionOk);
    CHECK(out.size() == 3);
    if (out.size() == 3) {
        CHECK(static_cast<quint8>(out.at(0).at(9)) == 0x09);
        CHECK(static_cast<quint8>(out.at(1).at(9)) == 0x09);
        CHECK(static_cast<quint8>(out.at(2).at(9)) == 0x09);
    }

    // 5. 被控站有未确认 I 帧时收到 STOPDT ACT：先等待主站 S 帧确认，确认完后才回 STOPDT CON 并停链。
    CHECK(slave.session().unackedCount() == 3);
    out = slaveFeed(&slave, "68 04 13 00 00 00", 40, &events);
    CHECK(out.isEmpty() && slave.started());
    // 确认到 N(R)=6（前 3 帧为 N(S)=0..2，本次 GI 3 帧为 N(S)=3..5），未确认清空，此时立即回 STOPDT CON。
    out = slaveFeed(&slave, "68 04 01 00 0C 00", 41, &events);
    CHECK(out.size() == 1 && !slave.started());
    if (out.size() == 1) {
        CHECK_FRAME(out.at(0), "68 04 23 00 00 00");
    }

    // 6. 未发出 STARTDT ACT / STOPDT ACT 时收到伪造的 CON，忽略且不改链路状态。
    Iec104Session unasked(name104());
    unasked.setCommPort(netPort());
    unasked.setCommonAddress(1);
    unasked.feed(hex("68 04 0B 00 00 00"), 10);
    Iec104Apdu uApdu;
    CHECK(unasked.takeApdu(&uApdu) && uApdu.error == SessionUnexpected);
    CHECK(unasked.linkState() == LinkStateDown);
    startMaster(&unasked, timing(100000, 100000, 100000));
    unasked.feed(hex("68 04 23 00 00 00"), 20);
    CHECK(unasked.takeApdu(&uApdu) && uApdu.error == SessionUnexpected);
    CHECK(unasked.linkState() == LinkStateUp);
}

// 高/低优先级双发送队列：遥控回执、异常镜像、读命令应答、召唤激活确认在 k 窗口受限时插队优先发出，
// 低优先级遥测/遥信风暴打满队列时绝不挤占控制回执，且总召 COT 10 严格排在全部总召数据之后。
void testPriorityQueuePreemption()
{
    Iec104SlaveSession slave(name104(), netPort(), 1);
    slave.setTimeoutConfig(timing(100000, 100000, 100000));
    CHECK(slave.setWindow(2, 8) == SessionOk);
    QVector<Iec104SlaveEvent> events;
    slaveFeed(&slave, "68 04 07 00 00 00", 0, &events);
    CHECK(slave.started());

    // 1. 填满 k=2 窗口，并在低优先级队列里积压 20 帧自发遥测。
    QVector<QByteArray> out;
    int emitted = 0;
    for (int i = 0; i < 22; ++i) {
        Iec104SlavePoint pt;
        pt.pointId = static_cast<quint32>(100 + i);
        pt.kind = Iec104PointShortFloat;
        pt.shortFloat = static_cast<float>(i);
        CHECK(slave.sendChange(pt, 10 + i, &out) == SessionOk);
        emitted += out.size();
    }
    CHECK(emitted == 2);
    CHECK(slave.lowPriorityQueuedCount() == 20 && slave.highPriorityQueuedCount() == 0);
    CHECK(slave.queuedCount() == 20);

    // 2. 在 20 帧低优先级遥测积压下，排入一条遥控确认（ACTCON）和一条遥控终止（ACTTERM）。
    Iec104SlaveCommand cmd;
    cmd.typeId = C_SC_NA_1;
    cmd.pointId = 500;
    cmd.infoByte = 0x01;
    CHECK(slave.confirmCommand(cmd, true, 50, &out) == SessionOk && out.isEmpty());
    CHECK(slave.terminateCommand(cmd, true, 51, &out) == SessionOk && out.isEmpty());
    CHECK(slave.highPriorityQueuedCount() == 2 && slave.lowPriorityQueuedCount() == 20);

    // 主站发 S 帧确认前 2 帧（N(R)=2）：释放的 2 个窗口槽位必须全部先发遥控 ACTCON 与 ACTTERM！
    out = slaveFeed(&slave, "68 04 01 00 04 00", 60, &events);
    CHECK(out.size() == 2);
    CHECK(slave.highPriorityQueuedCount() == 0 && slave.lowPriorityQueuedCount() == 20);
    if (out.size() == 2) {
        // 第 1 帧为 C_SC_NA_1 (0x2D) COT 7，第 2 帧为 C_SC_NA_1 (0x2D) COT 10。
        CHECK(static_cast<quint8>(out.at(0).at(6)) == C_SC_NA_1
              && static_cast<quint8>(out.at(0).at(8)) == Iec104CotActivationCon);
        CHECK(static_cast<quint8>(out.at(1).at(6)) == C_SC_NA_1
              && static_cast<quint8>(out.at(1).at(8)) == Iec104CotActivationTerm);
    }

    // 3. I 帧捎带确认 N(R)=4（释放 2 槽位）且该 I 帧本身公共地址错误（触发高优先级 COT 46 镜像）：
    //    高优先级镜像必须抢占第 1 个空位，第 2 个空位才续发低优先级队列里的遥测。
    out = slaveFeed(&slave, "68 0E 00 00 08 00 64 01 06 00 02 00 00 00 00 14", 70, &events);
    CHECK(out.size() == 2);
    if (out.size() == 2) {
        CHECK(static_cast<quint8>(out.at(0).at(6)) == C_IC_NA_1
              && static_cast<quint8>(out.at(0).at(8))
                     == static_cast<quint8>(Iec104CotUnknownCommonAddress | kIec104CotNegative));
        CHECK(static_cast<quint8>(out.at(1).at(6)) == M_ME_NC_1
              && static_cast<quint8>(out.at(1).at(8)) == Iec104CotSpontaneous);
    }
    CHECK(slave.lowPriorityQueuedCount() == 19);

    // 4. 在仍有 19 帧自发积压时发起总召唤：COT 7 激活确认走高优先级插队最先发出，
    //    而 COT 10 激活终止仍留在低优先级 FIFO 末尾，严格位于全部 COT 20 数据帧之后。
    QVector<Iec104SlavePoint> giPoints;
    Iec104SlavePoint gp;
    gp.pointId = 1;
    gp.kind = Iec104PointSingle;
    gp.on = true;
    giPoints.append(gp);
    CHECK(slave.answerGeneralInterrogation(20, giPoints, 80, &out) == SessionOk && out.isEmpty());
    CHECK(slave.highPriorityQueuedCount() == 1 && slave.lowPriorityQueuedCount() == 21);

    // 逐批确认，记录发出的全部类型与 COT 顺序。
    QVector<int> seenTypes;
    QVector<quint8> seenCots;
    int nr = 6;
    for (int step = 0; step < 15 && slave.queuedCount() > 0; ++step) {
        QByteArray sFrame = hex("68 04 01 00");
        sFrame.append(static_cast<char>((nr << 1) & 0xFF));
        sFrame.append(static_cast<char>((nr >> 7) & 0xFF));
        QVector<QByteArray> batch;
        slave.feed(sFrame, 90 + step, NetSideNone, &batch);
        for (int i = 0; i < batch.size(); ++i) {
            seenTypes.append(static_cast<quint8>(batch.at(i).at(6)));
            seenCots.append(static_cast<quint8>(batch.at(i).at(8)));
        }
        nr += batch.size();
    }
    CHECK(slave.queuedCount() == 0);
    CHECK(seenTypes.size() == 22);
    if (seenTypes.size() == 22) {
        // 第 0 帧必须是插队发出的 GI COT 7 激活确认；倒数第 2 帧为 GI COT 20 数据；最后一帧为 GI COT 10 激活终止。
        CHECK(seenTypes.at(0) == C_IC_NA_1 && seenCots.at(0) == Iec104CotActivationCon);
        CHECK(seenTypes.at(20) == M_SP_NA_1 && seenCots.at(20) == 20);
        CHECK(seenTypes.at(21) == C_IC_NA_1 && seenCots.at(21) == Iec104CotActivationTerm);
    }

    // 5. 低优先级队列打满（8192 帧返回 SessionBusy）时，高优先级遥控确认与单点读应答仍不受影响。
    Iec104SlaveSession storm(name104(), netPort(), 1);
    storm.setTimeoutConfig(timing(100000, 100000, 100000));
    CHECK(storm.setWindow(1, 8) == SessionOk);
    slaveFeed(&storm, "68 04 07 00 00 00", 0, &events);
    Iec104SlavePoint sp;
    sp.pointId = 1;
    sp.kind = Iec104PointSingle;
    sp.on = true;
    // 第 1 帧占满 k=1 窗口，再入 8192 帧打满低优先级队列。
    for (int i = 0; i < 8193; ++i) {
        CHECK(storm.sendChange(sp, 10, &out) == SessionOk);
    }
    CHECK(storm.sendChange(sp, 10, &out) == SessionBusy);
    CHECK(storm.lowPriorityQueuedCount() == 8192);
    // 高优先级独立配额：遥控确认与单点读应答仍成功入队，并在下一次确认时最先发出。
    CHECK(storm.confirmCommand(cmd, true, 11, &out) == SessionOk);
    CHECK(storm.answerRead(sp, 12, &out) == SessionOk);
    CHECK(storm.highPriorityQueuedCount() == 2);
    out = slaveFeed(&storm, "68 04 01 00 02 00", 13, &events);
    CHECK(out.size() == 1 && static_cast<quint8>(out.at(0).at(6)) == C_SC_NA_1
          && static_cast<quint8>(out.at(0).at(8)) == Iec104CotActivationCon);
    out = slaveFeed(&storm, "68 04 01 00 04 00", 14, &events);
    CHECK(out.size() == 1 && static_cast<quint8>(out.at(0).at(6)) == M_SP_NA_1
          && static_cast<quint8>(out.at(0).at(8)) == Iec104CotRequest);
}

void testLargeStreamingGi()
{
    // 1. 超过 kMaxQueuedAsdu(8192) 帧的超大规模总召唤：250000 个分散短浮点约产生 8929 帧 SQ=0 ASDU，
    //    流式总召不得被 8192 上限截断，末帧必须完整发出 COT=10 激活终止。
    Iec104SlaveSession slave(name104(), netPort(), 1);
    slave.setTimeoutConfig(timing(100000, 100000, 100000));
    CHECK(slave.setWindow(12, 8) == SessionOk);
    QVector<Iec104SlaveEvent> events;
    slaveFeed(&slave, "68 04 07 00 00 00", 0, &events);
    CHECK(slave.started());

    const int kPointCount = 250000;
    QVector<Iec104SlavePoint> bigPoints;
    bigPoints.reserve(kPointCount);
    for (int i = 0; i < kPointCount; ++i) {
        Iec104SlavePoint pt;
        pt.pointId = static_cast<quint32>(1 + i * 2);
        pt.kind = Iec104PointShortFloat;
        pt.shortFloat = static_cast<float>(i);
        bigPoints.append(pt);
    }
    QVector<QByteArray> out;
    CHECK(slave.answerGeneralInterrogation(20, bigPoints, 10, &out) == SessionOk);
    CHECK(slave.lowPriorityQueuedCount() > 8192);
    int totalFrames = out.size();
    bool sawActCon = !out.isEmpty() && static_cast<quint8>(out.at(0).at(6)) == C_IC_NA_1
                     && static_cast<quint8>(out.at(0).at(8)) == Iec104CotActivationCon;
    bool sawActTerm = false;
    int nr = totalFrames;
    for (int step = 0; step < 2000 && slave.queuedCount() > 0; ++step) {
        QByteArray sFrame = hex("68 04 01 00");
        const int nrMod = nr & 0x7FFF;
        sFrame.append(static_cast<char>((nrMod << 1) & 0xFF));
        sFrame.append(static_cast<char>((nrMod >> 7) & 0xFF));
        QVector<QByteArray> batch;
        slave.feed(sFrame, 20 + step, NetSideNone, &batch);
        for (int i = 0; i < batch.size(); ++i) {
            if (static_cast<quint8>(batch.at(i).at(6)) == C_IC_NA_1
                && static_cast<quint8>(batch.at(i).at(8)) == Iec104CotActivationTerm) {
                sawActTerm = true;
            }
        }
        totalFrames += batch.size();
        nr += batch.size();
    }
    CHECK(sawActCon);
    CHECK(sawActTerm);
    CHECK(slave.queuedCount() == 0);
    CHECK(totalFrames > 8194);

    // 2. 正向隔离单向发送（Iec104SendOnly）：大总召按轮次节流吐帧（每轮 <= 128 数据帧），
    //    经后续 onTick 平滑送完并最终发出 COT=10 激活终止。
    Iec104SlaveSession sender(name104(), netPort(), 1);
    sender.setDirection(Iec104SendOnly);
    QVector<Iec104SlavePoint> midPoints;
    midPoints.reserve(10000);
    for (int i = 0; i < 10000; ++i) {
        Iec104SlavePoint pt;
        pt.pointId = static_cast<quint32>(1 + i * 2);
        pt.kind = Iec104PointShortFloat;
        pt.shortFloat = static_cast<float>(i);
        midPoints.append(pt);
    }
    QVector<QByteArray> firstBurst;
    CHECK(sender.answerGeneralInterrogation(20, midPoints, 100, &firstBurst) == SessionOk);
    CHECK(firstBurst.size() <= 130 && sender.queuedCount() > 0);
    bool sendOnlyTerm = false;
    for (int tick = 0; tick < 20 && sender.queuedCount() > 0; ++tick) {
        QVector<QByteArray> chunk;
        CHECK(sender.onTick(200 + tick * 100, &chunk) == SessionOk);
        for (int i = 0; i < chunk.size(); ++i) {
            if (static_cast<quint8>(chunk.at(i).at(6)) == C_IC_NA_1
                && static_cast<quint8>(chunk.at(i).at(8)) == Iec104CotActivationTerm) {
                sendOnlyTerm = true;
            }
        }
    }
    CHECK(sendOnlyTerm && sender.queuedCount() == 0);

    // 3. COMM-14 回归：大总召/电度召唤在途（m_lowHeld 已排队数据帧与 COT=10 激活终止帧）时收到 COT=8 停止激活，
    //    必须回 COT=9 停止激活确认并彻底清除排队的 COT=10，严禁后续错发激活终止。
    {
        Iec104SlaveSession cancelGi(name104(), netPort(), 1);
        QVector<Iec104SlaveEvent> events;
        QVector<QByteArray> startOut = slaveFeed(&cancelGi, "68 04 07 00 00 00", 10, &events);
        CHECK(startOut.size() == 1);
        QVector<QByteArray> giBurst;
        CHECK(cancelGi.answerGeneralInterrogation(20, midPoints, 20, &giBurst) == SessionOk);
        CHECK(cancelGi.queuedCount() > 0);
        // 主站下发 C_IC_NA_1 COT=8（停止激活）：NS=0, NR=0
        QVector<QByteArray> deactOut =
            slaveFeed(&cancelGi, "68 0E 00 00 00 00 64 01 08 00 01 00 00 00 00 14", 30, &events);
        bool sawDeactCon = false;
        bool sawSpuriousActTerm = false;
        for (int i = 0; i < deactOut.size(); ++i) {
            if (deactOut.at(i).size() >= 10
                && static_cast<quint8>(deactOut.at(i).at(6)) == C_IC_NA_1) {
                const quint8 cot = static_cast<quint8>(deactOut.at(i).at(8)) & 0x3F;
                if (cot == Iec104CotDeactivationCon) {
                    sawDeactCon = true;
                }
                if (cot == Iec104CotActivationTerm) {
                    sawSpuriousActTerm = true;
                }
            }
        }
        // 继续喂 S 帧确认窗口并排空队列，确认 COT=9 已发出且绝无残留的 COT=10 帧流出。
        int acked = giBurst.size() + deactOut.size();
        for (int round = 0; round < 4 && (cancelGi.queuedCount() > 0 || !sawDeactCon); ++round) {
            QByteArray sAck = hex("68 04 01 00");
            sAck.append(static_cast<char>((acked << 1) & 0xFF));
            sAck.append(static_cast<char>((acked >> 7) & 0xFF));
            QVector<QByteArray> afterAck;
            cancelGi.feed(sAck, 40 + round * 10, NetSideNone, &afterAck);
            if (afterAck.isEmpty()) {
                break;
            }
            acked += afterAck.size();
            for (int i = 0; i < afterAck.size(); ++i) {
                if (afterAck.at(i).size() >= 10
                    && static_cast<quint8>(afterAck.at(i).at(6)) == C_IC_NA_1) {
                    const quint8 cot = static_cast<quint8>(afterAck.at(i).at(8)) & 0x3F;
                    if (cot == Iec104CotDeactivationCon) {
                        sawDeactCon = true;
                    }
                    if (cot == Iec104CotActivationTerm) {
                        sawSpuriousActTerm = true;
                    }
                }
            }
        }
        CHECK(sawDeactCon);
        CHECK(!sawSpuriousActTerm);
        CHECK(cancelGi.queuedCount() == 0);
    }
}

}  // namespace

int main(int argc, char* argv[])
{
    arp::core::Cli cli(kProgram,
                       "用法：arp_protocol_iec104_vectors_check [选项]\n"
                       "按手算字节向量核对 IEC 60870-5-104 主站与子站会话，全部通过返回 0。");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    testMonitorDecoding();
    testBurst();
    testSequenceWrap();
    testSequenceErrors();
    testTimers();
    testSlaveInterrogation();
    testSlaveCommands();
    testSlaveSoe();
    testOneWay();
    testStandbySupervision();
    testProtocolFixes();
    testPriorityQueuePreemption();
    testLargeStreamingGi();
    if (g_fails != 0) {
        std::fprintf(stderr, "%s: %d check(s) failed\n", kProgram, g_fails);
        return 1;
    }
    std::printf("IEC 60870-5-104 vectors ok\n");
    return 0;
}
