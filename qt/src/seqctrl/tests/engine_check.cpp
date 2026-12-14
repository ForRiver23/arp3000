// arp_seqctrl_engine_check：纯内存顺控引擎自检：
//   1. ConditionEvaluator（Lua 5.4 沙箱：EQ/NE/AND/OR、品质不良判 Unknown、语法错判 Error）；
//   2. 设备态实时识别（evaluateGroupState）与一键顺控票匹配（findTicketForTransition）；
//   3. 模拟预演（arp_wf 一体化五防 +
//   模拟断面推演：违序分刀闸被拒，先分开关后分刀闸通过并满足终态）；
//   4. 完整执行流（SBO Select/Execute -> 双确认公式 -> 延时 -> 人工确认 -> 61850 定值区切换 ->
//   终态验证）；
//   5. 异常中止公式（ERROREXPID）每拍守护：运行中故障置位立即中止并自动对已选目标发送 Cancel；
//   6. 整票 OVERTIME 与步内 AFFIRMTIME 超时安全失败。

#include "arp/core/cli.h"
#include "arp/core/text.h"
#include "arp/scada/quality.h"
#include "arp/scada/records.h"
#include "arp/seqctrl/condition_evaluator.h"
#include "arp/seqctrl/seq_engine.h"
#include "arp/wf/gate.h"
#include "arp/wf/integrated_checker.h"
#include "arp/wf/rule_evaluator.h"
#include "arp/wf/state_view.h"
#include "arp/wf/wf_config.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QHash>

#include <cstdio>

namespace {

const char kProgramName[] = "arp_seqctrl_engine_check";
int g_passed = 0;
int g_failed = 0;

void check(bool cond, const char *msg) {
    if (cond) {
        ++g_passed;
    } else {
        ++g_failed;
        std::fprintf(stderr, "%s: FAIL: %s\n", kProgramName, msg);
    }
}

struct FakePoint {
    double value;
    qint64 status;
    bool valid;
    FakePoint() : value(0.0), status(0), valid(false) {}
    FakePoint(double v, qint64 s, bool ok) : value(v), status(s), valid(ok) {}
};

class MemoryWorld : public arp::calc::PointSource, public arp::wf::StateView {
public:
    void setYx(qint64 id, double val, qint64 status = 0) {
        m_yx.insert(id, FakePoint(val, status, true));
    }
    void setYc(qint64 id, double val, qint64 status = 0) {
        m_yc.insert(id, FakePoint(val, status, true));
    }

    bool readPoint(arp::calc::PointType type, qint64 id, arp::calc::PointValue *out) override {
        if (out == nullptr) {
            return false;
        }
        if (type == arp::calc::PointType::Digital) {
            if (!m_yx.contains(id)) {
                return false;
            }
            const FakePoint p = m_yx.value(id);
            out->value = p.value;
            out->quality = p.status;
            out->usable = p.valid && !arp::scada::quality::suppressesAlarm(p.status);
            return true;
        }
        if (type == arp::calc::PointType::Analog || type == arp::calc::PointType::Calculation) {
            if (!m_yc.contains(id)) {
                return false;
            }
            const FakePoint p = m_yc.value(id);
            out->value = p.value;
            out->quality = p.status;
            out->usable = p.valid && !arp::scada::quality::suppressesAlarm(p.status);
            return true;
        }
        return false;
    }

    bool readDigital(qint64 YXSIGNALID, arp::wf::PointState *out) const override {
        if (!m_yx.contains(YXSIGNALID) || out == nullptr) {
            return false;
        }
        const FakePoint p = m_yx.value(YXSIGNALID);
        out->value = p.value;
        out->quality = p.status;
        out->usable = p.valid && !arp::scada::quality::blocksValue(p.status);
        return true;
    }

