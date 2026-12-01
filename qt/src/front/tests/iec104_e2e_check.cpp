// arp_front_iec104_e2e_check：IEC 104 主站对子站端到端联调自检。
// 本进程建进程内实时库，起调度转发通道（生产子站，监听本机端口 0 由系统选），
// 再起两个生产主站端口通道（Iec104PortChannel）连上去，两边都是产品代码，中间是真实 TCP。核对：
//   1. 两个主站的总召唤：子站 561 个点（单点连续段走 SQ=1，零散单点和隔一个地址的短浮点
//      走多信息体 SQ=0），应答约 20 个 I 帧，超过 k=12 的窗口，子站排队、收到确认后续发；
//      主站镜像到自己的信号号上，值逐点相同；
//   2. 断面变化以 COT 3 上送到两个主站；
//   3. SOE 转发点的变位以带时标单点上送，主站 SOE 队列里时标与原记录相同；
//   4. 遥控：选择、执行（命令队列里的阶段正确，设备结果到达后主站拿到成功）、
//      选择后撤销（DEACTCON）；子站没有的点号否定（COT 47），主站报拒绝，命令队列里没有命令；
//   5. 设点（归一化、标度化、短浮点）与步调节（升、降）经主站下发、子站按约定写进命令队列，
//      值与类型一致；超范围的设定值主站直接否定，不下发；
//   6. 建链后的电能召唤：子站读遥脉断面以 COT 37 应答，主站写进自己的遥脉信号。
// 全部通过返回 0。

#include "arp/front/testing/check_config.h"

#include "arp/core/text.h"
#include "arp/front/iec104_forward_channel.h"
#include "arp/front/iec104_port_channel.h"
#include "arp/front/memory_byte_transport.h"
#include "arp/front/port_config.h"
#include "arp/front/rtdb_sink.h"
#include "arp/protocol/iec104_session.h"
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
// 设点与步调节：点号 600..603 依次是归一化、标度化、短浮点、步调节；子站遥控信号 8600+n，主站 7600+n。
const int kSetpointIoa = 600;
const int kSetpointCount = 4;
// 累计量：点号 25601..25603，子站遥脉信号 70000+点号，主站写回 71000+点号。
const int kCounterIoa = 25601;
const int kCounterCount = 3;
const qint64 kSourcePowerBase = 70000;
const qint64 kMasterPowerBase = 71000;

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

