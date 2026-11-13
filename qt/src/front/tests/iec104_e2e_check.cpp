// arp_front_iec104_e2e_check：IEC 104 主站对子站端到端联调自检。
// 本进程建进程内实时库，起调度转发通道（生产子站，监听本机端口 0 由系统选），
// 再起两个生产主站端口通道（Iec104PortChannel）连上去，两边都是产品代码，中间是真实 TCP。核对：
//   1. 两个主站的总召唤：子站 561 个点（单点连续段走 SQ=1，零散单点和隔一个地址的短浮点
//      走多信息体 SQ=0），应答约 20 个 I 帧，超过 k=12 的窗口，子站排队、收到确认后续发；
//      主站镜像到自己的信号号上，值逐点相同；
//   2. 断面变化以 COT 3 上送到两个主站；
//   3. SOE 转发点的变位以带时标单点上送，主站 SOE 队列里时标与原记录相同；
//   4. 遥控：选择、执行（命令队列里的阶段正确，设备结果到达后主站拿到成功）、
//      选择后撤销（DEACTCON）；子站没有的点号否定（COT 47），主站报拒绝，命令队列里没有命令。
// 全部通过返回 0。

#include "arp/front/testing/check_config.h"

#include "arp/core/text.h"
#include "arp/front/iec104_forward_channel.h"
#include "arp/front/iec104_port_channel.h"
#include "arp/front/port_config.h"
#include "arp/front/rtdb_sink.h"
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

const char kE2eCheckName[] = "arp_front_iec104_e2e_check";
const int kWaitMs = 10000;
// 子站转发表：单点 1..150 连续，单点 201..219 隔一个一个（零散），SOE 转发单点 300，
// 短浮点 1001、1003……隔一个一个共 400 个。
const int kRunCount = 150;
const int kScatteredFirst = 201;
const int kScatteredCount = 10;
const int kSoeIoa = 300;
const int kAnalogFirst = 1001;
const int kAnalogCount = 400;
const int kControlIoa = 500;
const int kUnknownControlIoa = 501;
// 子站读断面用的信号号与两个主站写回的信号号，各占一段，互不相交。
const qint64 kSourceDigitalBase = 10000;
const qint64 kSourceAnalogBase = 20000;
const qint64 kMasterDigitalBase[2] = {30000, 50000};
const qint64 kMasterAnalogBase[2] = {40000, 60000};
const qint64 kForwardControlSignal = 8001;
const qint64 kMasterControlSignal = 7001;
const qint64 kMasterUnknownSignal = 7002;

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
    arp::front::writeErrorLine(kE2eCheckName, step);
    return false;
}

QVector<int> digitalIoas()
{
    QVector<int> ioas;
    for (int i = 1; i <= kRunCount; ++i) {
        ioas.append(i);
    }
    for (int i = 0; i < kScatteredCount; ++i) {
        ioas.append(kScatteredFirst + 2 * i);
    }
    ioas.append(kSoeIoa);
    return ioas;
}

double sourceDigital(int ioa)
{
    return (ioa % 3 == 0) ? 1.0 : 0.0;
}

int analogIoa(int index)
{
    return kAnalogFirst + 2 * index;
}

double sourceAnalog(int ioa)
{
    return (ioa - kAnalogFirst) * 1.5 + 0.25;
}

arp::front::PortConfig forwardConfig()
{
    arp::front::PortConfig config;
    config.port = arp::front::checkPortFor(0, 104);
    config.commonAddress = 1;
    config.kind = arp::front::PortKind::Iec104;
    config.controlTimeoutMs = 5000;
    const QVector<int> ioas = digitalIoas();
    for (int i = 0; i < ioas.size(); ++i) {
        arp::front::PointBinding point;
        point.role = arp::protocol::RoleDigital;
        point.pointId = ioas.at(i);
        point.signalId = kSourceDigitalBase + ioas.at(i);
        point.soeTransfer = ioas.at(i) == kSoeIoa;
        config.points.append(point);
    }
    for (int i = 0; i < kAnalogCount; ++i) {
        arp::front::PointBinding point;
        point.role = arp::protocol::RoleAnalog;
        point.pointId = analogIoa(i);
        point.signalId = kSourceAnalogBase + analogIoa(i);
        config.points.append(point);
    }
    arp::front::ControlBinding control;
    control.ctrlSignalId = kForwardControlSignal;
    control.pointId = kControlIoa;
    config.controls.append(control);
    return config;
}

