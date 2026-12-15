// arp_front_scheduler_check：端口级双轨控制调度器（Lane M/A 优先级、合并禁区硬拦截、多机公平轮询、
// 人工让权窗口、同值抑制与周期刷新、RMW 寄存器区间锁、轮询公平退让）及 Modbus TCP 端到端排队/邮箱回执自检。

#include "arp/front/control_dispatcher.h"
#include "arp/front/control_scheduler.h"
#include "arp/front/memory_byte_transport.h"
#include "arp/front/modbus_tcp_port_channel.h"
#include "arp/front/rtdb_sink.h"
#include "arp/protocol/modbus_tcp_session.h"
#include "arp/scada/records.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>
#include <QtCore/QTimer>
#include <QtNetwork/QHostAddress>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {

using arp::front::AutoAckNotice;
using arp::front::ControlBinding;
using arp::front::ControlDispatcher;
using arp::front::ControlKey;
using arp::front::ControlScheduler;
using arp::front::ControlSchedulerConfig;
using arp::front::MemoryByteTransport;
using arp::front::ModbusControlKind;
using arp::front::ModbusTcpPortChannel;
using arp::front::PortConfig;
using arp::front::PortKind;
using arp::front::RtdbSink;
using arp::front::ScheduledCommand;
using arp::rtdb::AutoSetpointRequest;
using arp::rtdb::AutoSetpointResponse;
using arp::rtdb::CommandValue;
using arp::rtdb::RtdbMng;

const char kProgramName[] = "arp_front_scheduler_check";
const char kProgramVersion[] = "2.01beta";

int g_checks = 0;
int g_failed = 0;

void expectTrue(bool cond, const char* name)
{
    g_checks += 1;
    if (!cond) {
        std::fprintf(stderr, "%s: FAIL %s\n", kProgramName, name);
        g_failed += 1;
    }
}

void expectEq(long long actual, long long expected, const char* name)
{
    g_checks += 1;
    if (actual != expected) {
        std::fprintf(stderr, "%s: FAIL %s actual=%lld expected=%lld\n", kProgramName, name,
                     actual, expected);
        g_failed += 1;
    }
}

void expectNear(double actual, double expected, const char* name)
{
    g_checks += 1;
    if (std::fabs(actual - expected) > 1e-6) {
        std::fprintf(stderr, "%s: FAIL %s actual=%.6f expected=%.6f\n", kProgramName, name,
                     actual, expected);
        g_failed += 1;
    }
}

