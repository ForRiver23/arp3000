// arp_front_iec103_link_check：IEC 60870-5-103 串口通道对「按规约办事」的子站。
// 内存传输两端：A 是通道侧，B 接本文件里的严格子站：
//   - FCB：复位后期待第一个 FCV=1 的帧 FCB 为 1，之后交替；不对就当重复帧，只回上一次的应答、不处理；
//   - 非平衡方式：数据只在召唤时给；总召唤数据和事件是一级数据，应答里 ACD=1 表示还有；
//     二级召唤回类型 9 的三个被测值（FUN 160、INF 148 起）。
// 核对：总召唤后遥信到达（DPI 不确定的品质为 IV）；三个被测值都到达（ER 置 IV、OV 置 OV）；
// 注入一个自发变位后经一级召唤到达，SOE 队列里的时标是子站给的时刻；按端口的总召唤周期（这里 1 秒）
// 再次总召唤；全程没有重复帧。全部通过返回 0。

#include "arp/front/testing/check_config.h"

#include "arp/core/text.h"
#include "arp/front/iec103_port_channel.h"
#include "arp/front/memory_byte_transport.h"
#include "arp/front/port_config.h"
#include "arp/front/rtdb_sink.h"
#include "arp/protocol/iec103_session.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/records.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>
#include <QtCore/QVector>

#include <cmath>
#include <functional>