void pumpFor(int ms)
{
    pumpUntil([]() { return false; }, ms);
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
    for (int i = 0; i < kSetpointCount; ++i) {
        arp::front::ControlBinding setpoint;
        setpoint.ctrlSignalId = 8600 + i;
        setpoint.pointId = kSetpointIoa + i;
        config.controls.append(setpoint);
    }
    for (int i = 0; i < kCounterCount; ++i) {
        arp::front::PointBinding counter;
        counter.role = arp::protocol::RolePower;
        counter.pointId = kCounterIoa + i;
        counter.signalId = kSourcePowerBase + kCounterIoa + i;
        config.points.append(counter);
    }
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
    for (int i = 0; i < kSetpointCount; ++i) {
        arp::front::ControlBinding setpoint;
        setpoint.ctrlSignalId = 7600 + i;
        setpoint.pointId = kSetpointIoa + i;
        config.controls.append(setpoint);
    }
    for (int i = 0; i < kCounterCount; ++i) {
        arp::front::PointBinding counter;
        counter.role = arp::protocol::RolePower;
        counter.pointId = kCounterIoa + i;
        counter.signalId = kMasterPowerBase + kCounterIoa + i;
        config.points.append(counter);
    }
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
    for (int i = 0; i < kCounterCount; ++i) {
        arp::rtdb::PowerValue power = arp::rtdb::PowerValue();
        power.YMSIGNALID = kSourcePowerBase + kCounterIoa + i;
        power.REALVALUE = 123456 + i;
        power.CURRENTTIMETAG = now;
        if (db.writePower(power) != arp::rtdb::kOk) {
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
    Harness(arp::rtdb::RtdbMng& db, arp::front::Iec104PortChannel& master)
        : m_db(db),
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
    // 代替 scada 写最近取出的那条命令的结论（带它的请求编号），调度转发按请求编号对上。
    void conclude(int result)
    {
        arp::rtdb::ControlResult conclusion = arp::rtdb::ControlResult();
        conclusion.CTRLSIGNALID = m_lastCommand.CTRLSIGNALID;
        conclusion.controlStep = m_lastCommand.controlStep;
        conclusion.resultCode = result;
        conclusion.source = arp::rtdb::ControlResultSourceScada;
        conclusion.requestId = m_lastCommand.requestId;
        m_db.writeControlResult(conclusion);
    }

    bool expectQueued(int step, const char* what)
    {
        arp::rtdb::CommandValue& command = m_lastCommand;
        command = arp::rtdb::CommandValue();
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

    // 以「直接执行」下发一个设点或步调节，核对子站写进命令队列的记录，以及主站拿到的结果。
    bool runSetpoint(int index, qint64 controlType, qint64 operType, double setting,
                     const char* what)
    {
        arp::rtdb::CommandValue command = arp::rtdb::CommandValue();
        command.CTRLSIGNALID = 7600 + index;
        command.CONTROLTYPE = controlType;
        command.OPERTYPE = operType;
        command.SETTINGVALUE = setting;
        command.controlStep = arp::scada::control_phase::Idle;
        m_master.handleCommand(*m_master.findControl(command.CTRLSIGNALID), command);
        arp::rtdb::CommandValue queued = arp::rtdb::CommandValue();
        if (!pumpUntil([this, &queued]() { return m_db.popCommand(&queued); }, kWaitMs)) {
            return fail(QStringLiteral("%1：没有写进命令队列").arg(QString::fromUtf8(what)));
        }
        if (queued.CTRLSIGNALID != 8600 + index || queued.CONTROLTYPE != controlType
            || queued.OPERTYPE != operType || queued.SETTINGVALUE != setting
            || queued.controlStep != arp::scada::control_phase::Idle) {
            return fail(QStringLiteral("%1：命令队列里的记录不对（类型 %2 操作 %3 阶段 %4 值 %5）")
                            .arg(QString::fromUtf8(what))
                            .arg(static_cast<qlonglong>(queued.CONTROLTYPE))
                            .arg(static_cast<qlonglong>(queued.OPERTYPE))
                            .arg(static_cast<qlonglong>(queued.controlStep))
                            .arg(queued.SETTINGVALUE));
        }
        m_lastCommand = queued;
        conclude(arp::scada::control_result::Success);
        return expectOutcome(7600 + index, arp::scada::control_phase::Idle,
                             arp::scada::control_result::Success, what);
    }

    bool runSetpoints()
    {
        namespace ct = arp::scada::control_type;
        const qint64 close = arp::scada::oper_type::Close;
        if (!runSetpoint(0, ct::SetpointNormalized, close, 0.5, "归一化设点")
            || !runSetpoint(1, ct::SetpointScaled, close, -1234.0, "标度化设点")
            || !runSetpoint(2, ct::SetpointFloat, close, 12.75, "短浮点设点")
            || !runSetpoint(3, ct::RegulatingStep, close, 0.0, "步调节升")
            || !runSetpoint(3, ct::RegulatingStep, arp::scada::oper_type::Trip, 0.0, "步调节降")) {
            return false;
        }
        arp::rtdb::CommandValue command = arp::rtdb::CommandValue();
        command.CTRLSIGNALID = 7600;
        command.CONTROLTYPE = ct::SetpointNormalized;
        command.OPERTYPE = close;
        command.SETTINGVALUE = 1.5;
        command.controlStep = arp::scada::control_phase::Idle;
        m_master.handleCommand(*m_master.findControl(command.CTRLSIGNALID), command);
        if (!expectOutcome(7600, arp::scada::control_phase::Idle,
                           arp::scada::control_result::Rejected, "超范围设点")) {
            return false;
        }
        pumpFor(300);
        arp::rtdb::CommandValue stray = arp::rtdb::CommandValue();
        if (m_db.popCommand(&stray)) {
            return fail(QStringLiteral("超范围设点不应下发"));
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
        conclude(control_result::Success);
        if (!expectOutcome(kMasterControlSignal, control_phase::Selected, control_result::Success,
                           "选择")) {
            return false;
        }
        send(kMasterControlSignal, control_phase::Executing);
        if (!expectQueued(control_phase::Executing, "执行")) {
            return false;
        }
        conclude(control_result::Success);
        if (!expectOutcome(kMasterControlSignal, control_phase::Executing,
                           control_result::Success, "执行")) {
            return false;
        }

        send(kMasterControlSignal, control_phase::Selected);
        if (!expectQueued(control_phase::Selected, "再次选择")) {
            return false;
        }
        conclude(control_result::Success);
        if (!expectOutcome(kMasterControlSignal, control_phase::Selected, control_result::Success,
                           "再次选择")) {
            return false;
        }
        send(kMasterControlSignal, control_phase::Cancel);
        if (!expectQueued(control_phase::Cancel, "撤销")) {
            return false;
        }
        conclude(control_result::Success);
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
    arp::rtdb::CommandValue m_lastCommand = arp::rtdb::CommandValue();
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
    capacity.powerPoints = 64;
    capacity.ymQueue = 256;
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
    Harness harness(db, masterA);
    if (!harness.runControls()) {
        return false;
    }
    arp::front::writeStdout(
        QStringLiteral("e2e: select, execute, select+cancel (DEACTCON) and unknown point (COT 47) "
                       "all as expected\n"));
    if (!harness.runSetpoints()) {
        return false;
    }
    arp::front::writeStdout(
        QStringLiteral("e2e: setpoints (normalized, scaled, float) and step up/down "
                       "queued as sent; out of range rejected\n"));

    // 6. 建链后的电能召唤：主站写回的遥脉与子站源断面相同。
    const bool counted = pumpUntil(
        [&db]() {
            for (int i = 0; i < kCounterCount; ++i) {
                arp::rtdb::PowerValue power = arp::rtdb::PowerValue();
                if (!db.readPower(kMasterPowerBase + kCounterIoa + i, &power)
                    || power.REALVALUE != 123456 + i) {
                    return false;
                }
            }
            return true;
        },
        kWaitMs);
    if (!counted) {
        return fail(QStringLiteral("电能召唤后主站的遥脉与子站不一致"));
    }
    arp::front::writeStdout(
        QStringLiteral("e2e: counter interrogation wrote %1 counters through writeYm\n")
            .arg(kCounterCount));

    masterA.stop();
    masterB.stop();
    forward.stop();

    // 7. 单端口多 COMMADDR 路由防串点防误控 + 总召带时标遥信(COT 20)不产生伪 SOE。
    {
        arp::front::PortConfig multiCfg;
        multiCfg.port = arp::front::checkPortFor(2404, 104);
        multiCfg.kind = arp::front::PortKind::Iec104;
        multiCfg.commonAddress = 1;
        multiCfg.controlTimeoutMs = 1500;
        multiCfg.iec104.giPeriodSec = 0;
        multiCfg.iec104.ciPeriodSec = 0;
        multiCfg.iec104.csPeriodSec = 0;

        arp::front::PointBinding p1;
        p1.role = arp::protocol::RoleDigital;
        p1.pointId = 1001;
        p1.deviceAddress = 1;
        p1.signalId = 9101;
        multiCfg.points.append(p1);
        arp::front::PointBinding p2;
        p2.role = arp::protocol::RoleDigital;
        p2.pointId = 1001;  // 同 IOA 1001，挂在 COMMADDR=2
        p2.deviceAddress = 2;
        p2.signalId = 9102;
        multiCfg.points.append(p2);
        // P1-4 回归：IEC 104 遥测统一工程量换算（归一化按满码 SCOPE 换算，短浮点按变比/偏移换算）。
        arp::front::PointBinding a1;
        a1.role = arp::protocol::RoleAnalog;
        a1.pointId = 3001;
        a1.deviceAddress = 1;
        a1.signalId = 9301;
        a1.analogScale = 120.0;
        a1.analogScope = 32768.0;
        a1.analogPtOrCt = 10.0;
        multiCfg.points.append(a1);
        arp::front::PointBinding a2;
        a2.role = arp::protocol::RoleAnalog;
        a2.pointId = 3002;
        a2.deviceAddress = 1;
        a2.signalId = 9302;
        a2.analogTimesPara = 2.0;
        a2.analogAddPara = 1.0;
        a2.analogPtOrCt = 5.0;
        multiCfg.points.append(a2);

        arp::front::ControlBinding c1;
        c1.ctrlSignalId = 9201;
        c1.pointId = 2001;
        c1.deviceAddress = 1;
        multiCfg.controls.append(c1);
        arp::front::ControlBinding c2;
        c2.ctrlSignalId = 9202;
        c2.pointId = 2001;  // 同 IOA 2001，挂在 COMMADDR=2
        c2.deviceAddress = 2;
        multiCfg.controls.append(c2);

        arp::front::MemoryByteTransport clientSide;
        arp::front::MemoryByteTransport gwSide;
        arp::front::MemoryByteTransport::pair(&clientSide, &gwSide);

        arp::protocol::ProtocolName pname;
        pname.protocolId = 104;
        pname.protocolName = QStringLiteral("IEC 60870-5-104");
        pname.realProtocolId = QStringLiteral("IEC104");
        pname.tagInfo = QStringLiteral("104");
        arp::protocol::Iec104Session gw(pname);
        gw.setCommPort(arp::front::checkPortFor(2404, 104));
        gw.setCommonAddress(1);
        gw.setControlledStation(true);
        gw.setTimeSpec(Qt::LocalTime);

        QVector<quint16> giCas;
        quint16 seenCtrlCa = 0;
        quint32 seenCtrlIoa = 0;
        QObject::connect(&gwSide, &arp::front::ByteTransport::bytesReceived,
                         [&](const QByteArray& bytes) {
                             const qint64 now =
                                 static_cast<qint64>(arp::rtdb::RtdbMng::monotonicNowMs());
                             gw.feed(bytes, now, arp::protocol::NetSideA);
                             const QVector<QByteArray> out = gw.pullOutgoing();
                             for (int i = 0; i < out.size(); ++i) {
                                 gwSide.write(out.at(i));
                             }
                             arp::protocol::Iec104Apdu apdu;
                             while (gw.takeApdu(&apdu)) {
                                 if (apdu.format != arp::protocol::Iec104FormatI) {
                                     continue;
                                 }
                                 if (apdu.typeId == arp::protocol::C_IC_NA_1 && apdu.cot == 6) {
                                     giCas.append(apdu.commonAddress);
                                     arp::protocol::Iec104Object obj;
                                     obj.pointId = 1001;
                                     obj.infoByte = apdu.commonAddress == 1 ? 0x01 : 0x00;
                                     obj.hasTime = true;
                                     obj.absoluteTime = QDateTime::currentDateTime();
                                     QByteArray reply;
                                     if (gw.encodeObjectAt(apdu.commonAddress,
                                                           arp::protocol::M_SP_TB_1, 20, obj, now,
                                                           &reply)
                                         == arp::protocol::SessionOk) {
                                         gwSide.write(reply);
                                     }
                                     if (apdu.commonAddress == 1) {
                                         arp::protocol::Iec104Object normObj;
                                         normObj.pointId = 3001;
                                         normObj.hasInteger = true;
                                         normObj.integerValue = 16384;
                                         normObj.infoByte = 0;
                                         QByteArray normReply;
                                         if (gw.encodeObjectAt(1, arp::protocol::M_ME_NA_1, 20,
                                                               normObj, now, &normReply)
                                             == arp::protocol::SessionOk) {
                                             gwSide.write(normReply);
                                         }
                                         arp::protocol::Iec104Object fltObj;
                                         fltObj.pointId = 3002;
                                         fltObj.hasReal = true;
                                         fltObj.realValue = 10.0f;
                                         fltObj.infoByte = 0;
                                         QByteArray fltReply;
                                         if (gw.encodeObjectAt(1, arp::protocol::M_ME_NC_1, 20,
                                                               fltObj, now, &fltReply)
                                             == arp::protocol::SessionOk) {
                                             gwSide.write(fltReply);
                                         }
                                     }
                                 } else if (apdu.typeId == arp::protocol::C_SC_NA_1
                                            && apdu.cot == 6) {
                                     seenCtrlCa = apdu.commonAddress;
                                     seenCtrlIoa = apdu.pointId;
                                     arp::protocol::Iec104Object obj;
                                     obj.pointId = apdu.pointId;
                                     obj.infoByte = apdu.infoByte;
                                     QByteArray reply;
                                     if (gw.encodeObjectAt(apdu.commonAddress,
                                                           arp::protocol::C_SC_NA_1, 7, obj, now,
                                                           &reply)
                                         == arp::protocol::SessionOk) {
                                         gwSide.write(reply);
                                     }
                                 }
                             }
                         });

        // 清空前面步骤残留的 SOE。
        arp::rtdb::SoeValue staleSoe;
        while (db.popSoe(&staleSoe)) {
        }

        arp::front::Iec104PortChannel multiCh(multiCfg, &sink);
        multiCh.setTransports(&clientSide, nullptr);
        int ctrl2Result = -1;
        QObject::connect(&multiCh, &arp::front::PortChannel::controlFinished,
                         [&ctrl2Result](qint64 id, int, int res) {
                             if (id == 9202) {
                                 ctrl2Result = res;
                             }
                         });
        clientSide.open();
        gwSide.open();
        if (!multiCh.start(&error)) {
            return fail(error);
        }
        const bool multiOk = pumpUntil(
            [&]() {
                arp::rtdb::DigitalValue d1 = arp::rtdb::DigitalValue::empty();
                arp::rtdb::DigitalValue d2 = arp::rtdb::DigitalValue::empty();
                arp::rtdb::AnalogValue eng1 = arp::rtdb::AnalogValue::empty();
                arp::rtdb::AnalogValue eng2 = arp::rtdb::AnalogValue::empty();
                return giCas.contains(1) && giCas.contains(2) && db.readYx(9101, &d1)
                       && db.readYx(9102, &d2) && d1.STATUS == 0 && d2.STATUS == 0
                       && d1.REALVALUE == 1.0 && d2.REALVALUE == 0.0
                       && db.readYc(9301, &eng1) && std::fabs(eng1.REALVALUE - 600.0) < 1e-4
                       && db.readYc(9302, &eng2) && std::fabs(eng2.REALVALUE - 105.0) < 1e-4;
            },
            kWaitMs);
        if (!multiOk) {
            return fail(QStringLiteral("多 COMMADDR 端口总召或按公共地址分流失败"));
        }
        if (db.popSoe(&staleSoe)) {
            return fail(QStringLiteral("总召 COT 20 返回的带时标遥信不应产生伪 SOE"));
        }
        arp::rtdb::CommandValue cmd2 = arp::rtdb::CommandValue::empty();
        cmd2.CTRLSIGNALID = 9202;
        cmd2.CONTROLTYPE = arp::scada::control_type::SinglePoint;
        cmd2.OPERTYPE = arp::scada::oper_type::Close;
        cmd2.controlStep = arp::scada::control_phase::Idle;
        multiCh.handleCommand(*multiCh.findControl(9202), cmd2);
        if (!pumpUntil([&ctrl2Result]() { return ctrl2Result >= 0; }, kWaitMs)
            || ctrl2Result != arp::scada::control_result::Success || seenCtrlCa != 2
            || seenCtrlIoa != 2001) {
            return fail(QStringLiteral("多 COMMADDR 遥控路由到 CA=2 失败（实际 CA=%1 IOA=%2 结果=%3）")
                            .arg(seenCtrlCa)
                            .arg(seenCtrlIoa)
                            .arg(ctrl2Result));
        }
        multiCh.stop();
        arp::front::writeStdout(
            QStringLiteral("e2e: multi-COMMADDR GI/data/control isolation and GI-no-fake-SOE passed\n"));

        // 8. 超过 k(12) 个公共地址的总召排队验证：16 个 CA 挂在同一条 104 端口上，
        // 借助会话发送队列平滑发完，不触发 SessionBusy 导致 5 秒周期反复重来。
        arp::front::PortConfig manyCaCfg;
        manyCaCfg.port = arp::front::checkPortFor(2404, 104);
        manyCaCfg.port.PORTID = 98;
        manyCaCfg.commonAddress = 1;
        manyCaCfg.kind = arp::front::PortKind::Iec104;
        manyCaCfg.controlTimeoutMs = 3000;
        for (int ca = 1; ca <= 16; ++ca) {
            arp::front::PointBinding pt;
            pt.role = arp::protocol::RoleDigital;
            pt.pointId = 1;
            pt.signalId = 95000 + ca;
            pt.deviceAddress = ca;
            manyCaCfg.points.append(pt);
        }
        arp::front::MemoryByteTransport mcClient;
        arp::front::MemoryByteTransport mcServer;
        arp::front::MemoryByteTransport::pair(&mcClient, &mcServer);
        arp::protocol::Iec104Session mcGw(pname);
        mcGw.setCommPort(manyCaCfg.port);
        mcGw.setCommonAddress(1);
        mcGw.setControlledStation(true);
        mcGw.setTimeSpec(Qt::LocalTime);
        QVector<int> seenManyCas;
        QObject::connect(&mcServer, &arp::front::ByteTransport::bytesReceived,
                         [&](const QByteArray& bytes) {
                             const qint64 now = QDateTime::currentMSecsSinceEpoch();
                             mcGw.feed(bytes, now);
                             const QVector<QByteArray> out = mcGw.pullOutgoing();
                             for (int i = 0; i < out.size(); ++i) {
                                 mcServer.write(out.at(i));
                             }
                             arp::protocol::Iec104Apdu apdu;
                             while (mcGw.takeApdu(&apdu)) {
                                 if (apdu.typeId == arp::protocol::C_IC_NA_1 && apdu.cot == 6) {
                                     if (!seenManyCas.contains(apdu.commonAddress)) {
                                         seenManyCas.append(apdu.commonAddress);
                                     }
                                     arp::protocol::Iec104Object ackObj;
                                     ackObj.infoByte = apdu.infoByte;
                                     QByteArray ack;
                                     if (mcGw.encodeObjectAt(apdu.commonAddress,
                                                             arp::protocol::C_IC_NA_1, 7, ackObj,
                                                             now, &ack)
                                         == arp::protocol::SessionOk) {
                                         mcServer.write(ack);
                                     }
                                 }
                             }
                         });
        arp::front::Iec104PortChannel manyCaCh(manyCaCfg, &sink);
        manyCaCh.setTransports(&mcClient, nullptr);
        mcClient.open();
        mcServer.open();
        if (!manyCaCh.start(&error)) {
            return fail(error);
        }
        if (!pumpUntil([&seenManyCas]() { return seenManyCas.size() == 16; }, 3000)) {
            return fail(QStringLiteral("超过 k=12 的 16 个公共地址总召未能在窗口内排发完成（已收 %1/16）")
                            .arg(seenManyCas.size()));
        }
        manyCaCh.stop();
        arp::front::writeStdout(QStringLiteral("e2e: 16-COMMADDR queued GI (>k=12) passed\n"));
    }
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