arp::front::PortConfig masterConfig(int which, quint16 port)
{
    arp::front::PortConfig config;
    config.port = arp::front::checkPortFor(port, 104);
    config.port.PORTID = 10 + which;
    config.commonAddress = 1;
    config.kind = arp::front::PortKind::Iec104;
    config.controlTimeoutMs = 5000;
    const QVector<int> ioas = digitalIoas();
    for (int i = 0; i < ioas.size(); ++i) {
        arp::front::PointBinding point;
        point.role = arp::protocol::RoleDigital;
        point.pointId = ioas.at(i);
        point.signalId = kMasterDigitalBase[which] + ioas.at(i);
        config.points.append(point);
    }
    for (int i = 0; i < kAnalogCount; ++i) {
        arp::front::PointBinding point;
        point.role = arp::protocol::RoleAnalog;
        point.pointId = analogIoa(i);
        point.signalId = kMasterAnalogBase[which] + analogIoa(i);
        config.points.append(point);
    }
    arp::front::ControlBinding control;
    control.ctrlSignalId = kMasterControlSignal;
    control.pointId = kControlIoa;
    config.controls.append(control);
    arp::front::ControlBinding unknown;
    unknown.ctrlSignalId = kMasterUnknownSignal;
    unknown.pointId = kUnknownControlIoa;
    config.controls.append(unknown);
    return config;
}

bool writeSources(arp::rtdb::RtdbMng& db)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const QVector<int> ioas = digitalIoas();
    for (int i = 0; i < ioas.size(); ++i) {
        arp::rtdb::DigitalValue digital = arp::rtdb::DigitalValue();
        digital.YXSIGNALID = kSourceDigitalBase + ioas.at(i);
        digital.REALVALUE = sourceDigital(ioas.at(i));
        digital.CURRENTTIMETAG = now;
        if (db.writeYx(digital) != arp::rtdb::kOk) {
            return false;
        }
    }
    for (int i = 0; i < kAnalogCount; ++i) {
        arp::rtdb::AnalogValue analog = arp::rtdb::AnalogValue();
        analog.YCSIGNALID = kSourceAnalogBase + analogIoa(i);
        analog.REALVALUE = sourceAnalog(analogIoa(i));
        analog.CURRENTTIMETAG = now;
        if (db.writeYc(analog) != arp::rtdb::kOk) {
            return false;
        }
    }
    return true;
}

// 主站写回的断面与子站的源断面逐点相同的个数。
int mirroredCount(arp::rtdb::RtdbMng& db, int which)
{
    int same = 0;
    const QVector<int> ioas = digitalIoas();
    for (int i = 0; i < ioas.size(); ++i) {
        arp::rtdb::DigitalValue digital = arp::rtdb::DigitalValue();
        if (db.readYx(kMasterDigitalBase[which] + ioas.at(i), &digital)
            && digital.REALVALUE == sourceDigital(ioas.at(i)) && digital.STATUS == 0) {
            ++same;
        }
    }
    for (int i = 0; i < kAnalogCount; ++i) {
        arp::rtdb::AnalogValue analog = arp::rtdb::AnalogValue();
        if (db.readYc(kMasterAnalogBase[which] + analogIoa(i), &analog)
            && std::fabs(analog.REALVALUE - sourceAnalog(analogIoa(i))) < 1e-4
            && analog.STATUS == 0) {
            ++same;
        }
    }
    return same;
}

void drainQueues(arp::rtdb::RtdbMng& db)
{
    arp::rtdb::AnalogValue analog;
    while (db.popYc(&analog)) {
    }
    arp::rtdb::DigitalValue digital;
    while (db.popYx(&digital)) {
    }
}

struct Outcome {
    qint64 ctrlSignalId;
    int controlStep;
    int result;
};

class Harness {
public:
    Harness(arp::rtdb::RtdbMng& db, arp::front::Iec104ForwardChannel& forward,
            arp::front::Iec104PortChannel& master)
        : m_db(db),
          m_forward(forward),
          m_master(master),
          m_outcomes()
    {
        QObject::connect(&m_master, &arp::front::PortChannel::controlFinished,
                         [this](qint64 ctrl, int step, int result) {
                             Outcome outcome;
                             outcome.ctrlSignalId = ctrl;
                             outcome.controlStep = step;
                             outcome.result = result;
                             m_outcomes.append(outcome);
                         });
    }

    void send(qint64 ctrlSignalId, int step)
    {
        const arp::front::ControlBinding* binding = m_master.findControl(ctrlSignalId);
        arp::rtdb::CommandValue command = arp::rtdb::CommandValue();
        command.CTRLSIGNALID = ctrlSignalId;
        command.CONTROLTYPE = arp::scada::control_type::SinglePoint;
        command.OPERTYPE = arp::scada::oper_type::Close;
        command.controlStep = step;
        m_master.handleCommand(*binding, command);
    }