namespace {

const char kCheckName[] = "arp_front_iec103_link_check";
const quint8 kAddress = 1;
const int kFun = 160;
const int kPollMs = 20;
const int kWaitMs = 5000;
const qint64 kDigitalOn = 4301;
const qint64 kDigitalUnsure = 4302;
const qint64 kDigitalEvent = 4303;
const qint64 kAnalogBase = 5301;
const qint64 kSclAnalog = 5310;
const qint64 kGenericAnalog = 5311;
const qint64 kGenericDigital = 4304;
const qint64 kControlSignal = 7301;
const qint64 kGenericSetpointSignal = 7302;
const int kGenericGroup = 3;
const int kControlInf = 20;
const int kSclInf = 10;
const int kMeasurandInf = 148;

bool pumpUntil(const std::function<bool()>& done, int timeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    while (!done()) {
        if (timer.elapsed() > timeoutMs) {
            return false;
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    return true;
}

bool fail(const QString& step)
{
    arp::front::writeErrorLine(kCheckName, step);
    return false;
}

arp::protocol::ProtocolName iec103Name()
{
    arp::protocol::ProtocolName name;
    name.protocolId = arp::front::kProtocolIdIec103;
    name.protocolName = QString::fromLatin1("IEC 60870-5-103");
    return name;
}

// 类型 1（带时标的遥信）：DPI、CP32（毫秒、分、时）、SIN。
QByteArray digitalAsdu(int inf, quint8 dpi, quint8 cot, const QTime& time)
{
    QByteArray asdu;
    const int ms = time.second() * 1000 + time.msec();
    const char bytes[] = {1, static_cast<char>(0x81), static_cast<char>(cot), static_cast<char>(kAddress),
                          static_cast<char>(kFun), static_cast<char>(inf), static_cast<char>(dpi),
                          static_cast<char>(ms & 0xFF), static_cast<char>(ms >> 8),
                          static_cast<char>(time.minute()), static_cast<char>(time.hour()), 0};
    asdu.append(bytes, sizeof(bytes));
    return asdu;
}

// 类型 9：三个被测值 1000、-1000 带 ER、4095 带 OV（MEA 字 1F40、E0C2、7FF9，小端）。
QByteArray measurandAsdu()
{
    const char bytes[] = {9, 3, 2, static_cast<char>(kAddress), static_cast<char>(kFun),
                          static_cast<char>(kMeasurandInf), 0x40, 0x1F, static_cast<char>(0xC2),
                          static_cast<char>(0xE0), static_cast<char>(0xF9), 0x7F};
    return QByteArray(bytes, sizeof(bytes));
}

QByteArray interrogationEndAsdu()
{
    const char bytes[] = {8, static_cast<char>(0x81), 10, static_cast<char>(kAddress),
                          static_cast<char>(0xFF), 0, 1};
    return QByteArray(bytes, sizeof(bytes));
}

// 严格的 103 子站（非平衡方式），见文件头。
class StrictSecondary {
public:
    StrictSecondary()
        : m_session(iec103Name()), m_class1(), m_last(), m_expectFcb(true), m_duplicates(0), m_interrogations(0)
    {
        arp::protocol::CommPortLink port = arp::front::checkPortFor(0, arp::front::kProtocolIdIec103);
        port.PORTTYPE = arp::protocol::CommPortTypeSerial;
        port.serial.PARAASYNBAUD = 9600;
        port.serial.PARAASYNDATABIT = 8;
        port.serial.PARAASYNSTOPBIT = arp::protocol::SerialStopBitsOne;
        m_session.setCommPort(port);
        m_session.setLinkAddress(kAddress);
        m_session.setCommonAddress(kAddress);
    }

    QVector<QByteArray> reply(const QByteArray& bytes)
    {
        QVector<QByteArray> out;
        m_session.feed(bytes);
        arp::protocol::Iec103Frame frame;
        while (m_session.takeFrame(&frame)) {
            if (frame.error == arp::protocol::SessionOk && frame.prm) {
                m_last = respond(frame);
                out.append(m_last);
            }
        }
        return out;
    }

    void queueEvent(const QByteArray& asdu)
    {
        m_class1.append(asdu);
    }

    int duplicates() const
    {
        return m_duplicates;
    }

    int interrogations() const
    {
        return m_interrogations;
    }

private:
    QByteArray respond(const arp::protocol::Iec103Frame& frame)
    {
        if (frame.functionCode == arp::protocol::Iec103FcReset) {
            m_expectFcb = true;
            m_class1.clear();
            return fixed(arp::protocol::Iec103SecAck);
        }
        if (frame.fcvOrDfc) {
            if (frame.fcbOrAcd != m_expectFcb) {
                ++m_duplicates;
                return m_last;
            }
            m_expectFcb = !m_expectFcb;
        }
        if (frame.functionCode == arp::protocol::Iec103FcUserData
            && frame.typeId == arp::protocol::Iec103GeneralInterrogation) {
            ++m_interrogations;
            const QTime now = QTime::currentTime();
            m_class1.append(digitalAsdu(1, 2, 9, now));
            m_class1.append(digitalAsdu(2, 0, 9, now));
            m_class1.append(interrogationEndAsdu());
            return fixed(arp::protocol::Iec103SecAck);
        }
        if (frame.functionCode == arp::protocol::Iec103FcUserData
            && frame.typeId == arp::protocol::Iec103GeneralCommand) {
            // 一般命令：合闸（dco=2）回 COT 20 肯定认可，分闸（dco=1）回 COT 21 否定认可。
            const quint8 cot = frame.dpi == 2 ? 20 : 21;
            QByteArray asdu = digitalAsdu(frame.inf, static_cast<quint8>(frame.dpi), cot,
                                          QTime::currentTime());
            asdu[11] = static_cast<char>(frame.sinOrRii);
            m_class1.append(asdu);
            return fixed(arp::protocol::Iec103SecAck);
        }
        if (frame.functionCode == arp::protocol::Iec103FcUserData
            && frame.typeId == arp::protocol::Iec103GenericData) {
            // 通用分类写（ASDU 10）：INF=249 预置回 COT=44，INF=250 执行回 COT=40 并同步刷新条目值。
            const quint8 replyCot =
                (frame.inf == arp::protocol::Iec103InfWriteWithConfirm)
                    ? static_cast<quint8>(arp::protocol::Iec103CotGenericWriteCon)
                    : static_cast<quint8>(arp::protocol::Iec103CotGenericWrite);
            QByteArray replyFrame;
            if (m_session.encodeGenericData(frame.inf, replyCot, frame.sinOrRii, frame.genericItems,
                                            &replyFrame)
                == arp::protocol::SessionOk) {
                m_class1.append(replyFrame.mid(6, replyFrame.size() - 8));
            }
            return fixed(arp::protocol::Iec103SecAck);
        }
        if (frame.functionCode == arp::protocol::Iec103FcClass1) {
            if (m_class1.isEmpty()) {
                return fixed(arp::protocol::Iec103SecNoData);
            }
            const QByteArray asdu = m_class1.takeFirst();
            return userData(asdu);
        }
        if (frame.functionCode == arp::protocol::Iec103FcClass2) {
            return userData(measurandAsdu());
        }
        return fixed(arp::protocol::Iec103SecAck);
    }

    quint8 acd() const
    {
        return m_class1.isEmpty() ? 0 : 0x20;
    }

    QByteArray fixed(quint8 functionCode)
    {
        QByteArray frame;
        arp::protocol::Iec103Session::buildFixedFrame(kAddress, static_cast<quint8>(functionCode | acd()),
                                                      &frame);
        return frame;
    }

    QByteArray userData(const QByteArray& asdu)
    {
        QByteArray frame;
        arp::protocol::Iec103Session::buildVariableFrame(
            kAddress, static_cast<quint8>(arp::protocol::Iec103SecUserData | acd()), asdu, &frame);
        return frame;
    }

    arp::protocol::Iec103Session m_session;
    QVector<QByteArray> m_class1;
    QByteArray m_last;
    bool m_expectFcb;
    int m_duplicates;
    int m_interrogations;
};

arp::front::PortConfig portConfig()
{
    arp::front::PortConfig config;
    config.port = arp::front::checkPortFor(0, arp::front::kProtocolIdIec103);
    config.port.PORTTYPE = arp::protocol::CommPortTypeSerial;
    config.port.POLLINGINTV = kPollMs;
    config.port.serial.PARAASYNBAUD = 9600;
    config.port.serial.PARAASYNDATABIT = 8;
    config.port.serial.PARAASYNSTOPBIT = arp::protocol::SerialStopBitsOne;
    config.deviceName = QStringLiteral("synthetic-serial");
    config.kind = arp::front::PortKind::Iec103;
    config.slaveAddress = kAddress;
    config.commonAddress = kAddress;
    config.timeout.ackTimeoutMs = 300;
    config.timeout.retryLimit = 2;
    // 周期总召唤与 IEC 104 同一个键（GIPERIOD），自检用 1 秒。
    config.iec104.giPeriodSec = 1;
    const qint64 digitals[] = {kDigitalOn, kDigitalUnsure, kDigitalEvent};
    for (int i = 0; i < 3; ++i) {
        config.points.append(arp::front::pointBindingOf(arp::protocol::RoleDigital,
                                                        arp::front::PortKind::Iec103, 0, 0, kFun, i + 1,
                                                        digitals[i]));
        config.points.append(arp::front::pointBindingOf(arp::protocol::RoleAnalog,
                                                        arp::front::PortKind::Iec103, 0, 0, kFun,
                                                        kMeasurandInf + i, kAnalogBase + i));
    }
    config.points.append(arp::front::pointBindingOf(arp::protocol::RoleAnalog,
                                                    arp::front::PortKind::Iec103, 0, 0, kFun,
                                                    kSclInf, kSclAnalog));
    config.points.append(arp::front::pointBindingOf(arp::protocol::RoleAnalog,
                                                    arp::front::PortKind::Iec103, 0, 0,
                                                    kGenericGroup, 1, kGenericAnalog));
    config.points.append(arp::front::pointBindingOf(arp::protocol::RoleDigital,
                                                    arp::front::PortKind::Iec103, 0, 0,
                                                    kGenericGroup, 2, kGenericDigital));
    arp::front::ControlBinding ctrl;
    ctrl.ctrlSignalId = kControlSignal;
    ctrl.pointId = arp::front::iec103PointKey(kFun, kControlInf);
    config.controls.append(ctrl);

    arp::front::ControlBinding genSet;
    genSet.ctrlSignalId = kGenericSetpointSignal;
    genSet.targetKind = 1;  // ARPSET
    genSet.pointId = arp::front::iec103PointKey(kGenericGroup, 1);
    genSet.controlType = arp::scada::control_type::SetpointFloat;
    genSet.setpointType = arp::scada::control_type::SetpointFloat;
    genSet.setpointSbo = true;
    config.controls.append(genSet);
    return config;
}

bool digitalIs(qint64 signalId, double value, qint64 status)
{
    arp::rtdb::DigitalValue digital = arp::rtdb::DigitalValue();
    return arp::rtdb::RtdbMng::instance().readYx(signalId, &digital) && digital.REALVALUE == value
           && digital.STATUS == status;
}

bool analogIs(qint64 signalId, double value, qint64 status)
{
    arp::rtdb::AnalogValue analog = arp::rtdb::AnalogValue();
    return arp::rtdb::RtdbMng::instance().readYc(signalId, &analog) && analog.REALVALUE == value
           && analog.STATUS == status;
}

bool checkInterrogationAndMeasurands()
{
    const bool digitals = pumpUntil([]() {
        return digitalIs(kDigitalOn, 1.0, 0) && digitalIs(kDigitalUnsure, 0.0, 0x80);
    }, kWaitMs);
    if (!digitals) {
        return fail(QStringLiteral("总召唤的遥信没有到达，或 DPI 不确定的品质不是 IV"));
    }
    const bool analogs = pumpUntil([]() {
        return analogIs(kAnalogBase, 1000.0, 0) && analogIs(kAnalogBase + 1, -1000.0, 0x80)
               && analogIs(kAnalogBase + 2, 4095.0, 0x01);
    }, kWaitMs);
    if (!analogs) {
        return fail(QStringLiteral("二级数据的三个被测值没有都到达，或码值、品质不对"));
    }
    arp::front::writeStdout(QStringLiteral("iec103 link: GI digitals and three class 2 measurands ok\n"));
    return true;
}

// 自发变位：子站时刻取现在往前 5 秒，SOE 时标要等于它（毫秒）。
bool checkEvent(StrictSecondary* peer)
{
    const QDateTime when = QDateTime::currentDateTime().addSecs(-5);
    peer->queueEvent(digitalAsdu(3, 2, 1, when.time()));
    arp::rtdb::SoeValue soe = arp::rtdb::SoeValue();
    const bool got = pumpUntil([&soe]() {
        return arp::rtdb::RtdbMng::instance().popSoe(&soe) && soe.YXSIGNALID == kDigitalEvent;
    }, kWaitMs);
    if (!got || soe.REALVALUE != 1.0 || soe.CURRENTTIMETAG != when.toMSecsSinceEpoch()) {
        return fail(QStringLiteral("自发变位没有进 SOE 队列，或时标不是子站给的时刻"));
    }
    arp::front::writeStdout(QStringLiteral("iec103 link: spontaneous event reached SOE with device time\n"));
    return true;
}

// 总召唤周期到了再召一次：子站收到的总召唤次数增加。
bool checkPeriodicInterrogation(const StrictSecondary& peer)
{
    const int before = peer.interrogations();
    if (before < 1 || !pumpUntil([&peer, before]() { return peer.interrogations() > before; }, kWaitMs)) {
        return fail(QStringLiteral("总召唤周期到了没有再次总召唤（已收到 %1 次）").arg(peer.interrogations()));
    }
    arp::front::writeStdout(QStringLiteral("iec103 link: periodic general interrogation sent again\n"));
    return true;
}

// 一般命令（ASDU 20）合闸肯定认可（COT 20）与分闸否定认可（COT 21），以及 ASDU 4 浮点短路位置写入遥测。
bool checkCommandAndScl(StrictSecondary* peer, arp::front::Iec103PortChannel* channel)
{
    int result = -1;
    const QMetaObject::Connection conn = QObject::connect(
        channel, &arp::front::PortChannel::controlFinished,
        [&result](qint64, int, int value) { result = value; });
    arp::rtdb::CommandValue cmd = arp::rtdb::CommandValue();
    cmd.CTRLSIGNALID = kControlSignal;
    cmd.CONTROLTYPE = arp::scada::control_type::DoublePoint;
    cmd.OPERTYPE = arp::scada::oper_type::Close;
    cmd.controlStep = arp::scada::control_phase::Executing;
    if (!channel->handleCommand(*channel->findControl(kControlSignal), cmd)
        || !pumpUntil([&result]() { return result >= 0; }, kWaitMs)
        || result != arp::scada::control_result::Success) {
        QObject::disconnect(conn);
        return fail(QStringLiteral("IEC 103 一般命令合闸未得到 COT 20 肯定确认，结果 %1").arg(result));
    }
    result = -1;
    cmd.OPERTYPE = arp::scada::oper_type::Trip;
    if (!channel->handleCommand(*channel->findControl(kControlSignal), cmd)
        || !pumpUntil([&result]() { return result >= 0; }, kWaitMs)
        || result != arp::scada::control_result::Rejected) {
        QObject::disconnect(conn);
        return fail(QStringLiteral("IEC 103 一般命令分闸未得到 COT 21 否定确认，结果 %1").arg(result));
    }
    QObject::disconnect(conn);

    // 注入 ASDU 4（SCL=12.5f）：写入 kSclAnalog。
    const char sclBytes[] = {4, static_cast<char>(0x81), 1, static_cast<char>(kAddress),
                             static_cast<char>(kFun), static_cast<char>(kSclInf),
                             0x00, 0x00, 0x48, 0x41, 0x0C, 0x00, 0x03, 0x00,
                             static_cast<char>(0x8E), 0x13, 0x04, 0x08};
    peer->queueEvent(QByteArray(sclBytes, sizeof(sclBytes)));
    const bool sclOk = pumpUntil([]() {
        arp::rtdb::AnalogValue a = arp::rtdb::AnalogValue();
        return arp::rtdb::RtdbMng::instance().readYc(kSclAnalog, &a)
               && std::fabs(a.REALVALUE - 12.5) < 1e-3 && a.STATUS == 0;
    }, kWaitMs);
    if (!sclOk) {
        return fail(QStringLiteral("IEC 103 ASDU 4 短浮点 SCL 未正确写入遥测"));
    }

    // 通用分类服务（ASDU 10）：SBO 带确认预置（INF=249 -> COT=44）+ 执行写入（INF=250 -> COT=40），
    // 并验证监视方向 ASDU 10 数据集同步刷新通用分类遥测与遥信。
    int genResult = -1;
    const QMetaObject::Connection genConn = QObject::connect(
        channel, &arp::front::PortChannel::controlFinished,
        [&genResult](qint64, int, int value) { genResult = value; });
    const arp::front::ControlBinding* genBinding =
        channel->findControl(1 /* ARPSET */, kGenericSetpointSignal);
    if (genBinding == nullptr) {
        QObject::disconnect(genConn);
        return fail(QStringLiteral("找不到 IEC 103 通用分类遥设绑定"));
    }
    arp::rtdb::CommandValue genCmd = arp::rtdb::CommandValue();
    genCmd.CTRLSIGNALID = kGenericSetpointSignal;
    genCmd.targetKind = 1;
    genCmd.CONTROLTYPE = arp::scada::control_type::SetpointFloat;
    genCmd.OPERTYPE = arp::scada::oper_type::Close;
    genCmd.SETTINGVALUE = 48.75;
    genCmd.controlStep = arp::scada::control_phase::Selected;
    if (!channel->handleCommand(*genBinding, genCmd)
        || !pumpUntil([&genResult]() { return genResult >= 0; }, kWaitMs)
        || genResult != arp::scada::control_result::Success) {
        QObject::disconnect(genConn);
        return fail(
            QStringLiteral("IEC 103 ASDU 10 带确认写预置（INF=249）未成功，结果 %1").arg(genResult));
    }
    genResult = -1;
    genCmd.controlStep = arp::scada::control_phase::Executing;
    if (!channel->handleCommand(*genBinding, genCmd)
        || !pumpUntil([&genResult]() { return genResult >= 0; }, kWaitMs)
        || genResult != arp::scada::control_result::Success) {
        QObject::disconnect(genConn);
        return fail(
            QStringLiteral("IEC 103 ASDU 10 带执行写（INF=250）未成功，结果 %1").arg(genResult));
    }
    QObject::disconnect(genConn);

    arp::protocol::ProtocolName helperName;
    arp::protocol::Iec103Session helper(helperName);
    arp::protocol::CommPortLink helperPort = portConfig().port;
    helper.setCommPort(helperPort);
    helper.setLinkAddress(kAddress);
    helper.setCommonAddress(kAddress);
    QVector<arp::protocol::Iec103GenericItem> monItems;
    monItems.append(arp::protocol::Iec103GenericItem::makeDpi(kGenericGroup, 2, 2));
    QByteArray monFrame;
    if (helper.encodeGenericData(arp::protocol::Iec103InfReadGroupValues,
                                 arp::protocol::Iec103CotGenericRead, 1, monItems, &monFrame)
        == arp::protocol::SessionOk) {
        peer->queueEvent(monFrame.mid(6, monFrame.size() - 8));
    }
    const bool genDataOk = pumpUntil([]() {
        arp::rtdb::AnalogValue ga = arp::rtdb::AnalogValue();
        return arp::rtdb::RtdbMng::instance().readYc(kGenericAnalog, &ga)
               && std::fabs(ga.REALVALUE - 48.75) < 1e-3 && ga.STATUS == 0
               && digitalIs(kGenericDigital, 1.0, 0);
    }, kWaitMs);
    if (!genDataOk) {
        return fail(QStringLiteral("IEC 103 ASDU 10 通用分类遥测/遥信未正确更新实时库"));
    }
    arp::front::writeStdout(QStringLiteral(
        "iec103 link: general command (COT 20/21), ASDU 4 SCL, and ASDU 10 generic SBO/telemetry ok\n"));
    return true;
}

bool runCheck()
{
    arp::rtdb::Capacity capacity;
    capacity.analogPoints = 16;
    capacity.digitalPoints = 16;
    capacity.ycQueue = 64;
    capacity.yxQueue = 64;
    capacity.soeQueue = 64;
    capacity.controlResultQueue = 64;
    if (arp::rtdb::RtdbMng::instance().open(capacity) != arp::rtdb::kOk) {
        return fail(QStringLiteral("无法在进程内建实时库"));
    }
    arp::front::MemoryByteTransport sideA;
    arp::front::MemoryByteTransport sideB;
    arp::front::MemoryByteTransport::pair(&sideA, &sideB);
    StrictSecondary peer;
    QObject::connect(&sideB, &arp::front::ByteTransport::bytesReceived, [&](const QByteArray& bytes) {
        const QVector<QByteArray> replies = peer.reply(bytes);
        for (int i = 0; i < replies.size(); ++i) {
            sideB.write(replies.at(i));
        }
    });
    arp::front::RtdbSink sink(&arp::rtdb::RtdbMng::instance());
    arp::front::Iec103PortChannel channel(portConfig(), &sink);
    channel.setTransports(&sideA, nullptr);
    sideA.open();
    sideB.open();
    QString error;
    if (!channel.start(&error)) {
        return fail(error);
    }
    const bool ok = checkInterrogationAndMeasurands() && checkEvent(&peer)
                    && checkCommandAndScl(&peer, &channel) && checkPeriodicInterrogation(peer);
    channel.stop();
    if (ok && peer.duplicates() != 0) {
        return fail(QStringLiteral("子站收到 %1 个 FCB 没有翻转的重复帧").arg(peer.duplicates()));
    }
    return ok;
}

}  // namespace

int main(int argc, char* argv[])
{
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);
    int exitCode = 0;
    if (!arp::front::parseCheckArguments(kCheckName, "用法：arp_front_iec103_link_check [选项]", &exitCode)) {
        return exitCode;
    }
    if (!runCheck()) {
        return 1;
    }
    arp::front::writeStdout(QStringLiteral("PASS: front iec103 link (FCB, class 1/2 polling, measurands, SOE, periodic GI)\n"));
    return 0;
}
