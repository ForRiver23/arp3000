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
            out->usable = p.valid && !arp::scada::quality::blocksValue(p.status);
            return true;
        }
        if (type == arp::calc::PointType::Analog || type == arp::calc::PointType::Calculation) {
            if (!m_yc.contains(id)) {
                return false;
            }
            const FakePoint p = m_yc.value(id);
            out->value = p.value;
            out->quality = p.status;
            out->usable = p.valid && !arp::scada::quality::blocksValue(p.status);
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

    // SEQ-03 回归：缺测点与坏品质下 ~= / not(==) / == 均必须判 Unknown，杜绝 fail-open。
    ConditionOutcome r6 = eval.evaluate(QStringLiteral("yx(9999) ~= 1"), &world);
    check(r6.verdict == ConditionVerdict::Unknown,
          "SEQ-03: missing point with ~= yields Unknown instead of Satisfied");
    ConditionOutcome r7 = eval.evaluate(QStringLiteral("not (yx(9999) == 1)"), &world);
    check(r7.verdict == ConditionVerdict::Unknown,
          "SEQ-03: missing point with not(==) yields Unknown instead of Satisfied");
    ConditionOutcome r8 = eval.evaluate(QStringLiteral("yx(1001) ~= 1"), &world);
    check(r8.verdict == ConditionVerdict::Unknown,
          "SEQ-03: invalid quality point with ~= yields Unknown");
    ConditionOutcome r9 = eval.evaluate(QStringLiteral("yx(1001) == 1"), &world);
    check(r9.verdict == ConditionVerdict::Unknown,
          "SEQ-03: invalid quality point with == yields Unknown instead of NotSatisfied");

    // SEQ-03 回归：RtdbPointSource 与五防品质口径对齐（Substituted 人工置数可用，Blocked/Invalid 不可用）。
    arp::rtdb::RtdbMng &rtdb = arp::rtdb::RtdbMng::instance();
    arp::rtdb::Capacity cap;
    cap.analogPoints = 8;
    cap.digitalPoints = 8;
    cap.powerPoints = 4;
    check(rtdb.open(cap) == arp::rtdb::kOk, "SEQ-03: open in-memory rtdb for quality check");
    arp::rtdb::DigitalValue dvSub = arp::rtdb::DigitalValue::empty();
    dvSub.YXSIGNALID = 1201;
    dvSub.REALVALUE = 1.0;
    dvSub.STATUS = arp::scada::quality::Substituted;
    rtdb.updateYxImage(dvSub);
    arp::rtdb::DigitalValue dvBlk = arp::rtdb::DigitalValue::empty();
    dvBlk.YXSIGNALID = 1202;
    dvBlk.REALVALUE = 1.0;
    dvBlk.STATUS = arp::scada::quality::Blocked;
    rtdb.updateYxImage(dvBlk);
    RtdbPointSource rtdbSrc(&rtdb);
    ConditionOutcome rSub = eval.evaluate(QStringLiteral("EQ(yx(1201), 1)"), &rtdbSrc);
    check(rSub.verdict == ConditionVerdict::Satisfied,
          "SEQ-03: RtdbPointSource accepts Substituted quality aligned with wf");
    ConditionOutcome rBlk = eval.evaluate(QStringLiteral("EQ(yx(1202), 1)"), &rtdbSrc);
    check(rBlk.verdict == ConditionVerdict::Unknown,
          "SEQ-03: RtdbPointSource still rejects Blocked quality as Unknown");
    rtdb.close();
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

void testSecurityRegressions() {
    using namespace arp::seqctrl;
    arp::wf::WfConfig wfConfig(makeWfTables());
    arp::wf::LuaRuleEvaluator wfRuleEval;
    arp::wf::IntegratedChecker wfIntegrated(&wfConfig, &wfRuleEval);
    arp::wf::Gate wfGate(&wfConfig, &wfIntegrated);

    // 1. SEQ-01：Paused 态收到 Selecting 选择回执必须 Cancel 并退回 Pending，严禁下发 Executing；
    //    Executing 完成后调用 advanceAfterStep() 时在 Paused 态不得把 state 覆写回 Running。
    {
        MemoryWorld world;
        world.setYx(1001, 1.0, 0);
        world.setYx(1002, 1.0, 0);
        world.setYc(2001, 0.0, 0);
        world.setYx(1099, 0.0, 0);

        SeqCatalog cat = makeCatalog();
        // 构造两步无确认/无延时的简单票 30，便于精确覆盖 Selecting 与 Executing 两个 Paused 分支。
        SeqTicket t30;
        t30.SEQCTRLTICKETID = 30;
        t30.SEQCTRLTICKETNAME = QStringLiteral("暂停竞态回归票");
        t30.DEVSTATUSGROUPID = 1;
        t30.ERROREXPID = 9;
        t30.OVERTIME = 60;
        t30.MULTISRCTICKETPROPERTY = 1;
        SeqTicketItem s1;
        s1.SEQCTRLTICKETITEMID = 3001;
        s1.SEQCTRLTICKETID = 30;
        s1.SEQCTRLTICKETITEMNO = 1;
        s1.SEQCTRLTICKETITEMDESC = QStringLiteral("切定值区步1");
        s1.ADDITIONALTYPE = StepSettingGroup;
        s1.DEVICEID = 601;
        s1.OPERTYPE = 2;
        s1.ADDITIONALINFO = QStringLiteral("sg=2");
        SeqTicketItem s2 = s1;
        s2.SEQCTRLTICKETITEMID = 3002;
        s2.SEQCTRLTICKETITEMNO = 2;
        s2.SEQCTRLTICKETITEMDESC = QStringLiteral("切定值区步2");
        s2.OPERTYPE = 3;
        s2.ADDITIONALINFO = QStringLiteral("sg=3");
        t30.items.append(s1);
        t30.items.append(s2);
        cat.tickets.insert(30, t30);

        SeqEngine engine;
        engine.setCatalog(cat);
        QVector<SeqCommandRequest> sent;
        qint64 reqSeq = 1000;
        SeqCallbacks cb;
        cb.dispatchCommand = [&](const SeqCommandRequest &req, QString *) -> qint64 {
            sent.append(req);
            return ++reqSeq;
        };

        StartTicketRequest req;
        req.ticketId = 30;
        req.useSbo = true;
        QString err;
        qint64 utc = 1700002000000LL;
        qint64 mono = 30000LL;
        check(engine.startTicket(req, &world, utc, mono, cb, &err), "SEQ-01: start ticket 30");
        engine.tick(utc, mono, &world, world, &wfGate, cb);
        check(sent.size() == 1 && sent.last().controlStep == arp::scada::control_phase::Selected,
              "SEQ-01a: step 1 sent Select");
        const qint64 selReq = reqSeq;

        check(engine.pause(&err) && engine.state() == RunState::Paused,
              "SEQ-01a: paused during Selecting");
        engine.onControlResult(selReq, true, QStringLiteral("选择成功"), utc + 50, mono + 50,
                               &world, cb);
        check(sent.size() == 2 && sent.last().controlStep == arp::scada::control_phase::Cancel,
              "SEQ-01a: Select ack while Paused sends Cancel instead of Executing");
        check(engine.state() == RunState::Paused &&
                  engine.snapshot().steps.at(0).status == StepStatus::Pending,
              "SEQ-01a: step 1 rolled back to Pending and stays Paused");

        // 恢复后重新选择并进入 Executing，再在 Executing 期间暂停；回执完成后必须保持 Paused 不自动跑第 2 步。
        check(engine.resume(mono + 100, &err), "SEQ-01b: resume after cancelled select");
        engine.tick(utc + 100, mono + 100, &world, world, &wfGate, cb);
        check(sent.size() == 3 && sent.last().controlStep == arp::scada::control_phase::Selected,
              "SEQ-01b: step 1 re-selected after resume");
        engine.onControlResult(reqSeq, true, QStringLiteral("选择成功"), utc + 150, mono + 150,
                               &world, cb);
        check(sent.size() == 4 && sent.last().controlStep == arp::scada::control_phase::Executing,
              "SEQ-01b: step 1 dispatched Execute");
        const qint64 exeReq = reqSeq;
        check(engine.pause(&err) && engine.state() == RunState::Paused,
              "SEQ-01b: paused during Executing");
        engine.onControlResult(exeReq, true, QStringLiteral("执行成功"), utc + 200, mono + 200,
                               &world, cb);
        check(engine.state() == RunState::Paused && engine.snapshot().currentStepIndex == 1,
              "SEQ-01b: advanceAfterStep keeps Paused instead of overwriting to Running");
        engine.tick(utc + 250, mono + 250, &world, world, &wfGate, cb);
        check(sent.size() == 4, "SEQ-01b: tick while Paused does not dispatch step 2");
        engine.abort(QStringLiteral("清理"), utc + 300, cb);
    }

    // 2. SEQ-02：ErrorPauseForHuman 下五防拒绝暂停时 confirm() 严禁标 Succeeded 跳步，仅允许重试本步或中止；
    //    ErrorSkipIfSafe 跳过末步检查项时仍必须校验 TARGETDEVSTATEID。
    {
        MemoryWorld world;
        world.setYx(1001, 1.0, 0);  // 断路器仍在合位 -> 拉刀闸 502 违反五防规则 100！
        world.setYx(1002, 1.0, 0);
        world.setYc(2001, 50.0, 0);
        world.setYx(1099, 0.0, 0);

        SeqCatalog cat = makeCatalog();
        SeqTicket tPause;
        tPause.SEQCTRLTICKETID = 31;
        tPause.SEQCTRLTICKETNAME = QStringLiteral("人工干预五防拒绝票");
        tPause.DEVSTATUSGROUPID = 1;
        tPause.DEALERRORTYPE = ErrorPauseForHuman;
        tPause.ERROREXPID = 9;
        tPause.OVERTIME = 60;
        tPause.MULTISRCTICKETPROPERTY = 1;
        SeqTicketItem p1;
        p1.SEQCTRLTICKETITEMID = 3101;
        p1.SEQCTRLTICKETID = 31;
        p1.SEQCTRLTICKETITEMNO = 1;
        p1.SEQCTRLTICKETITEMDESC = QStringLiteral("带负荷拉刀闸(应被五防拒)");
        p1.ADDITIONALTYPE = StepControl;
        p1.DEVICEID = 502;
        p1.OPERTYPE = arp::scada::oper_type::Trip;
        p1.DEALERRORTYPE = ErrorPauseForHuman;
        SeqTicketItem p2;
        p2.SEQCTRLTICKETITEMID = 3102;
        p2.SEQCTRLTICKETID = 31;
        p2.SEQCTRLTICKETITEMNO = 2;
        p2.SEQCTRLTICKETITEMDESC = QStringLiteral("后续步(严禁跳过步1执行)");
        p2.ADDITIONALTYPE = StepSettingGroup;
        p2.DEVICEID = 601;
        p2.OPERTYPE = 2;
        p2.ADDITIONALINFO = QStringLiteral("sg=2");
        tPause.items.append(p1);
        tPause.items.append(p2);
        cat.tickets.insert(31, tPause);

        // 末步 StepCheck 跳过票 32：要求终态 102(冷备用)，但设备仍在运行态！
        SeqTicket tSkip;
        tSkip.SEQCTRLTICKETID = 32;
        tSkip.SEQCTRLTICKETNAME = QStringLiteral("末步跳过终态校验票");
        tSkip.DEVSTATUSGROUPID = 1;
        tSkip.TARGETDEVSTATEID = 102;
        tSkip.DEALERRORTYPE = ErrorSkipIfSafe;
        tSkip.ERROREXPID = 9;
        tSkip.OVERTIME = 60;
        tSkip.MULTISRCTICKETPROPERTY = 1;
        SeqTicketItem sk1;
        sk1.SEQCTRLTICKETITEMID = 3201;
        sk1.SEQCTRLTICKETID = 32;
        sk1.SEQCTRLTICKETITEMNO = 1;
        sk1.SEQCTRLTICKETITEMDESC = QStringLiteral("末步可跳过检查项");
        sk1.ADDITIONALTYPE = StepCheck;
        sk1.CONFIRMCONDITIONID = 4;  // EQ(yx(1002), 0)，当前 1002=1 会超时
        sk1.AFFIRMTIME = 1;
        sk1.DEALERRORTYPE = ErrorSkipIfSafe;
        tSkip.items.append(sk1);
        cat.tickets.insert(32, tSkip);

        SeqEngine engine;
        engine.setCatalog(cat);
        QVector<SeqCommandRequest> sent;
        qint64 reqSeq = 2000;
        SeqCallbacks cb;
        cb.dispatchCommand = [&](const SeqCommandRequest &req, QString *) -> qint64 {
            sent.append(req);
            return ++reqSeq;
        };

        StartTicketRequest req;
        req.ticketId = 31;
        QString err;
        qint64 utc = 1700003000000LL;
        qint64 mono = 40000LL;
        check(engine.startTicket(req, &world, utc, mono, cb, &err), "SEQ-02a: start ticket 31");
        engine.tick(utc, mono, &world, world, &wfGate, cb);
        check(engine.state() == RunState::WaitManualConfirm &&
                  engine.snapshot().currentStepIndex == 0 && sent.isEmpty(),
              "SEQ-02a: WF rejection under ErrorPauseForHuman pauses on step 1");

        // 人工调用 confirm()：只能重试本步（回到 Pending，不跳到步 2，不标 Succeeded）！
        check(engine.confirm(utc + 100, mono + 100, &world, cb, &err),
              "SEQ-02a: confirm() triggers retry of failed step");
        check(engine.snapshot().currentStepIndex == 0 &&
                  engine.snapshot().steps.at(0).status == StepStatus::Pending &&
                  engine.state() == RunState::Running,
              "SEQ-02a: confirm() does NOT mark failed step Succeeded or skip to step 2");
        engine.tick(utc + 200, mono + 200, &world, world, &wfGate, cb);
        check(engine.state() == RunState::WaitManualConfirm &&
                  engine.snapshot().currentStepIndex == 0 && sent.isEmpty(),
              "SEQ-02a: retry still blocked by WF until breaker actually opens");
        engine.abort(QStringLiteral("人工中止"), utc + 300, cb);

        // SEQ-02b：ErrorSkipIfSafe 跳过末步 StepCheck 时必须仍校验 TARGETDEVSTATEID(102) -> 未达终态判 Failed！
        req.ticketId = 32;
        check(engine.startTicket(req, &world, utc + 400, mono + 400, cb, &err),
              "SEQ-02b: start ticket 32");
        engine.tick(utc + 400, mono + 400, &world, world, &wfGate, cb);
        engine.tick(utc + 2500, mono + 2500, &world, world, &wfGate, cb);
        check(engine.state() == RunState::Failed &&
                  engine.snapshot().steps.at(0).status == StepStatus::Skipped,
              "SEQ-02b: skipping final StepCheck still validates TARGETDEVSTATEID and fails");
    }

    // 3. SEQ-03：ERROREXPID 遇 Unknown / Error 故障安全拒预演、拒启并紧急中止（带撤选）。
    {
        MemoryWorld world;
        world.setYx(1001, 1.0, 0);
        world.setYx(1002, 1.0, 0);
        world.setYc(2001, 10.0, 0);
        world.setYx(1099, 0.0, arp::scada::quality::Invalid);  // 保护故障点坏品质 -> Unknown!

        SeqEngine engine;
        engine.setCatalog(makeCatalog());
        QVector<SeqCommandRequest> sent;
        qint64 reqSeq = 3000;
        SeqCallbacks cb;
        cb.dispatchCommand = [&](const SeqCommandRequest &req, QString *) -> qint64 {
            sent.append(req);
            return ++reqSeq;
        };

        const RehearsalReport unkRep =
            engine.rehearse(10, world, &world, &wfGate, QStringLiteral("甲"), QStringLiteral("乙"));
        check(!unkRep.passed, "SEQ-03: rehearse rejects when ERROREXPID is Unknown");

        StartTicketRequest req;
        req.ticketId = 10;
        QString err;
        check(!engine.startTicket(req, &world, 1700004000000LL, 50000LL, cb, &err),
              "SEQ-03: startTicket refuses when ERROREXPID is Unknown");

        // 正常启动后运行中 1099 品质变坏 -> tick 立即故障安全中止并发送 Cancel！
        world.setYx(1099, 0.0, 0);
        check(engine.startTicket(req, &world, 1700004000000LL, 50000LL, cb, &err),
              "SEQ-03: startTicket succeeds when ERROREXPID is valid 0");
        engine.tick(1700004000000LL, 50000LL, &world, world, &wfGate, cb);
        check(sent.size() == 1 && sent.last().controlStep == arp::scada::control_phase::Selected,
              "SEQ-03: step 1 selected before telemetry fault");
        world.setYx(1099, 0.0, arp::scada::quality::Invalid);
        engine.tick(1700004000100LL, 50100LL, &world, world, &wfGate, cb);
        check(engine.state() == RunState::Aborted && sent.size() == 2 &&
                  sent.last().controlStep == arp::scada::control_phase::Cancel,
              "SEQ-03: ERROREXPID becoming Unknown during execution fail-safe aborts and cancels");
    }

    // 4. SEQ-04：StartTicketRequest / SeqEngine 透传调度来源、调度通道与网络端点（含撤销命令）。
    {
        MemoryWorld world;
        world.setYx(1001, 1.0, 0);
        world.setYx(1002, 1.0, 0);
        world.setYc(2001, 10.0, 0);
        world.setYx(1099, 0.0, 0);

        SeqEngine engine;
        engine.setCatalog(makeCatalog());
        QVector<SeqCommandRequest> sent;
        qint64 reqSeq = 4000;
        SeqCallbacks cb;
        cb.dispatchCommand = [&](const SeqCommandRequest &req, QString *) -> qint64 {
            sent.append(req);
            return ++reqSeq;
        };

        StartTicketRequest req;
        req.ticketId = 10;
        req.commandSource = arp::rtdb::CommandSourceDispatch;
        req.sourceChannel = 7;
        req.peerEndpoint = QStringLiteral("192.0.2.10:2404 OA=2");
        QString err;
        check(engine.startTicket(req, &world, 1700005000000LL, 60000LL, cb, &err),
              "SEQ-04: start dispatch-originated ticket");
        engine.tick(1700005000000LL, 60000LL, &world, world, &wfGate, cb);
        check(sent.size() == 1 && sent.last().commandSource == arp::rtdb::CommandSourceDispatch &&
                  sent.last().sourceChannel == 7 &&
                  sent.last().peerEndpoint == QStringLiteral("192.0.2.10:2404 OA=2"),
              "SEQ-04: dispatched Select preserves dispatch source, channel and peerEndpoint");
        engine.abort(QStringLiteral("撤销溯源"), 1700005000100LL, cb);
        check(sent.size() == 2 && sent.last().controlStep == arp::scada::control_phase::Cancel &&
                  sent.last().commandSource == arp::rtdb::CommandSourceDispatch &&
                  sent.last().sourceChannel == 7 &&
                  sent.last().peerEndpoint == QStringLiteral("192.0.2.10:2404 OA=2"),
              "SEQ-04: Cancel also preserves original dispatch source, channel and peerEndpoint");
    }

    // 5. SEQ-05：无 EQUIPID 的 ARPSET（equipId=0, bayId=11, siteId=1）同样受间隔/全站挂牌与 BAYWFLOCKYXID 约束。
    {
        MemoryWorld world;
        world.setYx(1001, 0.0, 0);
        world.setYx(1002, 0.0, 0);
        world.setYx(1099, 0.0, 0);
        world.setYx(1088, 1.0, 0);  // 间隔 11 五防闭锁遥信置 1

        SeqCatalog cat = makeCatalog();
        ControlMeta noEquipSp = cat.setpoints.value(601);
        noEquipSp.signalId = 602;
        noEquipSp.equipId = 0;  // 刻意不填 EQUIPID，仅带 BAYID=11, SITEID=1
        noEquipSp.bayId = 11;
        noEquipSp.siteId = 1;
        cat.setpoints.insert(602, noEquipSp);

        SeqTicket tSp;
        tSp.SEQCTRLTICKETID = 35;
        tSp.SEQCTRLTICKETNAME = QStringLiteral("无设备号ARPSET校验票");
        tSp.DEVSTATUSGROUPID = 1;
        tSp.ERROREXPID = 9;
        tSp.SITEID = 1;
        tSp.BAYID = 11;
        tSp.MULTISRCTICKETPROPERTY = 1;
        SeqTicketItem spItem;
        spItem.SEQCTRLTICKETITEMID = 3501;
        spItem.SEQCTRLTICKETID = 35;
        spItem.SEQCTRLTICKETITEMNO = 1;
        spItem.SEQCTRLTICKETITEMDESC = QStringLiteral("无设备号定值区切换");
        spItem.ADDITIONALTYPE = StepSettingGroup;
        spItem.DEVICEID = 602;
        spItem.OPERTYPE = 2;
        spItem.ADDITIONALINFO = QStringLiteral("sg=2");
        tSp.items.append(spItem);
        cat.tickets.insert(35, tSp);

        SeqEngine engine;
        engine.setCatalog(cat);

        // 5a. 间隔五防闭锁遥信 BAYWFLOCKYXID=1088 为 1 -> 拒绝预演！
        arp::wf::WfTables bayLockTables = makeWfTables();
        bayLockTables.bays[0].BAYWFLOCKYXID = 1088;
        arp::wf::WfConfig bayLockCfg(bayLockTables);
        arp::wf::IntegratedChecker bayLockInt(&bayLockCfg, &wfRuleEval);
        arp::wf::Gate bayLockGate(&bayLockCfg, &bayLockInt);
        const RehearsalReport rLock = engine.rehearse(
            35, world, &world, &bayLockGate, QStringLiteral("甲"), QStringLiteral("乙"));
        check(!rLock.passed && rLock.summary.contains(QStringLiteral("间隔")),
              "SEQ-05: ARPSET with EQUIPID=0 blocked by CFGBAY.BAYWFLOCKYXID");

        // 5b. 间隔级挂牌（挂在同间隔 11 的设备 101 上）-> 拒绝无 EQUIPID 的 ARPSET 602！
        world.setYx(1088, 0.0, 0);
        arp::wf::WfTables baySignTables = makeWfTables();
        arp::CFGSIGNMODEL bayModel;
        bayModel.SIGNID = 10;
        bayModel.SIGNNAME = QStringLiteral("本间隔检修禁止操作");
        bayModel.BANOBJECT = arp::wf::kSignBanObjectBay;
        bayModel.BANTYPE = arp::wf::kSignBanAll;
        baySignTables.signModels.append(bayModel);
        arp::HISSIGNDATA baySign;
        baySign.ID = 10;
        baySign.MODELID = 10;
        baySign.EQUIPID = 101;  // 同属间隔 11
        baySign.SIGNONLINE = 1;
        baySignTables.activeSigns.append(baySign);
        arp::wf::WfConfig baySignCfg(baySignTables);
        arp::wf::IntegratedChecker baySignInt(&baySignCfg, &wfRuleEval);
        arp::wf::Gate baySignGate(&baySignCfg, &baySignInt);
        const RehearsalReport rSign = engine.rehearse(
            35, world, &world, &baySignGate, QStringLiteral("甲"), QStringLiteral("乙"));
        check(!rSign.passed && rSign.summary.contains(QStringLiteral("挂牌")),
              "SEQ-05: ARPSET with EQUIPID=0 blocked by bay-scope safety sign via BAYID");
    }

    // 6. SEQ-06：显式配置起始态/目标态但状态记录缺失或无有效公式时，严禁静默跳过，一律拒预演、拒启动、终态判失败。
    {
        MemoryWorld world;
        world.setYx(1001, 1.0, 0);
        world.setYx(1002, 1.0, 0);
        world.setYc(2001, 0.0, 0);
        world.setYx(1099, 0.0, 0);

        SeqCatalog cat = makeCatalog();
        DevStatus stNoFormula;
        stNoFormula.DEVSTATUSID = 109;
        stNoFormula.DEVSTATUSNAME = QStringLiteral("空公式状态");
        stNoFormula.DEVSTATUSGROUPID = 1;
        stNoFormula.DEVSTATUSINGROUPNO = 9;
        stNoFormula.DEVSTATUSFORMULAID = 0;
        cat.statuses.insert(stNoFormula.DEVSTATUSID, stNoFormula);

        // 6a. 起始态记录缺失 (999) 与起始态无公式 (109)。
        SeqTicket tBadSrc = cat.tickets.value(10);
        tBadSrc.SEQCTRLTICKETID = 60;
        tBadSrc.SOURCEDEVSTATEID = 999;
        cat.tickets.insert(60, tBadSrc);

        SeqTicket tZeroSrc = tBadSrc;
        tZeroSrc.SEQCTRLTICKETID = 61;
        tZeroSrc.SOURCEDEVSTATEID = 109;
        cat.tickets.insert(61, tZeroSrc);

        // 6b. 目标态记录缺失 (998) 与目标态无公式 (109)。
        SeqTicket tBadDst = cat.tickets.value(10);
        tBadDst.SEQCTRLTICKETID = 62;
        tBadDst.TARGETDEVSTATEID = 998;
        cat.tickets.insert(62, tBadDst);

        SeqTicket tZeroDst = tBadDst;
        tZeroDst.SEQCTRLTICKETID = 63;
        tZeroDst.TARGETDEVSTATEID = 109;
        cat.tickets.insert(63, tZeroDst);

        SeqEngine engine;
        engine.setCatalog(cat);
        SeqCallbacks cb;
        qint64 reqSeq = 6000;
        cb.dispatchCommand = [&](const SeqCommandRequest &, QString *) -> qint64 {
            return ++reqSeq;
        };

        check(!engine.rehearse(60, world, &world, &wfGate, QStringLiteral("甲"),
                               QStringLiteral("乙"))
                   .passed,
              "SEQ-06: rehearse rejects missing SOURCEDEVSTATEID record");
        check(!engine.rehearse(61, world, &world, &wfGate, QStringLiteral("甲"),
                               QStringLiteral("乙"))
                   .passed,
              "SEQ-06: rehearse rejects SOURCEDEVSTATEID with DEVSTATUSFORMULAID=0");
        check(!engine.rehearse(62, world, &world, &wfGate, QStringLiteral("甲"),
                               QStringLiteral("乙"))
                   .passed,
              "SEQ-06: rehearse rejects missing TARGETDEVSTATEID record");
        check(!engine.rehearse(63, world, &world, &wfGate, QStringLiteral("甲"),
                               QStringLiteral("乙"))
                   .passed,
              "SEQ-06: rehearse rejects TARGETDEVSTATEID with DEVSTATUSFORMULAID=0");

        QString err;
        StartTicketRequest sreq;
        sreq.ticketId = 60;
        check(!engine.startTicket(sreq, &world, 1700007000000LL, 70000LL, cb, &err),
              "SEQ-06: startTicket refuses missing SOURCEDEVSTATEID record");
        sreq.ticketId = 61;
        check(!engine.startTicket(sreq, &world, 1700007000000LL, 70000LL, cb, &err),
              "SEQ-06: startTicket refuses SOURCEDEVSTATEID with DEVSTATUSFORMULAID=0");
        sreq.ticketId = 62;
        check(!engine.startTicket(sreq, &world, 1700007000000LL, 70000LL, cb, &err),
              "SEQ-06: startTicket refuses missing TARGETDEVSTATEID record");
        sreq.ticketId = 63;
        check(!engine.startTicket(sreq, &world, 1700007000000LL, 70000LL, cb, &err),
              "SEQ-06: startTicket refuses TARGETDEVSTATEID with DEVSTATUSFORMULAID=0");

        // 6c. 运行末步完成进入 advanceAfterStep 时，若目标态记录无有效公式，终态校验必须判 Failed。
        SeqTicket tEndCheck;
        tEndCheck.SEQCTRLTICKETID = 64;
        tEndCheck.SEQCTRLTICKETNAME = QStringLiteral("终态公式缺失防御票");
        tEndCheck.DEVSTATUSGROUPID = 1;
        tEndCheck.MULTISRCTICKETPROPERTY = 1;
        tEndCheck.TARGETDEVSTATEID = 102;
        SeqTicketItem dItem;
        dItem.SEQCTRLTICKETITEMID = 6401;
        dItem.SEQCTRLTICKETID = 64;
        dItem.SEQCTRLTICKETITEMNO = 1;
        dItem.SEQCTRLTICKETITEMDESC = QStringLiteral("瞬时延时步");
        dItem.ADDITIONALTYPE = StepDelay;
        dItem.DELAYTIME = 0;
        tEndCheck.items.append(dItem);
        cat.tickets.insert(64, tEndCheck);
        engine.setCatalog(cat);

        sreq.ticketId = 64;
        check(engine.startTicket(sreq, &world, 1700007001000LL, 71000LL, cb, &err),
              "SEQ-06: startTicket 64 succeeds while target state 102 is valid");
        SeqCatalog brokenDstCat = cat;
        brokenDstCat.statuses[102].DEVSTATUSFORMULAID = 0;
        engine.setCatalog(brokenDstCat);
        engine.tick(1700007001100LL, 71100LL, &world, world, &wfGate, cb);
        check(engine.state() == RunState::Failed,
              "SEQ-06: advanceAfterStep fails ticket when TARGETDEVSTATEID loses valid formula");
    }

    // 7. SEQ-07（引擎侧）：定值区切换须待双确认与步后延时全部通过后才写 HTRLYSETTINGLOG，且双确认步补写单步审计。
    {
        MemoryWorld world;
        world.setYx(1001, 1.0, 0);
        world.setYx(1002, 0.0, 0);
        world.setYc(2001, 50.0, 0);
        world.setYx(1099, 0.0, 0);

        SeqCatalog cat = makeCatalog();
        SeqTicket tSgConfirm;
        tSgConfirm.SEQCTRLTICKETID = 70;
        tSgConfirm.SEQCTRLTICKETNAME = QStringLiteral("定值区待确认延时审计票");
        tSgConfirm.DEVSTATUSGROUPID = 1;
        tSgConfirm.MULTISRCTICKETPROPERTY = 1;
        tSgConfirm.OVERTIME = 60;

        // 步 1：带双确认的遥控步（核验 Confirming 完成后必须补写 recType=3 单步审计）。
        SeqTicketItem step1;
        step1.SEQCTRLTICKETITEMID = 7001;
        step1.SEQCTRLTICKETID = 70;
        step1.SEQCTRLTICKETITEMNO = 1;
        step1.SEQCTRLTICKETITEMDESC = QStringLiteral("断开101断路器并双确认");
        step1.ADDITIONALTYPE = StepControl;
        step1.DEVICEID = 501;
        step1.OPERTYPE = arp::scada::oper_type::Trip;
        step1.CONFIRMCONDITIONID = 3;
        step1.AFFIRMTIME = 10;
        tSgConfirm.items.append(step1);

        // 步 2：带双确认(CONFIRMCONDITIONID=4)与步后延时(DELAYTIME=2s)的定值区切换步。
        SeqTicketItem step2;
        step2.SEQCTRLTICKETITEMID = 7002;
        step2.SEQCTRLTICKETID = 70;
        step2.SEQCTRLTICKETITEMNO = 2;
        step2.SEQCTRLTICKETITEMDESC = QStringLiteral("切定值区至2区并确认延时");
        step2.ADDITIONALTYPE = StepSettingGroup;
        step2.DEVICEID = 601;
        step2.OPERTYPE = 2;
        step2.STATUSBEFOREOPER = 1;
        step2.ADDITIONALINFO = QStringLiteral("sg=2");
        step2.CONFIRMCONDITIONID = 4;  // EQ(yx(1002), 0)
        step2.DELAYTIME = 2;
        step2.AFFIRMTIME = 10;
        tSgConfirm.items.append(step2);
        cat.tickets.insert(70, tSgConfirm);

        SeqEngine engine;
        engine.setCatalog(cat);
        QVector<SeqAuditLogEntry> audits;
        QVector<RelaySettingLogEntry> sgLogs;
        qint64 reqSeq = 7000;
        SeqCallbacks cb;
        cb.dispatchCommand = [&](const SeqCommandRequest &, QString *) -> qint64 {
            return ++reqSeq;
        };
        cb.emitAuditLog = [&](const SeqAuditLogEntry &e) { audits.append(e); };
        cb.emitRelaySettingLog = [&](const RelaySettingLogEntry &e) { sgLogs.append(e); };

        world.setYx(1002, 1.0, 0);  // 先让步 2 的确认条件(yx(1002)==0)暂不满足
        StartTicketRequest sreq;
        sreq.ticketId = 70;
        sreq.useSbo = false;
        QString err;
        qint64 utc = 1700008000000LL;
        qint64 mono = 80000LL;
        check(engine.startTicket(sreq, &world, utc, mono, cb, &err), "SEQ-07: start ticket 70");
        engine.tick(utc, mono, &world, world, &wfGate, cb);
        engine.onControlResult(reqSeq, true, QStringLiteral("执行成功"), utc + 50, mono + 50,
                               &world, cb);
        check(engine.snapshot().steps.at(0).status == StepStatus::Confirming,
              "SEQ-07: step 1 enters Confirming");

        world.setYx(1001, 0.0, 0);
        world.setYc(2001, 0.1, 0);
        engine.tick(utc + 100, mono + 100, &world, world, &wfGate, cb);
        bool sawStep1Audit = false;
        for (int i = 0; i < audits.size(); ++i) {
            if (audits.at(i).recType == 3 &&
                audits.at(i).actSet == QStringLiteral("断开101断路器并双确认")) {
                sawStep1Audit = true;
            }
        }
        check(sawStep1Audit, "SEQ-07: step completing via Confirming emits recType=3 step audit");

        // 推进步 2：执行回执到达时因 CONFIRMCONDITIONID 未满足且有 DELAYTIME=2s，严禁提前写 HTRLYSETTINGLOG！
        engine.tick(utc + 150, mono + 150, &world, world, &wfGate, cb);
        engine.onControlResult(reqSeq, true, QStringLiteral("ActSG=2"), utc + 200, mono + 200,
                               &world, cb);
        check(engine.snapshot().steps.at(1).status == StepStatus::Confirming && sgLogs.isEmpty(),
              "SEQ-07: StepSettingGroup does NOT emit HTRLYSETTINGLOG before Confirming passes");

        // 满足确认条件 -> 进入 WaitingDelay(2s)，延时未满前仍不得写 HTRLYSETTINGLOG！
        world.setYx(1002, 0.0, 0);
        engine.tick(utc + 300, mono + 300, &world, world, &wfGate, cb);
        check(engine.snapshot().steps.at(1).status == StepStatus::WaitingDelay && sgLogs.isEmpty(),
              "SEQ-07: StepSettingGroup does NOT emit HTRLYSETTINGLOG before post-step DELAYTIME");

        // 2 秒延时满 -> 步 2 完成，此时才正式写入 HTRLYSETTINGLOG 与单步审计！
        engine.tick(utc + 2400, mono + 2400, &world, world, &wfGate, cb);
        check(engine.state() == RunState::Completed && sgLogs.size() == 1 &&
                  sgLogs.first().defGroup == 2 && sgLogs.first().utcMs == utc + 2400,
              "SEQ-07: StepSettingGroup emits HTRLYSETTINGLOG only after confirmation and delay");
    }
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
    testSecurityRegressions();
    std::printf("%s: passed=%d failed=%d\n", kProgramName, g_passed, g_failed);
    return g_failed == 0 ? arp::core::kExitOk : arp::core::kExitFailure;
}