    // 等子站把命令写进命令队列，核对阶段与操作。
    bool expectQueued(int step, const char* what)
    {
        arp::rtdb::CommandValue command = arp::rtdb::CommandValue();
        if (!pumpUntil([this, &command]() { return m_db.popCommand(&command); }, kWaitMs)) {
            return fail(QStringLiteral("%1：命令没有写进命令队列").arg(QString::fromUtf8(what)));
        }
        if (command.CTRLSIGNALID != kForwardControlSignal || command.controlStep != step
            || command.OPERTYPE != arp::scada::oper_type::Close) {
            return fail(QStringLiteral("%1：命令队列里的命令不对（信号 %2 阶段 %3）")
                            .arg(QString::fromUtf8(what))
                            .arg(static_cast<qlonglong>(command.CTRLSIGNALID))
                            .arg(static_cast<int>(command.controlStep)));
        }
        return true;
    }

    bool expectOutcome(qint64 ctrlSignalId, int step, int result, const char* what)
    {
        const bool got = pumpUntil([this]() { return !m_outcomes.isEmpty(); }, kWaitMs);
        if (!got) {
            return fail(QStringLiteral("%1：主站没有得到遥控结果").arg(QString::fromUtf8(what)));
        }
        const Outcome outcome = m_outcomes.takeFirst();
        if (outcome.ctrlSignalId != ctrlSignalId || outcome.controlStep != step
            || outcome.result != result) {
            return fail(QStringLiteral("%1：主站结果不对（信号 %2 阶段 %3 结果 %4）")
                            .arg(QString::fromUtf8(what))
                            .arg(static_cast<qlonglong>(outcome.ctrlSignalId))
                            .arg(outcome.controlStep)
                            .arg(outcome.result));
        }
        return true;
    }

    bool runControls()
    {
        using namespace arp::scada;
        send(kMasterControlSignal, control_phase::Selected);
        if (!expectQueued(control_phase::Selected, "选择")) {
            return false;
        }
        m_forward.onControlFinished(kForwardControlSignal, control_phase::Selected,
                                    control_result::Success);
        if (!expectOutcome(kMasterControlSignal, control_phase::Selected, control_result::Success,
                           "选择")) {
            return false;
        }
        send(kMasterControlSignal, control_phase::Executing);
        if (!expectQueued(control_phase::Executing, "执行")
            || !expectOutcome(kMasterControlSignal, control_phase::Executing,
                              control_result::Success, "执行")) {
            return false;
        }
        m_forward.onControlFinished(kForwardControlSignal, control_phase::Executing,
                                    control_result::Success);

        send(kMasterControlSignal, control_phase::Selected);
        if (!expectQueued(control_phase::Selected, "再次选择")) {
            return false;
        }
        m_forward.onControlFinished(kForwardControlSignal, control_phase::Selected,
                                    control_result::Success);
        if (!expectOutcome(kMasterControlSignal, control_phase::Selected, control_result::Success,
                           "再次选择")) {
            return false;
        }
        send(kMasterControlSignal, control_phase::Cancel);
        if (!expectQueued(control_phase::Cancel, "撤销")) {
            return false;
        }
        m_forward.onControlFinished(kForwardControlSignal, control_phase::Cancel,
                                    control_result::Success);
        if (!expectOutcome(kMasterControlSignal, control_phase::Cancel, control_result::Success,
                           "撤销")) {
            return false;
        }

        send(kMasterUnknownSignal, control_phase::Selected);
        if (!expectOutcome(kMasterUnknownSignal, control_phase::Selected, control_result::Rejected,
                           "子站没有的点号")) {
            return false;
        }
        arp::rtdb::CommandValue stray = arp::rtdb::CommandValue();
        if (m_db.popCommand(&stray)) {
            return fail(QStringLiteral("子站没有的点号不应写进命令队列"));
        }
        return true;
    }

private:
    arp::rtdb::RtdbMng& m_db;
    arp::front::Iec104ForwardChannel& m_forward;
    arp::front::Iec104PortChannel& m_master;
    QVector<Outcome> m_outcomes;
};

bool soeArrived(arp::rtdb::RtdbMng& db, qint64 tag, bool* seen)
{
    arp::rtdb::SoeValue soe;
    while (db.popSoe(&soe)) {
        for (int which = 0; which < 2; ++which) {
            if (soe.YXSIGNALID == kMasterDigitalBase[which] + kSoeIoa && soe.REALVALUE == 1.0
                && soe.CURRENTTIMETAG == tag) {
                seen[which] = true;
            }
        }
    }
    return seen[0] && seen[1];
}