    bool readAnalog(qint64 YCSIGNALID, arp::wf::PointState *out) const override {
        if (!m_yc.contains(YCSIGNALID) || out == nullptr) {
            return false;
        }
        const FakePoint p = m_yc.value(YCSIGNALID);
        out->value = p.value;
        out->quality = p.status;
        out->usable = p.valid && !arp::scada::quality::blocksValue(p.status);
        return true;
    }

private:
    QHash<qint64, FakePoint> m_yx;
    QHash<qint64, FakePoint> m_yc;
};

arp::wf::WfTables makeWfTables() {
    arp::wf::WfTables t;

    arp::SYSINFOTABLE sys;
    sys.ISWFEXIST = 1;
    sys.WFTYPE = arp::wf::kWfTypeIntegrated;
    sys.WFLOCK = 1;
    t.sysInfo.append(sys);

    arp::CFGBAY bay;
    bay.BAYID = 11;
    bay.SITEID = 1;
    bay.BAYNAME = QStringLiteral("110kV线路间隔");
    bay.BAYWFLOCKYXID = 0;
    t.bays.append(bay);

    arp::CFGEQUIP eqBrk;
    eqBrk.EQUIPID = 101;
    eqBrk.BAYID = 11;
    eqBrk.EQUIPNAME = QStringLiteral("101断路器");
    eqBrk.WFEQUIPSN = 101;
    eqBrk.STATEYXID = 1001;
    t.equips.append(eqBrk);

    arp::CFGEQUIP eqIso;
    eqIso.EQUIPID = 102;
    eqIso.BAYID = 11;
    eqIso.EQUIPNAME = QStringLiteral("1011母线刀闸");
    eqIso.WFEQUIPSN = 102;
    eqIso.STATEYXID = 1002;
    t.equips.append(eqIso);

    arp::RTDIGITAL yx1;
    yx1.YXSIGNALID = 1001;
    yx1.EQUIPID = 101;
    yx1.LINKCTRLID = 501;
    t.digitals.append(yx1);

    arp::RTDIGITAL yx2;
    yx2.YXSIGNALID = 1002;
    yx2.EQUIPID = 102;
    yx2.LINKCTRLID = 502;
    t.digitals.append(yx2);

    arp::RTCONTROL c1;
    c1.CTRLSIGNALID = 501;
    c1.EQUIPID = 101;
    c1.BAYID = 11;
    c1.SITEID = 1;
    c1.CONTROLTYPE = arp::scada::control_type::DoublePoint;
    c1.NEEDWFCHECK = 1;
    t.controls.append(c1);

    arp::RTCONTROL c2;
    c2.CTRLSIGNALID = 502;
    c2.EQUIPID = 102;
    c2.BAYID = 11;
    c2.SITEID = 1;
    c2.CONTROLTYPE = arp::scada::control_type::DoublePoint;
    c2.NEEDWFCHECK = 1;
    c2.TRIPRULEID = 100;
    t.controls.append(c2);

    arp::CFGWFRULE rule;
    rule.ID = 1;
    rule.RULEID = 100;
    rule.SITEID = 1;
    rule.WFEQUIPSN = 102;
    rule.RULETYPE = arp::wf::kOperTypeOpen;
    rule.WFEXP = QStringLiteral("NEED(EQ(yx(1001), 0), 21)");
    rule.VALID = 1;
    t.rules.append(rule);

    arp::CFGWFRULEWARNINGTYPE wt;
    wt.ID = 1;
    wt.WARNINGTYPEID = 21;
    wt.WARNINGCODE = 21;
    wt.WARNINGINFO = QStringLiteral("禁止带负荷拉合隔离开关：断路器101仍在合位");
    t.warningTypes.append(wt);

    return t;
}

arp::seqctrl::SeqCatalog makeCatalog() {
    using namespace arp::seqctrl;
    SeqCatalog cat;

    cat.siteNames.insert(1, QStringLiteral("测试变电站"));
    cat.bayNames.insert(11, QStringLiteral("110kV线路间隔"));

    // 脚本库
    cat.scripts.insert(1, QStringLiteral("yx(1001) == 1 and yx(1002) == 1"));
    cat.scripts.insert(2, QStringLiteral("yx(1001) == 0 and yx(1002) == 0"));
    cat.scripts.insert(3, QStringLiteral("EQ(yx(1001), 0) and yc(2001) < 5.0"));
    cat.scripts.insert(4, QStringLiteral("EQ(yx(1002), 0)"));
    cat.scripts.insert(9, QStringLiteral("EQ(yx(1099), 1)"));  // 保护动作异常公式

    DevStatusGroup grp;
    grp.DEVSTATUSGROUPID = 1;
    grp.DEVSTATUSGROUPNAME = QStringLiteral("110kV线路间隔状态组");
    grp.SITEID = 1;
    grp.BAYID = 11;
    cat.groups.insert(grp.DEVSTATUSGROUPID, grp);

    DevStatus stRun;
    stRun.DEVSTATUSID = 101;
    stRun.DEVSTATUSNAME = QStringLiteral("运行");
    stRun.DEVSTATUSGROUPID = 1;
    stRun.DEVSTATUSINGROUPNO = 1;
    stRun.DEVSTATUSFORMULAID = 1;
    cat.statuses.insert(stRun.DEVSTATUSID, stRun);

    DevStatus stCold;
    stCold.DEVSTATUSID = 102;
    stCold.DEVSTATUSNAME = QStringLiteral("冷备用");
    stCold.DEVSTATUSGROUPID = 1;
    stCold.DEVSTATUSINGROUPNO = 2;
    stCold.DEVSTATUSFORMULAID = 2;
    cat.statuses.insert(stCold.DEVSTATUSID, stCold);

    ControlMeta brk;
    brk.signalId = 501;
    brk.targetKind = arp::rtdb::SetpointTargetControl;
    brk.controlType = arp::scada::control_type::DoublePoint;
    brk.unitId = 10;
    brk.equipId = 101;
    brk.bayId = 11;
    brk.siteId = 1;
    brk.linkedYxId = 1001;
    brk.signalName = QStringLiteral("101断路器遥控");
    cat.controls.insert(brk.signalId, brk);

    ControlMeta iso;
    iso.signalId = 502;
    iso.targetKind = arp::rtdb::SetpointTargetControl;
    iso.controlType = arp::scada::control_type::DoublePoint;
    iso.unitId = 10;
    iso.equipId = 102;
    iso.bayId = 11;
    iso.siteId = 1;
    iso.linkedYxId = 1002;
    iso.signalName = QStringLiteral("1011刀闸遥控");
    cat.controls.insert(iso.signalId, iso);

    ControlMeta sg;
    sg.signalId = 601;
    sg.targetKind = arp::rtdb::SetpointTargetArpSet;
    sg.controlType = arp::scada::control_type::SetpointScaled;
    sg.unitId = 10;
    sg.equipId = 101;
    sg.bayId = 11;
    sg.siteId = 1;
    sg.signalName = QStringLiteral("1#保护定值区");
    sg.mmsVarName = QStringLiteral("IED1PROT/LLN0$SP$SGCB$ActSG");
    sg.unitName = QStringLiteral("1#线路保护");
    sg.modelId = 1;
    sg.modelName = QStringLiteral("PCS-931");
    sg.bayName = QStringLiteral("110kV线路间隔");
    sg.siteName = QStringLiteral("测试变电站");
    cat.setpoints.insert(sg.signalId, sg);

    SgcbMeta sgcb;
    sgcb.id = 1;
    sgcb.deviceId = 10;
    sgcb.modelId = 1;
    sgcb.ldName = QStringLiteral("IED1PROT");
    sgcb.sgcbName = QStringLiteral("LLN0$SP$SGCB");
    sgcb.unitName = QStringLiteral("1#线路保护");
    sgcb.modelName = QStringLiteral("PCS-931");
    sgcb.bayId = 11;
    sgcb.bayName = QStringLiteral("110kV线路间隔");
    sgcb.siteName = QStringLiteral("测试变电站");
    cat.sgcbsByUnit.insert(sgcb.deviceId, sgcb);

    // 正确顺序票 10：运行 -> 冷备用（分开关 -> 延时1s -> 人工确认 -> 分刀闸 -> 切保护定值区至2区）
    SeqTicket tGood;
    tGood.SEQCTRLTICKETID = 10;
    tGood.SEQCTRLTICKETNAME = QStringLiteral("110kV线路运行转冷备用");
    tGood.DEVSTATUSGROUPID = 1;
    tGood.SOURCEDEVSTATEID = 101;
    tGood.TARGETDEVSTATEID = 102;
    tGood.ERROREXPID = 9;
    tGood.OVERTIME = 60;

    SeqTicketItem i1;
    i1.SEQCTRLTICKETITEMID = 1001;
    i1.SEQCTRLTICKETID = 10;
    i1.SEQCTRLTICKETITEMNO = 1;
    i1.SEQCTRLTICKETITEMDESC = QStringLiteral("断开101断路器");
    i1.ADDITIONALTYPE = StepControl;
    i1.DEVICEID = 501;
    i1.OPERTYPE = arp::scada::oper_type::Trip;
    i1.CONFIRMCONDITIONID = 3;
    i1.AFFIRMTIME = 10;
    tGood.items.append(i1);

    SeqTicketItem i2;
    i2.SEQCTRLTICKETITEMID = 1002;
    i2.SEQCTRLTICKETID = 10;
    i2.SEQCTRLTICKETITEMNO = 2;
    i2.SEQCTRLTICKETITEMDESC = QStringLiteral("等待灭弧延时");
    i2.ADDITIONALTYPE = StepDelay;
    i2.DELAYTIME = 1;
    tGood.items.append(i2);

    SeqTicketItem i3;
    i3.SEQCTRLTICKETITEMID = 1003;
    i3.SEQCTRLTICKETID = 10;
    i3.SEQCTRLTICKETITEMNO = 3;
    i3.SEQCTRLTICKETITEMDESC = QStringLiteral("运行人员确认现场无异常");
    i3.ADDITIONALTYPE = StepManualConfirm;
    tGood.items.append(i3);

    SeqTicketItem i4;
    i4.SEQCTRLTICKETITEMID = 1004;
    i4.SEQCTRLTICKETID = 10;
    i4.SEQCTRLTICKETITEMNO = 4;
    i4.SEQCTRLTICKETITEMDESC = QStringLiteral("拉开1011母线刀闸");
    i4.ADDITIONALTYPE = StepControl;
    i4.DEVICEID = 502;
    i4.OPERTYPE = arp::scada::oper_type::Trip;
    i4.CONFIRMCONDITIONID = 4;
    i4.AFFIRMTIME = 10;
    tGood.items.append(i4);

    SeqTicketItem i5;
    i5.SEQCTRLTICKETITEMID = 1005;
    i5.SEQCTRLTICKETID = 10;
    i5.SEQCTRLTICKETITEMNO = 5;
    i5.SEQCTRLTICKETITEMDESC = QStringLiteral("切换1#线路保护至2区定值");
    i5.ADDITIONALTYPE = StepSettingGroup;
    i5.DEVICEID = 601;
    i5.OPERTYPE = 2;
    i5.STATUSBEFOREOPER = 1;
    i5.ADDITIONALINFO = QStringLiteral("sg=2");
    tGood.items.append(i5);

    cat.tickets.insert(tGood.SEQCTRLTICKETID, tGood);

    // 违序票 20：先拉刀闸（违反五防规则 100）
    SeqTicket tBad = tGood;
    tBad.SEQCTRLTICKETID = 20;
    tBad.SEQCTRLTICKETNAME = QStringLiteral("违序带负荷拉刀闸票");
    tBad.items.clear();
    SeqTicketItem b1 = i4;
    b1.SEQCTRLTICKETITEMID = 2001;
    b1.SEQCTRLTICKETID = 20;
    b1.SEQCTRLTICKETITEMNO = 1;
    tBad.items.append(b1);
    cat.tickets.insert(tBad.SEQCTRLTICKETID, tBad);

    return cat;
}

void testConditionEvaluator() {
    using namespace arp::seqctrl;
    MemoryWorld world;
    world.setYx(1001, 0.0, 0);
    world.setYc(2001, 0.25, 0);

    ConditionEvaluator eval;
    ConditionOutcome r1 = eval.evaluate(QStringLiteral("EQ(yx(1001), 0)"), &world);
    check(r1.verdict == ConditionVerdict::Satisfied, "EQ(yx(1001), 0) satisfied");

    ConditionOutcome r2 = eval.evaluate(QStringLiteral("yx(1001) == 0 and yc(2001) < 0.5"), &world);
    check(r2.verdict == ConditionVerdict::Satisfied, "boolean Lua formula satisfied");

    world.setYc(2001, 10.0, 0);
    ConditionOutcome r3 = eval.evaluate(QStringLiteral("yx(1001) == 0 and yc(2001) < 0.5"), &world);
    check(r3.verdict == ConditionVerdict::NotSatisfied, "Lua formula becomes unsatisfied");

    // 品质不可用（Invalid bit）必须判 Unknown，绝不误判为满足。
    world.setYx(1001, 0.0, arp::scada::quality::Invalid);
    ConditionOutcome r4 = eval.evaluate(QStringLiteral("EQ(yx(1001), 0)"), &world);
    check(r4.verdict == ConditionVerdict::Unknown, "invalid quality yields Unknown");

    ConditionOutcome r5 = eval.evaluate(QStringLiteral("yx(1001 ==="), &world);
    check(r5.verdict == ConditionVerdict::Error, "syntax error yields Error");
}

void testRehearsalAndFullLifecycle() {
    using namespace arp::seqctrl;
    MemoryWorld world;
    world.setYx(1001, 1.0, 0);
    world.setYx(1002, 1.0, 0);
    world.setYc(2001, 80.0, 0);
    world.setYx(1099, 0.0, 0);

    arp::wf::WfConfig wfConfig(makeWfTables());
    arp::wf::LuaRuleEvaluator wfRuleEval;
    arp::wf::IntegratedChecker wfIntegrated(&wfConfig, &wfRuleEval);
    arp::wf::Gate wfGate(&wfConfig, &wfIntegrated);

    SeqEngine engine;
    engine.setCatalog(makeCatalog());

    // 1. 设备态识别与转态票匹配。
    DevStatus cur;
    check(engine.evaluateGroupState(1, &world, &cur) && cur.DEVSTATUSID == 101,
          "evaluateGroupState identifies running state");
    qint64 matchedTicket = 0;
    QString err;
    check(engine.findTicketForTransition(1, cur.DEVSTATUSID, 2, &matchedTicket, &err) &&
              matchedTicket == 10,
          "findTicketForTransition resolves ticket 10");

    // 2. 模拟预演：违序票 20 被一体化五防拦截，正确票 10 通过并推演满足冷备用终态。
    const RehearsalReport badRep =
        engine.rehearse(20, world, &world, &wfGate, QStringLiteral("甲"), QStringLiteral("乙"));
    check(!badRep.passed && badRep.failedItemNo == 1 &&
              badRep.summary.contains(QStringLiteral("五防")),
          "rehearsal rejects out-of-order isolator ticket via arp_wf");

    const RehearsalReport goodRep =
        engine.rehearse(10, world, &world, &wfGate, QStringLiteral("甲"), QStringLiteral("乙"));
    check(goodRep.passed && goodRep.items.size() == 5,
          "rehearsal passes full 5-step ticket and verifies target cold-standby state");

    // 2b. P0-5 回归：设备 101 挂有「禁止合闸」安全标示牌时，第 1 步分断路器放行，但第 5 步定值区切换
    //     （StepSetpoint）在预演阶段即必须被五防挂牌硬闭锁拦截，消除「预演放行、实执拦截」差异。
    {
        arp::wf::WfTables signedTables = makeWfTables();
        arp::CFGSIGNMODEL signModel;
        signModel.SIGNID = 1;
        signModel.SIGNNAME = QStringLiteral("禁止合闸，有人工作！");
        signModel.BANTYPE = arp::wf::kSignBanClose;
        signModel.BANOBJECT = arp::wf::kSignBanObjectEquip;
        signedTables.signModels.append(signModel);

        arp::HISSIGNDATA activeSign;
        activeSign.ID = 1;
        activeSign.MODELID = 1;
        activeSign.EQUIPID = 101;
        activeSign.SIGNONLINE = 1;
        signedTables.activeSigns.append(activeSign);

        arp::wf::WfConfig signedConfig(signedTables);
        arp::wf::IntegratedChecker signedIntegrated(&signedConfig, &wfRuleEval);
        arp::wf::Gate signedGate(&signedConfig, &signedIntegrated);

        const RehearsalReport signedRep = engine.rehearse(
            10, world, &world, &signedGate, QStringLiteral("甲"), QStringLiteral("乙"));
        check(!signedRep.passed && signedRep.failedItemNo == 5 &&
                  signedRep.summary.contains(QStringLiteral("五防")),
              "rehearsal blocks StepSetpoint on active safety sign at step 5");
    }

    // 3. 完整执行流程验证。
    QVector<SeqCommandRequest> sentCmds;
    QVector<SeqAuditLogEntry> auditLogs;
    QVector<RelaySettingLogEntry> sgLogs;
    qint64 nextReqId = 100;

    SeqCallbacks cb;
    cb.dispatchCommand = [&](const SeqCommandRequest &req, QString *) -> qint64 {
        sentCmds.append(req);
        return ++nextReqId;
    };
    cb.emitAuditLog = [&](const SeqAuditLogEntry &e) { auditLogs.append(e); };
    cb.emitRelaySettingLog = [&](const RelaySettingLogEntry &e) { sgLogs.append(e); };

    StartTicketRequest sreq;
    sreq.ticketId = 10;
    sreq.useSbo = true;
    sreq.operatorName = QStringLiteral("操作人A");
    sreq.supervisorName = QStringLiteral("监护人B");
    qint64 nowUtc = 1700000000000LL;
    qint64 nowMono = 10000LL;
    check(engine.startTicket(sreq, &world, nowUtc, nowMono, cb, &err), "startTicket succeeds");

    // Tick 1: 第 1 步断路器发出 SBO Select。
    engine.tick(nowUtc, nowMono, &world, world, &wfGate, cb);
    check(sentCmds.size() == 1 && sentCmds.last().signalId == 501 &&
              sentCmds.last().controlStep == arp::scada::control_phase::Selected &&
              sentCmds.last().wfResult == arp::wf::WfResultPassed,
          "step 1 dispatches SBO Select with wfResult=Passed");
    const qint64 reqSel1 = nextReqId;

    // 收到 Select 成功 -> 自动发 Execute。
    nowMono += 100;
    nowUtc += 100;
    engine.onControlResult(reqSel1, true, QStringLiteral("选择成功"), nowUtc, nowMono, &world, cb);
    check(
        sentCmds.size() == 2 && sentCmds.last().controlStep == arp::scada::control_phase::Executing,
        "step 1 dispatches Execute after Select ack");
    const qint64 reqExe1 = nextReqId;

    // 收到 Execute 成功 -> 进入双确认等待（此时开关未分、电流未归零）。
    nowMono += 100;
    nowUtc += 100;
    engine.onControlResult(reqExe1, true, QStringLiteral("执行成功"), nowUtc, nowMono, &world, cb);
    check(engine.snapshot().steps.at(0).status == StepStatus::Confirming,
          "step 1 waits for dual confirmation");

    // 仅开关分位但电流仍 80A -> 仍在双确认等待。
    world.setYx(1001, 0.0, 0);
    nowMono += 200;
    nowUtc += 200;
    engine.tick(nowUtc, nowMono, &world, world, &wfGate, cb);
    check(engine.snapshot().steps.at(0).status == StepStatus::Confirming,
          "step 1 dual confirmation requires line current < 5A too");

    // 电流降到 0.1A -> 第 1 步完成，推进到第 2 步延时。
    world.setYc(2001, 0.1, 0);
    nowMono += 200;
    nowUtc += 200;
    engine.tick(nowUtc, nowMono, &world, world, &wfGate, cb);
    check(engine.snapshot().steps.at(0).status == StepStatus::Succeeded &&
              engine.snapshot().currentStepIndex == 1,
          "step 1 completes when dual confirmation holds");

    // 启动延时项并等待 1 秒。
    engine.tick(nowUtc, nowMono, &world, world, &wfGate, cb);
    check(engine.snapshot().steps.at(1).status == StepStatus::WaitingDelay,
          "step 2 enters WaitingDelay");
    nowMono += 1100;
    nowUtc += 1100;
    engine.tick(nowUtc, nowMono, &world, world, &wfGate, cb);
    check(engine.snapshot().steps.at(1).status == StepStatus::Succeeded &&
              engine.snapshot().currentStepIndex == 2,
          "step 2 finishes after 1s delay");

    // 第 3 步人工确认项 -> WaitManualConfirm -> confirm() 推进到第 4 步。
    engine.tick(nowUtc, nowMono, &world, world, &wfGate, cb);
    check(engine.state() == RunState::WaitManualConfirm, "step 3 enters WaitManualConfirm");
    check(engine.confirm(nowUtc, nowMono, &world, cb, &err) &&
              engine.snapshot().currentStepIndex == 3,
          "confirm() advances past manual confirm step");

    // 第 4 步拉开刀闸（此时 101 断路器已分，五防规则 100 应通过）。
    engine.tick(nowUtc, nowMono, &world, world, &wfGate, cb);
    check(sentCmds.size() == 3 && sentCmds.last().signalId == 502 &&
              sentCmds.last().controlStep == arp::scada::control_phase::Selected &&
              sentCmds.last().wfResult == arp::wf::WfResultPassed,
          "step 4 isolator SBO Select passes integrated WF check");
    engine.onControlResult(nextReqId, true, QStringLiteral("OK"), nowUtc, nowMono, &world, cb);
    engine.onControlResult(nextReqId, true, QStringLiteral("OK"), nowUtc, nowMono, &world, cb);
    world.setYx(1002, 0.0, 0);
    nowMono += 100;
    nowUtc += 100;
    engine.tick(nowUtc, nowMono, &world, world, &wfGate, cb);
    check(engine.snapshot().steps.at(3).status == StepStatus::Succeeded &&
              engine.snapshot().currentStepIndex == 4,
          "step 4 isolator completes");

    // 第 5 步保护定值区切换至 2 区（SBO Select NumOfSG -> Execute ActSG=2）。
    engine.tick(nowUtc, nowMono, &world, world, &wfGate, cb);
    check(sentCmds.size() == 5 && sentCmds.last().targetKind == arp::rtdb::SetpointTargetArpSet &&
              sentCmds.last().signalId == 601 && sentCmds.last().settingValue == 2.0 &&
              sentCmds.last().controlStep == arp::scada::control_phase::Selected,
          "step 5 dispatches SGCB Select to ARPSET 601 with targetGroup=2");
    engine.onControlResult(nextReqId, true, QStringLiteral("NumOfSG OK"), nowUtc, nowMono, &world,
                           cb);
    check(sentCmds.size() == 6 &&
              sentCmds.last().controlStep == arp::scada::control_phase::Executing &&
              sentCmds.last().settingValue == 2.0,
          "step 5 dispatches SGCB Execute after Select ack");
    engine.onControlResult(nextReqId, true, QStringLiteral("ActSG=2 verified"), nowUtc, nowMono,
                           &world, cb);

    check(engine.state() == RunState::Completed,
          "ticket reaches Completed after all 5 steps and target state verified");
    check(sgLogs.size() == 1 && sgLogs.first().defGroup == 2 &&
              sgLogs.first().settingDefValue == QStringLiteral("2") &&
              sgLogs.first().oldDefValue == QStringLiteral("1") &&
              sgLogs.first().unitName == QStringLiteral("1#线路保护"),
          "step 5 emits RelaySettingLogEntry for HTRLYSETTINGLOG");
    check(!auditLogs.isEmpty(), "audit logs emitted for ticket lifecycle");
}

void testAnomalyAbortAndTimeouts() {
    using namespace arp::seqctrl;
    MemoryWorld world;
    world.setYx(1001, 1.0, 0);
    world.setYx(1002, 1.0, 0);
    world.setYc(2001, 80.0, 0);
    world.setYx(1099, 0.0, 0);

    arp::wf::WfConfig wfConfig(makeWfTables());
    arp::wf::LuaRuleEvaluator wfRuleEval;
    arp::wf::IntegratedChecker wfIntegrated(&wfConfig, &wfRuleEval);
    arp::wf::Gate wfGate(&wfConfig, &wfIntegrated);

    SeqEngine engine;
    engine.setCatalog(makeCatalog());

    QVector<SeqCommandRequest> sentCmds;
    qint64 nextReqId = 500;
    SeqCallbacks cb;
    cb.dispatchCommand = [&](const SeqCommandRequest &req, QString *) -> qint64 {
        sentCmds.append(req);
        return ++nextReqId;
    };

    // 1. ERROREXPID 在选择在途时触发 -> 自动中止并发送 Cancel 撤销悬空选择。
    StartTicketRequest sreq;
    sreq.ticketId = 10;
    sreq.useSbo = true;
    QString err;
    qint64 nowUtc = 1700001000000LL;
    qint64 nowMono = 20000LL;
    check(engine.startTicket(sreq, &world, nowUtc, nowMono, cb, &err),
          "start ticket for ERROREXPID abort test");
    engine.tick(nowUtc, nowMono, &world, world, &wfGate, cb);
    check(
        sentCmds.size() == 1 && sentCmds.last().controlStep == arp::scada::control_phase::Selected,
        "step 1 selected");
    world.setYx(1099, 1.0, 0);  // 保护动作异常公式触发！
    nowMono += 100;
    nowUtc += 100;
    engine.tick(nowUtc, nowMono, &world, world, &wfGate, cb);
    check(engine.state() == RunState::Aborted && !engine.busy(),
          "ERROREXPID immediately aborts active ticket");
    check(sentCmds.size() == 2 && sentCmds.last().controlStep == arp::scada::control_phase::Cancel,
          "ERROREXPID abort automatically sends Cancel for pending selection");

    // 2. 确认判据超时（AFFIRMTIME=10s）触发安全失败。
    world.setYx(1099, 0.0, 0);
    sentCmds.clear();
    check(engine.startTicket(sreq, &world, nowUtc, nowMono, cb, &err),
          "start ticket for AFFIRMTIME timeout test");
    engine.tick(nowUtc, nowMono, &world, world, &wfGate, cb);
    engine.onControlResult(nextReqId, true, QStringLiteral("OK"), nowUtc, nowMono, &world, cb);
    engine.onControlResult(nextReqId, true, QStringLiteral("OK"), nowUtc, nowMono, &world, cb);
    nowMono += 11000;
    nowUtc += 11000;
    engine.tick(nowUtc, nowMono, &world, world, &wfGate, cb);
    check(engine.state() == RunState::Failed, "confirmation timeout fails ticket safely");

    // 3. 整票 OVERTIME=60s 超时安全失败。
    sentCmds.clear();
    check(engine.startTicket(sreq, &world, nowUtc, nowMono, cb, &err),
          "start ticket for OVERTIME timeout test");
    nowMono += 61000;
    nowUtc += 61000;
    engine.tick(nowUtc, nowMono, &world, world, &wfGate, cb);
    check(engine.state() == RunState::Failed, "ticket OVERTIME fails ticket safely");
}

}  // namespace

int main(int argc, char *argv[]) {
    arp::core::setupConsoleUtf8();
    arp::core::Cli cli(kProgramName, "用法：arp_seqctrl_engine_check [--help | --version]");
    int exitCode = arp::core::kExitOk;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    QCoreApplication app(argc, argv);
    testConditionEvaluator();
    testRehearsalAndFullLifecycle();
    testAnomalyAbortAndTimeouts();
    std::printf("%s: passed=%d failed=%d\n", kProgramName, g_passed, g_failed);
    return g_failed == 0 ? arp::core::kExitOk : arp::core::kExitFailure;
}