template <typename Pred>
bool pumpUntil(Pred pred, int timeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    while (true) {
        if (pred()) {
            return true;
        }
        if (timer.elapsed() >= timeoutMs) {
            return false;
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
}

ControlBinding makeBinding(int targetKind, qint64 id, qint64 unitId, int controlType,
                           ModbusControlKind modbusKind = ModbusControlKind::Legacy)
{
    ControlBinding cb;
    cb.targetKind = targetKind;
    cb.ctrlSignalId = id;
    cb.unitId = unitId;
    cb.pointId = static_cast<int>(id % 1000);
    cb.controlType = controlType;
    cb.setpointType = arp::scada::control_type::SetpointFloat;
    cb.modbusKind = modbusKind;
    return cb;
}

AutoSetpointRequest makeAutoReq(int targetKind, qint64 id, double val, quint64 seq,
                                quint32 epoch = 1,
                                quint16 prio = arp::rtdb::AutoPriorityNormal,
                                quint16 flags = arp::rtdb::AutoFlagNone,
                                qint64 validUntil = 0)
{
    AutoSetpointRequest req = AutoSetpointRequest::empty();
    req.targetKind = targetKind;
    req.targetId = id;
    req.value = val;
    req.CONTROLTYPE = -1;
    req.reqSeq = seq;
    req.issuerEpoch = epoch;
    req.priority = prio;
    req.flags = flags;
    req.validUntilMonoMs = validUntil;
    return req;
}

void checkSchedulerUnitRules()
{
    ControlSchedulerConfig cfg;
    cfg.ctrlBurst = 4;
    cfg.pollGuardMs = 1000;
    cfg.manualHoldMs = 60000;
    cfg.ctrlQueueLimit = 4;
    ControlScheduler sched(cfg);

    // 1. 合并禁区硬拦截：单/双点/线圈/Legacy单寄存器/升降步/YK/YKB 全拒；ARPSET / YT / YTB / 4..6 允许。
    expectTrue(!ControlScheduler::isAutoMergeEligible(
                   makeBinding(0, 1, 1, arp::scada::control_type::SinglePoint), -1),
               "SinglePoint forbidden");
    expectTrue(!ControlScheduler::isAutoMergeEligible(
                   makeBinding(0, 2, 1, arp::scada::control_type::DoublePoint), -1),
               "DoublePoint forbidden");
    expectTrue(!ControlScheduler::isAutoMergeEligible(
                   makeBinding(0, 3, 1, arp::scada::control_type::ModbusCoil), -1),
               "ModbusCoil forbidden");
    expectTrue(!ControlScheduler::isAutoMergeEligible(
                   makeBinding(0, 4, 1, arp::scada::control_type::ModbusRegister), -1),
               "Legacy ModbusRegister forbidden");
    expectTrue(!ControlScheduler::isAutoMergeEligible(
                   makeBinding(0, 5, 1, arp::scada::control_type::RegulatingStep), -1),
               "RegulatingStep forbidden");
    expectTrue(!ControlScheduler::isAutoMergeEligible(
                   makeBinding(1, 6, 1, arp::scada::control_type::SetpointFloat,
                               ModbusControlKind::Yk),
                   6),
               "Modbus YK forbidden even on ARPSET");
    expectTrue(!ControlScheduler::isAutoMergeEligible(
                   makeBinding(1, 7, 1, arp::scada::control_type::SetpointFloat,
                               ModbusControlKind::Ykb),
                   6),
               "Modbus YKB forbidden even on ARPSET");
    expectTrue(ControlScheduler::isAutoMergeEligible(
                   makeBinding(0, 8, 1, arp::scada::control_type::SetpointFloat), -1),
               "RTCONTROL SetpointFloat allowed");
    expectTrue(ControlScheduler::isAutoMergeEligible(
                   makeBinding(0, 9, 1, arp::scada::control_type::ModbusRegister,
                               ModbusControlKind::Yt),
                   -1),
               "Modbus YT allowed");
    expectTrue(ControlScheduler::isAutoMergeEligible(
                   makeBinding(1, 10, 1, arp::scada::control_type::SetpointFloat), -1),
               "ARPSET allowed");

    // 2. 优先级 P0 Manual > P1 AutoFast > P2 AutoNormal + 同目标覆写 + 多机轮转公平。
    const ControlBinding u1a = makeBinding(1, 101, 1, 6);
    const ControlBinding u1b = makeBinding(1, 102, 1, 6);
    const ControlBinding u2a = makeBinding(1, 201, 2, 6);
    const ControlBinding fastB = makeBinding(1, 301, 3, 6);
    const ControlBinding manB = makeBinding(0, 401, 4, 0);

    AutoAckNotice ack;
    bool hasAck = false;
    expectTrue(sched.offerAuto(0, u1a, makeAutoReq(1, 101, 10.0, 1), 1, 1000, &ack, &hasAck),
               "offer u1a v1");
    expectTrue(sched.offerAuto(0, u1a, makeAutoReq(1, 101, 11.0, 2), 1, 1001, &ack, &hasAck),
               "offer u1a v2 coalesces");
    expectTrue(sched.offerAuto(0, u1a, makeAutoReq(1, 101, 12.5, 3), 1, 1002, &ack, &hasAck),
               "offer u1a v3 coalesces");
    expectEq(sched.supersededCount(), 2, "u1a coalesced twice");
    expectTrue(sched.offerAuto(1, u1b, makeAutoReq(1, 102, 20.0, 1), 1, 1003), "offer u1b");
    expectTrue(sched.offerAuto(2, u2a, makeAutoReq(1, 201, 30.0, 1), 1, 1004), "offer u2a");
    expectTrue(sched.offerAuto(3, fastB,
                               makeAutoReq(1, 301, 99.0, 1, 1, arp::rtdb::AutoPriorityFast),
                               1, 1005),
               "offer P1 fast");

    CommandValue manCmd = CommandValue::empty();
    manCmd.CTRLSIGNALID = 401;
    manCmd.CONTROLTYPE = arp::scada::control_type::SinglePoint;
    manCmd.source = arp::rtdb::CommandSourceLocalHmi;
    expectTrue(sched.enqueueManual(manB, manCmd, 1006), "enqueue P0 manual");

    ScheduledCommand out;
    expectTrue(sched.takeNext(1010, 1, &out), "take 1: P0 manual");
    expectTrue(!out.isAuto && out.command.CTRLSIGNALID == 401, "P0 manual preempts all");

    expectTrue(sched.takeNext(1011, 1, &out), "take 2: P1 fast");
    expectTrue(out.isAuto && out.command.CTRLSIGNALID == 301, "P1 fast preempts P2 normal");

    expectTrue(sched.takeNext(1012, 1, &out), "take 3: P2 unit 1 first target (latest coalesced)");
    expectEq(out.command.CTRLSIGNALID, 101, "unit 1 target 101");
    expectNear(out.command.SETTINGVALUE, 12.5, "latest value 12.5 wins");

    expectTrue(sched.takeNext(1013, 1, &out), "take 4: P2 unit 2 fair round-robin");
    expectEq(out.command.CTRLSIGNALID, 201, "unit 2 target 201 interleaved before u1b");

    // 3. 轮询公平：已连续出队 4 条（ctrlBurst=4），pollDue=true 时必须让出 1 次轮询。
    expectTrue(sched.shouldYieldToPoll(true, 1014), "yields to poll at burst=4");
    sched.notePollExecuted(1015);
    expectTrue(!sched.shouldYieldToPoll(true, 1016), "burst reset after poll");

    expectTrue(sched.takeNext(1017, 1, &out), "take 5: P2 unit 1 second target");
    expectEq(out.command.CTRLSIGNALID, 102, "unit 1 target 102");
    // 超过 pollGuardMs=1000 后即便 burst=1 也要让出轮询。
    expectTrue(sched.shouldYieldToPoll(true, 2020), "yields after pollGuardMs=1000");

    // 4. 人工让权窗口：人工写同点后驱逐排队自动遥调并阻塞 60s。
    expectTrue(sched.offerAuto(0, u1a, makeAutoReq(1, 101, 44.0, 4), 1, 3000),
               "queue auto before manual");
    CommandValue manOn101 = CommandValue::empty();
    manOn101.targetKind = arp::rtdb::SetpointTargetArpSet;
    manOn101.CTRLSIGNALID = 101;
    manOn101.CONTROLTYPE = arp::scada::control_type::SetpointFloat;
    manOn101.SETTINGVALUE = 55.0;
    manOn101.source = arp::rtdb::CommandSourceLocalHmi;
    AutoAckNotice evicted;
    bool hasEvicted = false;
    expectTrue(sched.enqueueManual(u1a, manOn101, 3010, &evicted, &hasEvicted),
               "manual on 101 accepted");
    expectTrue(hasEvicted && evicted.response.state == arp::rtdb::AutoHeldByManual,
               "queued auto evicted with AutoHeldByManual");
    expectTrue(!sched.offerAuto(0, u1a, makeAutoReq(1, 101, 45.0, 5), 1, 30000, &ack, &hasAck),
               "auto blocked inside 60s manual hold");
    expectTrue(hasAck && ack.response.state == arp::rtdb::AutoHeldByManual,
               "blocked auto acked AutoHeldByManual");
    expectTrue(sched.offerAuto(0, u1a, makeAutoReq(1, 101, 46.0, 6), 1, 64000, &ack, &hasAck),
               "auto resumes after 60s hold");

    // 5. 同值抑制 vs AutoFlagPeriodicRefresh。
    ControlKey key201(1, 201);
    sched.recordAutoSentResult(key201, 30.0, true);
    expectTrue(!sched.offerAuto(2, u2a, makeAutoReq(1, 201, 30.0, 2), 1, 65000, &ack, &hasAck),
               "same value skipped without refresh flag");
    expectTrue(hasAck && ack.response.state == arp::rtdb::AutoDone,
               "same value returns AutoDone");
    expectTrue(sched.offerAuto(2, u2a,
                               makeAutoReq(1, 201, 30.0, 3, 1, arp::rtdb::AutoPriorityNormal,
                                           arp::rtdb::AutoFlagPeriodicRefresh),
                               1, 65001, &ack, &hasAck),
               "periodic refresh flag forces enqueue");

    // 6. RMW 寄存器区间互斥锁。
    const ControlKey ownerA(0, 901);
    const ControlKey ownerB(0, 902);
    expectTrue(sched.tryLockRegisterRange(1, 100, 2, ownerA), "lock [100,102) ownerA");
    expectTrue(!sched.tryLockRegisterRange(1, 101, 1, ownerB), "overlap [101,102) blocked");
    expectTrue(sched.tryLockRegisterRange(1, 102, 1, ownerB), "adjacent [102,103) allowed");
    expectTrue(sched.tryLockRegisterRange(2, 100, 2, ownerB), "other slave allowed");
    sched.unlockRegisterRange(ownerA);
    expectTrue(sched.tryLockRegisterRange(1, 101, 1, ownerB), "unlocked range acquirable");
    sched.unlockRegisterRange(ownerB);

    // 7. Lane M 队列上限（ctrlQueueLimit=4）检验。
    ControlScheduler smallSched(cfg);
    for (int i = 0; i < 4; ++i) {
        expectTrue(smallSched.enqueueManual(manB, manCmd, 1000 + i), "fill manual queue");
    }
    expectTrue(!smallSched.enqueueManual(manB, manCmd, 1005), "5th manual rejected on full");

    // 8. COMM-12 回归：人工操作（enqueueManual）或断链（clearQueued）后同步清除 m_lastAutoSent，
    //    确保人工让权窗结束后或断链重连后 AGVC 重发与人工改值前相同的设定值不被去重静默吞掉。
    {
        ControlScheduler dedupeSched(cfg);
        const ControlBinding ysBind =
            makeBinding(1, 305, 1, arp::scada::control_type::SetpointFloat);
        const ControlKey ysKey(1, 305);
        dedupeSched.recordAutoSentResult(ysKey, 50.0, true);
        expectTrue(!dedupeSched.offerAuto(0, ysBind, makeAutoReq(1, 305, 50.0, 10), 1, 2000, &ack,
                                          &hasAck),
                   "COMM-12: 未发生人工操作前同值 50.0 正常跳过");

        CommandValue manualOverride = CommandValue::empty();
        manualOverride.targetKind = 1;
        manualOverride.CTRLSIGNALID = 305;
        manualOverride.CONTROLTYPE = arp::scada::control_type::SetpointFloat;
        manualOverride.SETTINGVALUE = 60.0;
        manualOverride.source = arp::rtdb::CommandSourceLocalHmi;
        expectTrue(dedupeSched.enqueueManual(ysBind, manualOverride, 3000),
                   "COMM-12: 人工改设 60.0 入队并打开保持窗");
        ScheduledCommand popped;
        expectTrue(dedupeSched.takeNext(3001, 1, &popped), "COMM-12: 取出人工命令");
        // 保持窗（60000ms）过期后 AGVC 恢复下发原值 50.0，必须被接受入队而非按旧 m_lastAutoSent 吞掉！
        expectTrue(dedupeSched.offerAuto(0, ysBind, makeAutoReq(1, 305, 50.0, 11), 1, 64000, &ack,
                                         &hasAck),
                   "COMM-12: 人工保持窗期满后 AGVC 重发原值 50.0 正常入队下发");
        expectTrue(dedupeSched.takeNext(64001, 1, &popped) && std::fabs(popped.command.SETTINGVALUE - 50.0) < 1e-6,
                   "COMM-12: 出队执行 AGVC 恢复值 50.0");

        dedupeSched.recordAutoSentResult(ysKey, 50.0, true);
        dedupeSched.clearQueued(arp::rtdb::AutoFailed, 65000, nullptr, nullptr);
        expectTrue(dedupeSched.offerAuto(0, ysBind, makeAutoReq(1, 305, 50.0, 12), 1, 65010, &ack,
                                         &hasAck),
                   "COMM-12: 断链 clearQueued 后 AGVC 重发原值 50.0 正常入队下发");
    }
}

void checkLiveModbusBurstAndMailbox()
{
    RtdbMng& db = RtdbMng::instance();
    arp::rtdb::Capacity cap;
    cap.analogPoints = 32;
    cap.digitalPoints = 16;
    cap.powerPoints = 8;
    cap.ycQueue = 64;
    cap.yxQueue = 32;
    cap.soeQueue = 32;
    cap.commandQueue = 32;
    cap.controlResultQueue = 64;
    cap.controlDownQueue = 64;
    cap.ackQueue = 16;
    cap.ymQueue = 16;
    cap.manualQueue = 16;
    cap.autoSetpointSlots = 32;
    cap.virtualDownQueue = 16;
    expectEq(db.open(cap), arp::rtdb::kOk, "open rtdb for live modbus scheduler check");
    db.publishNodeRole(arp::rtdb::NodeRoleMaster, 5u, RtdbMng::monotonicNowMs(), false);

    MemoryByteTransport clientSide;
    MemoryByteTransport peerSide;
    MemoryByteTransport::pair(&clientSide, &peerSide);

    QVector<quint16> writtenValues;
    QVector<quint16> writtenAddrs;
    int slave1Polls = 0;
    int slave2PollAttempts = 0;

    QObject::connect(&peerSide, &MemoryByteTransport::bytesReceived, &peerSide,
                     [&](const QByteArray& bytes) {
                         if (bytes.size() < 12) {
                             return;
                         }
                         const quint16 txId = static_cast<quint16>(
                             (static_cast<quint8>(bytes.at(0)) << 8)
                             | static_cast<quint8>(bytes.at(1)));
                         const quint8 slave = static_cast<quint8>(bytes.at(6));
                         const quint8 fn = static_cast<quint8>(bytes.at(7));
                         if (slave == 2) {
                             slave2PollAttempts += 1;
                             return;  // 模拟 2 号从站离线无应答
                         }
                         if (fn == arp::protocol::ModbusReadHoldingRegisters) {
                             slave1Polls += 1;
                             arp::protocol::ModbusMessage resp;
                             resp.transactionId = txId;
                             resp.slaveAddress = slave;
                             resp.function = arp::protocol::ModbusReadHoldingRegisters;
                             resp.quantity = 1;
                             resp.isResponse = true;
                             resp.registers.append(123);
                             QByteArray wire;
                             if (arp::protocol::ModbusTcpSession::encodeResponse(resp, txId, &wire)
                                 == arp::protocol::SessionOk) {
                                 peerSide.write(wire);
                             }
                         } else if (fn == arp::protocol::ModbusWriteSingleRegister) {
                             const quint16 addr = static_cast<quint16>(
                                 (static_cast<quint8>(bytes.at(8)) << 8)
                                 | static_cast<quint8>(bytes.at(9)));
                             const quint16 val = static_cast<quint16>(
                                 (static_cast<quint8>(bytes.at(10)) << 8)
                                 | static_cast<quint8>(bytes.at(11)));
                             writtenAddrs.append(addr);
                             writtenValues.append(val);
                             // 稍微延迟 8ms 回显，保证后续突发命令在途排队。
                             QTimer::singleShot(8, &peerSide, [bytes, &peerSide]() {
                                 peerSide.write(bytes);
                             });
                         }
                     });

    PortConfig cfg;
    cfg.kind = PortKind::ModbusTcp;
    cfg.port.PORTID = 701;
    cfg.port.IFOPENED = 1;
    cfg.port.PORTTYPE = arp::protocol::CommPortTypeNetwork;
    cfg.port.PORTPROTOCOLID = 502;
    cfg.port.POLLINGINTV = 60;
    cfg.port.net.PARANETADDR = QHostAddress(QHostAddress::LocalHost).toString();
    cfg.port.net.PARANETPORT = 502;
    cfg.slaveAddress = 1;
    cfg.timeout.ackTimeoutMs = 80;
    cfg.timeout.retryLimit = 1;
    cfg.controlTimeoutMs = 2000;
    cfg.manualHoldMs = 100;  // 短让权便于同测试随后测邮箱

    // 两个从站的遥测点：从站 1 在线，从站 2 离线。
    arp::front::PointBinding p1;
    p1.role = arp::protocol::RoleAnalog;
    p1.pointId = 10;
    p1.signalId = 5001;
    p1.deviceAddress = 1;
    cfg.points.append(p1);
    arp::front::PointBinding p2;
    p2.role = arp::protocol::RoleAnalog;
    p2.pointId = 10;
    p2.signalId = 5002;
    p2.deviceAddress = 2;
    cfg.points.append(p2);

    // 1 个手动寄存器控制点 + 1 个 ARPSET 自动遥调点。
    ControlBinding manCb = makeBinding(arp::rtdb::SetpointTargetControl, 8001, 1,
                                       arp::scada::control_type::ModbusRegister);
    manCb.pointId = 200;
    manCb.deviceAddress = 1;
    cfg.controls.append(manCb);

    ControlBinding autoCb = makeBinding(arp::rtdb::SetpointTargetArpSet, 8002, 1,
                                        arp::scada::control_type::SetpointFloat);
    autoCb.pointId = 201;
    autoCb.deviceAddress = 1;
    cfg.controls.append(autoCb);

    RtdbSink sink(&db);
    ModbusTcpPortChannel channel(cfg, &sink);
    channel.setTransports(&clientSide, nullptr);
    QString err;
    expectTrue(channel.start(&err), "start ModbusTcpPortChannel");
    clientSide.open();
    peerSide.open();

    ControlDispatcher dispatcher(&db);
    dispatcher.addChannel(&channel);
    dispatcher.start();

    // 1. 突发 5 条手动控制命令（旧实现第 2..5 条必被 Rejected），现必须全部排入 Lane M 并全部成功！
    for (int i = 1; i <= 5; ++i) {
        CommandValue cmd = CommandValue::empty();
        cmd.targetKind = arp::rtdb::SetpointTargetControl;
        cmd.CTRLSIGNALID = 8001;
        cmd.CONTROLTYPE = arp::scada::control_type::ModbusRegister;
        cmd.OPERTYPE = arp::scada::oper_type::Close;
        cmd.SETTINGVALUE = static_cast<double>(100 + i);
        cmd.controlStep = arp::scada::control_phase::Executing;
        cmd.source = arp::rtdb::CommandSourceLocalHmi;
        expectEq(db.writeControlDown(cmd), arp::rtdb::kOk, "push burst manual cmd");
    }

    int manualSuccess = 0;
    int manualRejected = 0;
    const bool allFiveDone = pumpUntil([&]() {
        arp::rtdb::ControlResult res = arp::rtdb::ControlResult::empty();
        while (db.popControlResult(&res)) {
            if (res.CTRLSIGNALID == 8001) {
                if (res.resultCode == arp::scada::control_result::Success) {
                    manualSuccess += 1;
                } else {
                    manualRejected += 1;
                }
            }
        }
        return manualSuccess + manualRejected >= 5;
    }, 5000);
    expectTrue(allFiveDone, "all 5 burst manual commands completed");
    expectEq(manualSuccess, 5, "all 5 burst manual commands succeeded");
    expectEq(manualRejected, 0, "0 burst manual commands rejected");

    // 2. 连续向自动遥调邮箱高频覆盖写 20 次，验证只写邮箱响应半区、绝对不污染 kQueueControlResult。
    const int writtenBeforeAuto = writtenValues.size();
    for (int i = 1; i <= 20; ++i) {
        std::vector<AutoSetpointRequest> batch;
        batch.push_back(makeAutoReq(arp::rtdb::SetpointTargetArpSet, 8002,
                                    static_cast<double>(500 + i), 0, 5u,
                                    arp::rtdb::AutoPriorityNormal, arp::rtdb::AutoFlagNone,
                                    RtdbMng::monotonicNowMs() + 5000));
        expectEq(db.writeAutoSetpoints(&batch), 1, "write auto setpoint to mailbox");
    }
    const bool autoAcked = pumpUntil([&]() {
        AutoSetpointResponse resp = AutoSetpointResponse::empty();
        return db.readAutoSetpoint(arp::rtdb::SetpointTargetArpSet, 8002, nullptr, &resp)
               && resp.ackReqSeq == 20 && resp.state == arp::rtdb::AutoDone;
    }, 3000);
    expectTrue(autoAcked, "mailbox coalesced 20 writes and acked AutoDone seq=20");
    expectEq(db.controlResultCount(), 0, "Lane A auto setpoint NEVER pollutes kQueueControlResult");
    const int autoFramesSent = writtenValues.size() - writtenBeforeAuto;
    expectTrue(autoFramesSent >= 1 && autoFramesSent <= 4,
               "mailbox coalesced 20 rapid updates into <=4 wire writes");
    expectEq(writtenValues.last(), 520, "final wire value equals latest 520");

    // 3. 验证离线从站 2 触发指数退避后，在线从站 1 继续高速轮询不被拖死。
    const bool slave2BackedOff = pumpUntil([&]() { return slave2PollAttempts >= 1; }, 1500);
    expectTrue(slave2BackedOff, "offline slave 2 attempted once");
    const int s1Before = slave1Polls;
    const int s2Before = slave2PollAttempts;
    pumpUntil([&]() { return slave1Polls >= s1Before + 4; }, 1000);
    expectTrue(slave1Polls >= s1Before + 4, "online slave 1 polled >=4 times during slave 2 backoff");
    expectTrue(slave2PollAttempts - s2Before <= 2,
               "offline slave 2 throttled by exponential backoff");

    dispatcher.stop();
    channel.stop(false);
    db.close();
}

// COMM-03 回归：RTDB 邮箱槽位重排/重建导致缓存 slotIndex 指向其他目标时，
// ControlDispatcher::onAutoPoll() 必须校验 (targetKind, targetId) 匹配，严禁跨目标误控，并重新定位槽位。
void checkAutoSetpointSlotReorderGuard()
{
    RtdbMng& db = RtdbMng::instance();
    arp::rtdb::Capacity cap;
    cap.analogPoints = 16;
    cap.digitalPoints = 8;
    cap.powerPoints = 4;
    cap.ycQueue = 16;
    cap.yxQueue = 16;
    cap.soeQueue = 16;
    cap.commandQueue = 16;
    cap.controlResultQueue = 16;
    cap.controlDownQueue = 16;
    cap.ackQueue = 8;
    cap.ymQueue = 8;
    cap.manualQueue = 8;
    cap.autoSetpointSlots = 8;
    cap.virtualDownQueue = 8;

    // 1. 寻找两个落在同一哈希桶的 ARPSET 目标 ID（在 8 槽开放定址表里必然在几十个 ID 内撞桶）。
    const qint64 idA = 9101;
    qint64 idB = -1;
    int baseSlotA = -1;
    {
        expectEq(db.open(cap), arp::rtdb::kOk, "comm03 probe open A");
        std::vector<AutoSetpointRequest> initA;
        initA.push_back(makeAutoReq(arp::rtdb::SetpointTargetArpSet, idA, 1.0, 0, 1u,
                                    arp::rtdb::AutoPriorityNormal, arp::rtdb::AutoFlagNone,
                                    RtdbMng::monotonicNowMs() + 5000));
        expectEq(db.writeAutoSetpoints(&initA), 1, "comm03 probe write A");
        baseSlotA = db.findAutoSetpointSlot(arp::rtdb::SetpointTargetArpSet, idA);
        db.close();
    }
    expectTrue(baseSlotA >= 0, "comm03 found baseSlotA");
    for (qint64 cand = idA + 1; cand < idA + 500 && idB < 0; ++cand) {
        if (db.open(cap) != arp::rtdb::kOk) {
            break;
        }
        std::vector<AutoSetpointRequest> initCand;
        initCand.push_back(makeAutoReq(arp::rtdb::SetpointTargetArpSet, cand, 1.0, 0, 1u,
                                       arp::rtdb::AutoPriorityNormal, arp::rtdb::AutoFlagNone,
                                       RtdbMng::monotonicNowMs() + 5000));
        if (db.writeAutoSetpoints(&initCand) == 1
            && db.findAutoSetpointSlot(arp::rtdb::SetpointTargetArpSet, cand) == baseSlotA) {
            idB = cand;
        }
        db.close();
    }
    expectTrue(idB > 0, "comm03 found colliding target idB");

    expectEq(db.open(cap), arp::rtdb::kOk, "comm03 open db phase 1");
    db.publishNodeRole(arp::rtdb::NodeRoleMaster, 7u, RtdbMng::monotonicNowMs(), false);

    MemoryByteTransport clientSide;
    MemoryByteTransport peerSide;
    MemoryByteTransport::pair(&clientSide, &peerSide);

    QVector<quint16> regAWrites;
    QVector<quint16> regBWrites;
    const quint16 kRegA = 301;
    const quint16 kRegB = 302;
    QObject::connect(&peerSide, &MemoryByteTransport::bytesReceived, &peerSide,
                     [&](const QByteArray& bytes) {
                         if (bytes.size() < 12) {
                             return;
                         }
                         const quint8 fn = static_cast<quint8>(bytes.at(7));
                         if (fn == arp::protocol::ModbusWriteSingleRegister) {
                             const quint16 addr = static_cast<quint16>(
                                 (static_cast<quint8>(bytes.at(8)) << 8)
                                 | static_cast<quint8>(bytes.at(9)));
                             const quint16 val = static_cast<quint16>(
                                 (static_cast<quint8>(bytes.at(10)) << 8)
                                 | static_cast<quint8>(bytes.at(11)));
                             if (addr == kRegA) {
                                 regAWrites.append(val);
                             } else if (addr == kRegB) {
                                 regBWrites.append(val);
                             }
                             peerSide.write(bytes);
                         }
                     });

    PortConfig cfg;
    cfg.kind = PortKind::ModbusTcp;
    cfg.port.PORTID = 702;
    cfg.port.IFOPENED = 1;
    cfg.port.PORTTYPE = arp::protocol::CommPortTypeNetwork;
    cfg.port.PORTPROTOCOLID = 502;
    cfg.port.net.PARANETADDR = QHostAddress(QHostAddress::LocalHost).toString();
    cfg.port.net.PARANETPORT = 502;
    cfg.slaveAddress = 1;
    cfg.timeout.ackTimeoutMs = 100;
    cfg.timeout.retryLimit = 1;
    cfg.controlTimeoutMs = 2000;

    ControlBinding cbA = makeBinding(arp::rtdb::SetpointTargetArpSet, idA, 1,
                                     arp::scada::control_type::SetpointFloat);
    cbA.pointId = kRegA;
    cbA.deviceAddress = 1;
    cfg.controls.append(cbA);

    ControlBinding cbB = makeBinding(arp::rtdb::SetpointTargetArpSet, idB, 1,
                                     arp::scada::control_type::SetpointFloat);
    cbB.pointId = kRegB;
    cbB.deviceAddress = 1;
    cfg.controls.append(cbB);

    RtdbSink sink(&db);
    ModbusTcpPortChannel channel(cfg, &sink);
    channel.setTransports(&clientSide, nullptr);
    QString err;
    expectTrue(channel.start(&err), "comm03 start channel");
    clientSide.open();
    peerSide.open();

    ControlDispatcher dispatcher(&db);
    dispatcher.addChannel(&channel);
    dispatcher.start();

    // 2. 第一阶段：先写 idA 再写 idB，使 idA 占 baseSlotA、idB 线性探测占下一槽，并让 dispatcher 缓存两者的槽位。
    {
        std::vector<AutoSetpointRequest> initA;
        initA.push_back(makeAutoReq(arp::rtdb::SetpointTargetArpSet, idA, 111.0, 0, 7u,
                                    arp::rtdb::AutoPriorityNormal, arp::rtdb::AutoFlagNone,
                                    RtdbMng::monotonicNowMs() + 5000));
        expectEq(db.writeAutoSetpoints(&initA), 1, "comm03 phase1 write idA");
        std::vector<AutoSetpointRequest> initB;
        initB.push_back(makeAutoReq(arp::rtdb::SetpointTargetArpSet, idB, 112.0, 0, 7u,
                                    arp::rtdb::AutoPriorityNormal, arp::rtdb::AutoFlagNone,
                                    RtdbMng::monotonicNowMs() + 5000));
        expectEq(db.writeAutoSetpoints(&initB), 1, "comm03 phase1 write idB");
        expectEq(db.findAutoSetpointSlot(arp::rtdb::SetpointTargetArpSet, idA), baseSlotA,
                 "comm03 phase1 idA occupies baseSlotA");
        const int phase1SlotB = db.findAutoSetpointSlot(arp::rtdb::SetpointTargetArpSet, idB);
        expectTrue(phase1SlotB >= 0 && phase1SlotB != baseSlotA,
                   "comm03 phase1 idB linearly probed to another slot");
        expectTrue(pumpUntil([&]() {
                       return regAWrites.size() == 1 && regAWrites.last() == 111
                              && regBWrites.size() == 1 && regBWrites.last() == 112;
                   },
                             2000),
                   "comm03 phase1 idA and idB dispatched and cached slotIndices");
    }

    // 3. 第二阶段：重建 RTDB（模拟槽位重排），先写 idB=999 让 idB 占据原 baseSlotA，暂不写 idA。
    // dispatcher 仍缓存 entryA.slotIndex == baseSlotA、entryB.slotIndex == phase1SlotB！
    db.close();
    expectEq(db.open(cap), arp::rtdb::kOk, "comm03 reopen db phase 2 (slot reorder)");
    db.publishNodeRole(arp::rtdb::NodeRoleMaster, 7u, RtdbMng::monotonicNowMs(), false);
    {
        std::vector<AutoSetpointRequest> writeB;
        writeB.push_back(makeAutoReq(arp::rtdb::SetpointTargetArpSet, idB, 999.0, 0, 7u,
                                     arp::rtdb::AutoPriorityNormal, arp::rtdb::AutoFlagNone,
                                     RtdbMng::monotonicNowMs() + 5000));
        expectEq(db.writeAutoSetpoints(&writeB), 1, "comm03 phase2 write idB first");
        expectEq(db.findAutoSetpointSlot(arp::rtdb::SetpointTargetArpSet, idB), baseSlotA,
                 "comm03 phase2 idB now occupies old baseSlotA");
    }
    // 给 dispatcher 足够轮询拍：idB 应重查到 baseSlotA 并正确下发 999 到 regB，而 regA 绝不得收到 999！
    expectTrue(pumpUntil([&]() { return regBWrites.size() == 2 && regBWrites.last() == 999; },
                         2000),
               "comm03 phase2 idB dispatched 999 to regB");
    pumpUntil([]() { return false; }, 120);
    expectEq(regAWrites.size(), 1, "comm03 phase2 regA NEVER misdispatched idB's 999");

    // 4. 第三阶段：随后写入 idA=222（落入新槽 != baseSlotA），dispatcher 重查后准确下发 222 到 regA 并正确回执。
    {
        std::vector<AutoSetpointRequest> writeA2;
        writeA2.push_back(makeAutoReq(arp::rtdb::SetpointTargetArpSet, idA, 222.0, 0, 7u,
                                      arp::rtdb::AutoPriorityNormal, arp::rtdb::AutoFlagNone,
                                      RtdbMng::monotonicNowMs() + 5000));
        expectEq(db.writeAutoSetpoints(&writeA2), 1, "comm03 phase3 write idA into new slot");
        const int newSlotA = db.findAutoSetpointSlot(arp::rtdb::SetpointTargetArpSet, idA);
        expectTrue(newSlotA >= 0 && newSlotA != baseSlotA, "comm03 phase3 idA moved to new slot");
    }
    expectTrue(pumpUntil([&]() {
                   AutoSetpointResponse resp = AutoSetpointResponse::empty();
                   return regAWrites.size() == 2 && regAWrites.last() == 222
                          && db.readAutoSetpoint(arp::rtdb::SetpointTargetArpSet, idA, nullptr,
                                                 &resp)
                          && resp.state == arp::rtdb::AutoDone
                          && std::fabs(resp.lastSentValue - 222.0) < 1e-6;
               },
                         2000),
               "comm03 phase3 dispatcher re-resolved idA slot and dispatched 222 with AutoDone");

    dispatcher.stop();
    channel.stop(false);
    db.close();
}

// SEAM-02 物理前置侧回归：ControlDispatcher 与 PortChannel 写回的所有 ControlResult 必须完整透传 CommandValue.requestId。
void checkControlResultRequestIdPropagation()
{
    RtdbMng& db = RtdbMng::instance();
    arp::rtdb::Capacity cap;
    cap.analogPoints = 8;
    cap.digitalPoints = 8;
    cap.powerPoints = 4;
    cap.ycQueue = 8;
    cap.yxQueue = 8;
    cap.soeQueue = 8;
    cap.commandQueue = 8;
    cap.controlResultQueue = 16;
    cap.controlDownQueue = 16;
    cap.ackQueue = 8;
    cap.ymQueue = 8;
    cap.manualQueue = 8;
    cap.autoSetpointSlots = 8;
    cap.virtualDownQueue = 8;
    expectEq(db.open(cap), arp::rtdb::kOk, "seam02 open db");
    db.publishNodeRole(arp::rtdb::NodeRoleMaster, 9u, RtdbMng::monotonicNowMs(), false);

    MemoryByteTransport clientSide;
    MemoryByteTransport peerSide;
    MemoryByteTransport::pair(&clientSide, &peerSide);
    QObject::connect(&peerSide, &MemoryByteTransport::bytesReceived, &peerSide,
                     [&](const QByteArray& bytes) {
                         if (bytes.size() >= 12) {
                             peerSide.write(bytes);
                         }
                     });

    PortConfig cfg;
    cfg.kind = PortKind::ModbusTcp;
    cfg.port.PORTID = 703;
    cfg.port.IFOPENED = 1;
    cfg.port.PORTTYPE = arp::protocol::CommPortTypeNetwork;
    cfg.port.PORTPROTOCOLID = 502;
    cfg.port.net.PARANETADDR = QHostAddress(QHostAddress::LocalHost).toString();
    cfg.port.net.PARANETPORT = 502;
    cfg.slaveAddress = 1;
    cfg.timeout.ackTimeoutMs = 100;
    cfg.timeout.retryLimit = 1;
    cfg.controlTimeoutMs = 2000;

    ControlBinding cb = makeBinding(arp::rtdb::SetpointTargetControl, 9301, 1,
                                    arp::scada::control_type::ModbusRegister);
    cb.pointId = 401;
    cb.deviceAddress = 1;
    cfg.controls.append(cb);

    RtdbSink sink(&db);
    ModbusTcpPortChannel channel(cfg, &sink);
    channel.setTransports(&clientSide, nullptr);
    QString err;
    expectTrue(channel.start(&err), "seam02 start channel");
    clientSide.open();
    peerSide.open();

    // 1. 启动前预塞一条历史残留 ControlDown，验证 start() 排空拒绝时保留 stale.requestId。
    CommandValue stale = CommandValue::empty();
    stale.targetKind = arp::rtdb::SetpointTargetControl;
    stale.CTRLSIGNALID = 9301;
    stale.CONTROLTYPE = arp::scada::control_type::ModbusRegister;
    stale.OPERTYPE = arp::scada::oper_type::Close;
    stale.controlStep = arp::scada::control_phase::Executing;
    stale.SETTINGVALUE = 10.0;
    stale.requestId = 77003;
    expectEq(db.writeControlDown(stale), arp::rtdb::kOk, "seam02 write stale down");

    ControlDispatcher dispatcher(&db);
    dispatcher.addChannel(&channel);
    dispatcher.start();

    arp::rtdb::ControlResult res = arp::rtdb::ControlResult::empty();
    expectTrue(db.popControlResult(&res), "seam02 popped stale rejected result");
    expectEq(res.resultCode, arp::scada::control_result::Rejected, "seam02 stale result rejected");
    expectEq(res.requestId, 77003, "seam02 stale rejection preserved requestId");

    // 2. 正常物理通道执行成功，验证 PortChannel::completeActiveControl 透传 command.requestId。
    CommandValue okCmd = CommandValue::empty();
    okCmd.targetKind = arp::rtdb::SetpointTargetControl;
    okCmd.CTRLSIGNALID = 9301;
    okCmd.CONTROLTYPE = arp::scada::control_type::ModbusRegister;
    okCmd.OPERTYPE = arp::scada::oper_type::Close;
    okCmd.controlStep = arp::scada::control_phase::Executing;
    okCmd.SETTINGVALUE = 42.0;
    okCmd.requestId = 77001;
    expectEq(db.writeControlDown(okCmd), arp::rtdb::kOk, "seam02 write valid down");
    expectTrue(pumpUntil([&]() { return db.popControlResult(&res); }, 1500),
               "seam02 popped device success result");
    expectEq(res.resultCode, arp::scada::control_result::Success, "seam02 device result success");
    expectEq(res.requestId, 77001, "seam02 device success preserved requestId");

    // 3. 无绑定目标被 ControlDispatcher 拒绝，验证拒绝回执透传 command.requestId。
    CommandValue unmapped = CommandValue::empty();
    unmapped.targetKind = arp::rtdb::SetpointTargetControl;
    unmapped.CTRLSIGNALID = 999999;
    unmapped.controlStep = arp::scada::control_phase::Selected;
    unmapped.requestId = 77002;
    expectEq(db.writeControlDown(unmapped), arp::rtdb::kOk, "seam02 write unmapped down");
    expectTrue(pumpUntil([&]() { return db.popControlResult(&res); }, 1500),
               "seam02 popped unmapped rejected result");
    expectEq(res.resultCode, arp::scada::control_result::Rejected, "seam02 unmapped rejected");
    expectEq(res.requestId, 77002, "seam02 unmapped rejection preserved requestId");

    dispatcher.stop();
    channel.stop(false);
    db.close();
}

}  // namespace

int main(int argc, char* argv[])
{
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0) {
            std::printf("Usage: %s [--help] [--version]\n", kProgramName);
            return 0;
        }
        if (std::strcmp(argv[i], "--version") == 0 || std::strcmp(argv[i], "-v") == 0) {
            std::printf("%s %s\n", kProgramName, kProgramVersion);
            return 0;
        }
    }
    QCoreApplication app(argc, argv);

    checkSchedulerUnitRules();
    checkLiveModbusBurstAndMailbox();
    checkAutoSetpointSlotReorderGuard();
    checkControlResultRequestIdPropagation();

    if (g_failed != 0) {
        std::fprintf(stderr, "%s: %d of %d checks failed\n", kProgramName, g_failed, g_checks);
        return 1;
    }
    std::printf("%s: all %d checks passed\n", kProgramName, g_checks);
    return 0;
}