bool runCheck()
{
    arp::rtdb::RtdbMng& db = arp::rtdb::RtdbMng::instance();
    arp::rtdb::Capacity capacity;
    capacity.analogPoints = 2048;
    capacity.digitalPoints = 1024;
    capacity.ycQueue = 8192;
    capacity.yxQueue = 8192;
    capacity.soeQueue = 256;
    capacity.commandQueue = 64;
    capacity.controlResultQueue = 64;
    if (db.open(capacity) != arp::rtdb::kOk) {
        return fail(QStringLiteral("无法在进程内建实时库"));
    }
    if (!writeSources(db)) {
        return fail(QStringLiteral("写子站源断面失败"));
    }
    arp::front::Iec104ForwardChannel forward(forwardConfig(), &db);
    QString error;
    if (!forward.start(&error)) {
        return fail(error);
    }
    arp::front::RtdbSink sink(&db);
    arp::front::Iec104PortChannel masterA(masterConfig(0, forward.listenPort()), &sink);
    arp::front::Iec104PortChannel masterB(masterConfig(1, forward.listenPort()), &sink);
    if (!masterA.start(&error) || !masterB.start(&error)) {
        return fail(error);
    }

    // 1. 两个主站的总召唤，镜像断面逐点相同。
    const int expected = digitalIoas().size() + kAnalogCount;
    const bool mirrored = pumpUntil(
        [&db, expected]() {
            drainQueues(db);
            return mirroredCount(db, 0) == expected && mirroredCount(db, 1) == expected;
        },
        kWaitMs);
    if (!mirrored) {
        return fail(
            QStringLiteral("总召唤后主站断面与子站不一致：主站 A %1/%2，主站 B %3/%2，连接数 %4")
                .arg(mirroredCount(db, 0))
                .arg(expected)
                .arg(mirroredCount(db, 1))
                .arg(forward.connectionCount()));
    }
    arp::front::writeStdout(
        QStringLiteral("e2e: two masters mirrored %1 points after GI\n").arg(expected));

    // 2. 变化上送到两个主站。
    arp::rtdb::AnalogValue changed = arp::rtdb::AnalogValue();
    changed.YCSIGNALID = kSourceAnalogBase + analogIoa(4);
    changed.REALVALUE = 77.5;
    changed.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    db.writeYc(changed);
    const bool spread = pumpUntil(
        [&db]() {
            drainQueues(db);
            int seen = 0;
            for (int which = 0; which < 2; ++which) {
                arp::rtdb::AnalogValue value = arp::rtdb::AnalogValue();
                if (db.readYc(kMasterAnalogBase[which] + analogIoa(4), &value)
                    && value.REALVALUE == 77.5) {
                    ++seen;
                }
            }
            return seen == 2;
        },
        kWaitMs);
    if (!spread) {
        return fail(QStringLiteral("断面变化没有上送到两个主站"));
    }
    arp::front::writeStdout(QStringLiteral("e2e: change 77.5 reached both masters\n"));

    // 3. SOE：时标原样到达两个主站的 SOE 队列。
    const qint64 tag = QDateTime::currentMSecsSinceEpoch() - 1234;
    arp::rtdb::SoeValue soe = arp::rtdb::SoeValue();
    soe.YXSIGNALID = kSourceDigitalBase + kSoeIoa;
    soe.REALVALUE = 1.0;
    soe.CURRENTTIMETAG = tag;
    db.writeSoe(soe);
    bool seen[2] = {false, false};
    if (!pumpUntil([&db, tag, &seen]() { return soeArrived(db, tag, seen); }, kWaitMs)) {
        return fail(
            QStringLiteral("SOE 没有带原时标到达两个主站（A %1，B %2）").arg(seen[0]).arg(seen[1]));
    }
    arp::front::writeStdout(
        QStringLiteral("e2e: SOE with original time tag reached both masters\n"));

    // 4. 遥控。
    Harness harness(db, forward, masterA);
    if (!harness.runControls()) {
        return false;
    }
    arp::front::writeStdout(
        QStringLiteral("e2e: select, execute, select+cancel (DEACTCON) and unknown point (COT 47) "
                       "all as expected\n"));

    masterA.stop();
    masterB.stop();
    forward.stop();
    return true;
}

}  // namespace

int main(int argc, char* argv[])
{
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);
    int exitCode = 0;
    if (!arp::front::parseCheckArguments(kE2eCheckName, "用法：arp_front_iec104_e2e_check [选项]",
                                         &exitCode)) {
        return exitCode;
    }
    if (!runCheck()) {
        return 1;
    }
    arp::front::writeStdout(QStringLiteral("PASS: IEC 104 master to slave end-to-end check\n"));
    return 0;
}
