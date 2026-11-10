// arp_front_control_check：遥控下行自检。
// 进程内建实时库，IEC 104 仿真对端应答；遥控命令写入命令队列，由 ControlDispatcher 取出、交给端口通道。
// 依次核对：选择、执行成功；执行超时（对端静默）后选择作废；选择后撤销。全部通过返回 0。

#include "check_config.h"
#include "peer_server.h"

#include "arp/front/control_codes.h"
#include "arp/front/control_dispatcher.h"
#include "arp/front/iec104_port_channel.h"
#include "arp/front/port_channel.h"
#include "arp/front/rtdb_sink.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>
#include <QtCore/QVector>

#include <functional>

namespace arp {
namespace front {

namespace {

const char kControlCheckName[] = "arp_front_control_check";
const qint64 kCtrlA = 7001;
const qint64 kCtrlB = 7002;
const int kPointA = 2002;
const int kPointB = 2003;
const int kLinkWaitMs = 5000;
const int kOutcomeWaitMs = 5000;
const int kSilentWaitMs = 3000;
const int kControlTimeoutMs = 1000;

struct Outcome {
    qint64 ctrlSignalId;
    int operType;
    int result;
};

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

// 等待 (ctrl, op) 的结果出现，并核对结果码。
bool expectOutcome(QVector<Outcome>& outcomes, qint64 ctrl, int op, int expected, int waitMs,
                   const char* step)
{
    const auto found = [&outcomes, ctrl, op]() {
        for (int i = 0; i < outcomes.size(); ++i) {
            if (outcomes.at(i).ctrlSignalId == ctrl && outcomes.at(i).operType == op) {
                return true;
            }
        }
        return false;
    };
    if (!pumpUntil(found, waitMs)) {
        writeErrorLine(kControlCheckName, QStringLiteral("%1：没有收到结果").arg(QString::fromUtf8(step)));
        return false;
    }
    for (int i = 0; i < outcomes.size(); ++i) {
        if (outcomes.at(i).ctrlSignalId == ctrl && outcomes.at(i).operType == op) {
            const int actual = outcomes.at(i).result;
            outcomes.remove(i);
            if (actual != expected) {
                writeErrorLine(kControlCheckName,
                               QStringLiteral("%1：结果 %2，应为 %3")
                                   .arg(QString::fromUtf8(step))
                                   .arg(actual)
                                   .arg(expected));
                return false;
            }
            break;
        }
    }
    writeStdout(QStringLiteral("%1：通过\n").arg(QString::fromUtf8(step)));
    return true;
}

void writeCommand(rtdb::RtdbMng& db, qint64 ctrl, int op)
{
    rtdb::CommandValue command;
    command.CTRLSIGNALID = ctrl;
    command.CONTROLTYPE = kControlTypeSingle;
    command.OPERTYPE = op;
    command.SETTINGVALUE = 1.0;
    db.writeCommand(command);
}

bool runCheck()
{
    rtdb::RtdbMng& db = rtdb::RtdbMng::instance();
    rtdb::Capacity capacity;
    capacity.analogPoints = 16;
    capacity.digitalPoints = 16;
    capacity.ycQueue = 64;
    capacity.yxQueue = 64;
    capacity.soeQueue = 64;
    capacity.commandQueue = 64;
    if (db.open(capacity) != rtdb::kOk) {
        writeErrorLine(kControlCheckName, QStringLiteral("无法在进程内建实时库"));
        return false;
    }

    PeerServer server(PeerServer::Kind::Iec104);
    if (!server.listen()) {
        writeErrorLine(kControlCheckName, QStringLiteral("无法监听回环地址"));
        return false;
    }
    PortConfig config;
    config.port = checkPortFor(server.port(), kCheckIec104ProtocolId);
    config.kind = PortKind::Iec104;
    config.commonAddress = kCheckCommonAddress;
    config.controlTimeoutMs = kControlTimeoutMs;
    ControlBinding bindingA;
    bindingA.ctrlSignalId = kCtrlA;
    bindingA.pointId = kPointA;
    config.controls.append(bindingA);
    ControlBinding bindingB;
    bindingB.ctrlSignalId = kCtrlB;
    bindingB.pointId = kPointB;
    config.controls.append(bindingB);

    RtdbSink sink(&db);
    Iec104PortChannel channel(config, &sink);
    QVector<Outcome> outcomes;
    QObject::connect(&channel, &PortChannel::controlFinished,
                     [&outcomes](qint64 ctrl, int op, int result) {
                         Outcome outcome;
                         outcome.ctrlSignalId = ctrl;
                         outcome.operType = op;
                         outcome.result = result;
                         outcomes.append(outcome);
                     });
    QString error;
    if (!channel.start(&error)) {
        writeErrorLine(kControlCheckName, error);
        return false;
    }
    const int up = static_cast<int>(protocol::LinkStateUp);
    if (!pumpUntil([&channel, up]() { return channel.linkState() == up; }, kLinkWaitMs)) {
        writeErrorLine(kControlCheckName, QStringLiteral("链路没有建立"));
        return false;
    }
    ControlDispatcher dispatcher(&db);
    dispatcher.addChannel(&channel);
    dispatcher.start();

    // 1. 选择、执行成功。
    writeCommand(db, kCtrlA, kControlSelect);
    if (!expectOutcome(outcomes, kCtrlA, kControlSelect, kControlResultOk, kOutcomeWaitMs,
                       "选择")) {
        return false;
    }
    writeCommand(db, kCtrlA, kControlExecute);
    if (!expectOutcome(outcomes, kCtrlA, kControlExecute, kControlResultOk, kOutcomeWaitMs,
                       "执行成功")) {
        return false;
    }

    // 2. 执行超时：对端静默，执行得不到确认，选择随之作废。
    writeCommand(db, kCtrlB, kControlSelect);
    if (!expectOutcome(outcomes, kCtrlB, kControlSelect, kControlResultOk, kOutcomeWaitMs,
                       "选择第二点")) {
        return false;
    }
    server.setSilent(true);
    writeCommand(db, kCtrlB, kControlExecute);
    const bool timedOut = expectOutcome(outcomes, kCtrlB, kControlExecute,
                                        kControlResultTimeout, kSilentWaitMs, "执行超时");
    server.setSilent(false);
    if (!timedOut) {
        return false;
    }
    writeCommand(db, kCtrlB, kControlExecute);
    if (!expectOutcome(outcomes, kCtrlB, kControlExecute, kControlResultNotSelected,
                       kOutcomeWaitMs, "超时后执行被拒绝")) {
        return false;
    }

    // 3. 选择后撤销，撤销后执行被拒绝。
    writeCommand(db, kCtrlA, kControlSelect);
    if (!expectOutcome(outcomes, kCtrlA, kControlSelect, kControlResultOk, kOutcomeWaitMs,
                       "再次选择")) {
        return false;
    }
    writeCommand(db, kCtrlA, kControlCancel);
    if (!expectOutcome(outcomes, kCtrlA, kControlCancel, kControlResultOk, kOutcomeWaitMs,
                       "撤销")) {
        return false;
    }
    writeCommand(db, kCtrlA, kControlExecute);
    if (!expectOutcome(outcomes, kCtrlA, kControlExecute, kControlResultNotSelected,
                       kOutcomeWaitMs, "撤销后执行被拒绝")) {
        return false;
    }
    dispatcher.stop();
    return true;
}

}  // namespace

}  // namespace front
}  // namespace arp

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);
    if (!arp::front::runCheck()) {
        return 1;
    }
    arp::front::writeStdout(QStringLiteral("PASS: front control check (select, execute, timeout, cancel)\n"));
    return 0;
}
