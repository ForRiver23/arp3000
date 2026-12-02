// arp_front_control_check：遥控下行自检。
// 进程内建实时库，IEC 104 仿真对端应答；通过状态机的阶段写入遥控下行队列（代替 scada），由 ControlDispatcher
// 取出、交给端口通道。依次核对：选择、执行成功；执行超时（对端静默）后选择作废；选择后撤销；
// 命令队列里的操作员请求留给 scada，前置不取。全部通过返回 0。

#include "arp/front/testing/check_config.h"

#include "arp/core/text.h"
#include "arp/front/testing/peer_server.h"

#include "arp/scada/records.h"
#include "arp/front/control_dispatcher.h"
#include "arp/front/iec104_port_channel.h"
#include "arp/front/port_channel.h"
#include "arp/front/rtdb_sink.h"
#include "arp/front/tcp_client_transport.h"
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
// 操作员请求写进命令队列后等这么久，前置不应取走它。
const int kRequestIdleMs = 300;

struct Outcome {
    qint64 ctrlSignalId;
    int controlStep;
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
void drainResults(QVector<Outcome>& outcomes)
{
    rtdb::RtdbMng& db = rtdb::RtdbMng::instance();
    rtdb::ControlResult result;
    while (db.popControlResult(&result)) {
        Outcome outcome;
        outcome.ctrlSignalId = result.CTRLSIGNALID;
        outcome.controlStep = static_cast<int>(result.controlStep);
        outcome.result = static_cast<int>(result.resultCode);
        outcomes.append(outcome);
    }
}

bool expectOutcome(QVector<Outcome>& outcomes, qint64 ctrl, int op, int expected, int waitMs,
                   const char* step)
{
    const auto found = [&outcomes, ctrl, op]() {
        drainResults(outcomes);
        for (int i = 0; i < outcomes.size(); ++i) {
            if (outcomes.at(i).ctrlSignalId == ctrl && outcomes.at(i).controlStep == op) {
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
        if (outcomes.at(i).ctrlSignalId == ctrl && outcomes.at(i).controlStep == op) {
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

// 操作员请求：人机写进命令队列，由 scada 取走。
void writeRequest(rtdb::RtdbMng& db, qint64 ctrl, int op)
{
    rtdb::CommandValue command = rtdb::CommandValue();
    command.CTRLSIGNALID = ctrl;
    command.CONTROLTYPE = arp::scada::control_type::SinglePoint;
    command.OPERTYPE = arp::scada::oper_type::Close;
    command.controlStep = op;
    db.writeCommand(command);
}

// scada 通过状态机后的阶段：写进遥控下行队列。
void writeCommand(rtdb::RtdbMng& db, qint64 ctrl, int op)
{
    rtdb::CommandValue command = rtdb::CommandValue();
    command.CTRLSIGNALID = ctrl;
    command.CONTROLTYPE = arp::scada::control_type::SinglePoint;
    command.OPERTYPE = arp::scada::oper_type::Close;
    command.controlStep = op;
    command.SETTINGVALUE = 1.0;
    db.writeControlDown(command);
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
    capacity.controlResultQueue = 64;
    capacity.controlDownQueue = 64;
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
    QString error;
    if (!channel.start(&error)) {
        writeErrorLine(kControlCheckName, error);
        return false;
    }
    if (!pumpUntil([&channel]() { return channel.linkState() == static_cast<int>(protocol::LinkStateUp); },
                   kLinkWaitMs)) {
        writeErrorLine(kControlCheckName, QStringLiteral("链路没有建立"));
        return false;
    }
    ControlDispatcher dispatcher(&db);
    dispatcher.addChannel(&channel);
    dispatcher.start();

    // 1. 选择、执行成功。
    writeCommand(db, kCtrlA, arp::scada::control_phase::Selected);
    if (!expectOutcome(outcomes, kCtrlA, arp::scada::control_phase::Selected, arp::scada::control_result::Success, kOutcomeWaitMs,
                       "选择")) {
        return false;
    }
    writeCommand(db, kCtrlA, arp::scada::control_phase::Executing);
    if (!expectOutcome(outcomes, kCtrlA, arp::scada::control_phase::Executing, arp::scada::control_result::Success, kOutcomeWaitMs,
                       "执行成功")) {
        return false;
    }

    // 2. 执行超时：对端静默，执行得不到确认，选择随之作废。
    writeCommand(db, kCtrlB, arp::scada::control_phase::Selected);
    if (!expectOutcome(outcomes, kCtrlB, arp::scada::control_phase::Selected, arp::scada::control_result::Success, kOutcomeWaitMs,
                       "选择第二点")) {
        return false;
    }
    server.setSilent(true);
    writeCommand(db, kCtrlB, arp::scada::control_phase::Executing);
    const bool timedOut = expectOutcome(outcomes, kCtrlB, arp::scada::control_phase::Executing,
                                        arp::scada::control_result::Timeout, kSilentWaitMs, "执行超时");
    server.setSilent(false);
    if (!timedOut) {
        return false;
    }
    writeCommand(db, kCtrlB, arp::scada::control_phase::Executing);
    if (!expectOutcome(outcomes, kCtrlB, arp::scada::control_phase::Executing, arp::scada::control_result::NotSelected,
                       kOutcomeWaitMs, "超时后执行被拒绝")) {
        return false;
    }

    // 3. 选择后撤销，撤销后执行被拒绝。
    writeCommand(db, kCtrlA, arp::scada::control_phase::Selected);
    if (!expectOutcome(outcomes, kCtrlA, arp::scada::control_phase::Selected, arp::scada::control_result::Success, kOutcomeWaitMs,
                       "再次选择")) {
        return false;
    }
    writeCommand(db, kCtrlA, arp::scada::control_phase::Cancel);
    if (!expectOutcome(outcomes, kCtrlA, arp::scada::control_phase::Cancel, arp::scada::control_result::Success, kOutcomeWaitMs,
                       "撤销")) {
        return false;
    }
    writeCommand(db, kCtrlA, arp::scada::control_phase::Executing);
    if (!expectOutcome(outcomes, kCtrlA, arp::scada::control_phase::Executing, arp::scada::control_result::NotSelected,
                       kOutcomeWaitMs, "撤销后执行被拒绝")) {
        return false;
    }
    // 4. 操作员请求（命令队列）归 scada 处理，前置不能取走，否则 scada 拿不到、状态机和操作记录都被绕过。
    const int dispatched = dispatcher.dispatchedCount();
    writeRequest(db, kCtrlA, arp::scada::control_phase::Selected);
    pumpUntil([]() { return false; }, kRequestIdleMs);
    rtdb::CommandValue request = rtdb::CommandValue();
    if (!db.popCommand(&request) || request.CTRLSIGNALID != kCtrlA
        || dispatcher.dispatchedCount() != dispatched) {
        writeErrorLine(kControlCheckName, QStringLiteral("前置取走了命令队列里的操作员请求"));
        return false;
    }
    writeStdout(QStringLiteral("操作员请求留给 scada：通过\n"));

    // 5. 未绑定端口的遥控信号：ControlDispatcher 必须立即回写 Rejected，不能静默丢弃。
    const qint64 unknownCtrl = 99999;
    writeCommand(db, unknownCtrl, arp::scada::control_phase::Selected);
    if (!expectOutcome(outcomes, unknownCtrl, arp::scada::control_phase::Selected,
                       arp::scada::control_result::Rejected, kOutcomeWaitMs,
                       "未知遥控立即回写拒绝")) {
        return false;
    }
    dispatcher.stop();

    // 6. P2-2 回归：重新激活前下行队列残留的历史命令必须逐条清空并回写 Rejected，不静默吞掉也不下发。
    const int beforeRestart = dispatcher.dispatchedCount();
    writeCommand(db, kCtrlA, arp::scada::control_phase::Selected);
    dispatcher.start();
    if (!expectOutcome(outcomes, kCtrlA, arp::scada::control_phase::Selected,
                       arp::scada::control_result::Rejected, kOutcomeWaitMs,
                       "启动清理残留命令回写拒绝")) {
        return false;
    }
    if (dispatcher.dispatchedCount() != beforeRestart) {
        writeErrorLine(kControlCheckName, QStringLiteral("启动残留命令被误下发到了装置"));
        return false;
    }

    // 7. P2-3 回归：双机冗余模式下段头角色切为备机时，即使尚未停掉分发器，onPoll 也不得再向装置下发遥控。
    db.publishNodeRole(rtdb::NodeRoleStandby, 1u, rtdb::RtdbMng::monotonicNowMs(), true);
    const int beforeStandby = dispatcher.dispatchedCount();
    writeCommand(db, kCtrlA, arp::scada::control_phase::Selected);
    pumpUntil([]() { return false; }, 200);
    rtdb::CommandValue pending = rtdb::CommandValue();
    if (dispatcher.dispatchedCount() != beforeStandby || !db.popControlDown(&pending)
        || pending.CTRLSIGNALID != kCtrlA) {
        writeErrorLine(kControlCheckName, QStringLiteral("备机角色下 ControlDispatcher 误取走或下发了遥控"));
        return false;
    }
    writeStdout(QStringLiteral("备机角色实时拦截遥控下发：通过\n"));
    dispatcher.stop();
    channel.stop();

    // 8. 双网 SBO 切网作废回归：A 网选择成功后 A 网断开并切往 B 网，原选择状态必须立即清除，
    // 防止跨新链路误发无前置选择的执行报文。
    db.publishNodeRole(rtdb::NodeRoleMaster, 2u, rtdb::RtdbMng::monotonicNowMs(), true);
    PeerServer serverA(PeerServer::Kind::Iec104);
    PeerServer serverB(PeerServer::Kind::Iec104);
    if (!serverA.listen() || !serverB.listen()) {
        writeErrorLine(kControlCheckName, QStringLiteral("无法监听双网回环地址"));
        return false;
    }
    PortConfig dualCfg = config;
    dualCfg.port = checkPortFor(serverA.port(), kCheckIec104ProtocolId);
    dualCfg.port.net.PARANETADDRB = QStringLiteral("127.0.0.1");
    dualCfg.binding.doubleNet = true;
    dualCfg.binding.doubleMainOrMainSlave = 0;
    TcpClientTransport transportA;
    transportA.setEndpoint(QStringLiteral("127.0.0.1"), serverA.port());
    TcpClientTransport transportB;
    transportB.setEndpoint(QStringLiteral("127.0.0.1"), serverB.port());
    Iec104PortChannel dualChannel(dualCfg, &sink);
    dualChannel.setTransports(&transportA, &transportB);
    if (!dualChannel.start(&error)) {
        writeErrorLine(kControlCheckName, error);
        return false;
    }
    if (!pumpUntil(
            [&dualChannel]() {
                return dualChannel.linkState() == static_cast<int>(protocol::LinkStateUp)
                       && dualChannel.netSideState(protocol::NetSideA) == 1
                       && dualChannel.netSideState(protocol::NetSideB) == 1;
            },
            kLinkWaitMs)) {
        writeErrorLine(kControlCheckName, QStringLiteral("双网链路没有建立"));
        return false;
    }
    ControlDispatcher dualDispatcher(&db);
    dualDispatcher.addChannel(&dualChannel);
    dualDispatcher.start();
    // 排空前面遗留的结果队列。
    drainResults(outcomes);
    outcomes.clear();

    const qint64 aBytesBeforeSel = serverA.bytesReceived();
    const qint64 bBytesBeforeSel = serverB.bytesReceived();
    writeCommand(db, kCtrlA, arp::scada::control_phase::Selected);
    if (!expectOutcome(outcomes, kCtrlA, arp::scada::control_phase::Selected,
                       arp::scada::control_result::Success, kOutcomeWaitMs,
                       "双网工作侧选择")) {
        return false;
    }
    // 并发压力下 A/B 两侧回环建链先后不固定，断开实际承载选择报文的工作侧，验证切往对端后原选择作废。
    const bool aWasActive = (serverA.bytesReceived() - aBytesBeforeSel)
                            >= (serverB.bytesReceived() - bBytesBeforeSel);
    PeerServer& activeServer = aWasActive ? serverA : serverB;
    PeerServer& standbyServer = aWasActive ? serverB : serverA;
    const qint64 standbyBytesBefore = standbyServer.bytesReceived();
    activeServer.closeServer();
    if (!pumpUntil(
            [&dualChannel, &standbyServer, standbyBytesBefore]() {
                return standbyServer.bytesReceived() > standbyBytesBefore
                       && dualChannel.linkState() == static_cast<int>(protocol::LinkStateUp);
            },
            kLinkWaitMs)) {
        writeErrorLine(kControlCheckName, QStringLiteral("工作侧断开后未切换到备用侧"));
        return false;
    }
    writeCommand(db, kCtrlA, arp::scada::control_phase::Executing);
    if (!expectOutcome(outcomes, kCtrlA, arp::scada::control_phase::Executing,
                       arp::scada::control_result::NotSelected, kOutcomeWaitMs,
                       "切网后原选择作废拒绝执行")) {
        return false;
    }
    dualDispatcher.stop();
    dualChannel.stop();
    return true;
}

}  // namespace

}  // namespace front
}  // namespace arp

int main(int argc, char* argv[])
{
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);
    int exitCode = 0;
    if (!arp::front::parseCheckArguments("arp_front_control_check", "用法：arp_front_control_check [选项]", &exitCode)) {
        return exitCode;
    }
    if (!arp::front::runCheck()) {
        return 1;
    }
    arp::front::writeStdout(QStringLiteral("PASS: front control check (select, execute, timeout, cancel)\n"));
    return 0;
}
