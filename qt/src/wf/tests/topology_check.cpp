/*
 * arp_wf_topology_check：一次电气拓扑防误（带电/接地岛、临时地线牌联动、双母线等电位倒母线、
 * 组合防误校验器）与 NS3000 原生风格规则翻译器自检（ctest wf_topology）。
 *
 * 用法：arp_wf_topology_check <arp_db_sqlite 驱动> <01_schema.sql> <wf_fixture.sql>
 *       arp_wf_topology_check --help | --version
 */

#include "check_support.h"

#include "arp/wf/gate.h"
#include "arp/wf/integrated_checker.h"
#include "arp/wf/ns3000_rule_translator.h"
#include "arp/wf/rule_evaluator.h"
#include "arp/wf/state_view.h"
#include "arp/wf/topology_checker.h"
#include "arp/wf/topology_graph.h"
#include "arp/wf/wf_config.h"
#include "arp/wf/wf_convention.h"

#include "arp/db/database.h"
#include "arp/scada/quality.h"

#include <QCoreApplication>
#include <QSet>
#include <QTemporaryDir>

#include <cstdio>
#include <limits>
#include <memory>

namespace arp {
namespace wf {
namespace {

const char kProgram[] = "arp_wf_topology_check";
const char kSummary[] = "一次电气拓扑防误与 NS3000 规则翻译自检";

CheckResult runChecker(Checker *checker, const OperationRequest &req, const StateView &view) {
    CheckResult out;
    checker->check(req, view, [&out](const CheckResult &r) { out = r; });
    return out;
}

// 构造典型双母线带母联接线图：
//   节点：1 电源A -> 10 母线I；2 电源B（可选独立源）-> 20 母线II；
//         30 母联中点A、31 母联中点B（母联：QS_Tie_I[501] - QF_Tie[502] - QS_Tie_II[503]）
//         40 间隔1中点、41 线路1中点、42 负荷1、99 大地
//   支路（间隔1出线）：
//         101 母线I刀闸 QS1_I (10 - 40, yx 1002)
//         102 母线II刀闸 QS1_II (20 - 40, yx 1003)
//         103 断路器 QF1 (40 - 41, yx 1001)
//         104 线路接地刀闸 QE1 (41 - 99, yx 1004)
//         105 负荷连接导线 (41 - 42, 常通)
TopologyGraph buildDualBusGraph(bool bus2HasIndependentSource) {
    TopologyGraph g;
    TopoNode src1;
    src1.nodeId = 1;
    src1.name = QStringLiteral("上级进线电源A");
    src1.kind = TopoNodeKind::Source;
    src1.alwaysEnergized = true;
    g.addNode(src1);

    TopoNode bus1;
    bus1.nodeId = 10;
    bus1.name = QStringLiteral("110kV I段母线");
    bus1.kind = TopoNodeKind::Bus;
    g.addNode(bus1);

    TopoNode bus2;
    bus2.nodeId = 20;
    bus2.name = QStringLiteral("110kV II段母线");
    bus2.kind = bus2HasIndependentSource ? TopoNodeKind::Source : TopoNodeKind::Bus;
    bus2.alwaysEnergized = bus2HasIndependentSource;
    g.addNode(bus2);

    TopoNode tieA;
    tieA.nodeId = 30;
    tieA.name = QStringLiteral("母联I侧");
    g.addNode(tieA);

    TopoNode tieB;
    tieB.nodeId = 31;
    tieB.name = QStringLiteral("母联II侧");
    g.addNode(tieB);

    TopoNode bayMid;
    bayMid.nodeId = 40;
    bayMid.name = QStringLiteral("出线1刀闸汇合点");
    g.addNode(bayMid);

    TopoNode lineNode;
    lineNode.nodeId = 41;
    lineNode.name = QStringLiteral("出线1线路侧");
    lineNode.equipId = 101;
    g.addNode(lineNode);

    TopoNode load1;
    load1.nodeId = 42;
    load1.name = QStringLiteral("出线1负荷");
    load1.kind = TopoNodeKind::Load;
    g.addNode(load1);

    TopoNode gnd;
    gnd.nodeId = 99;
    gnd.name = QStringLiteral("大地");
    gnd.kind = TopoNodeKind::Ground;
    g.addNode(gnd);

    TopoEdge feed;
    feed.edgeId = 1;
    feed.name = QStringLiteral("进线母线连线");
    feed.kind = TopoEdgeKind::Wire;
    feed.nodeA = 1;
    feed.nodeB = 10;
    feed.normallyClosed = true;
    g.addEdge(feed);

    TopoEdge qsTie1;
    qsTie1.edgeId = 501;
    qsTie1.equipId = 501;
    qsTie1.name = QStringLiteral("母联I母刀闸");
    qsTie1.kind = TopoEdgeKind::Disconnector;
    qsTie1.nodeA = 10;
    qsTie1.nodeB = 30;
    qsTie1.stateYxId = 5001;
    g.addEdge(qsTie1);

    TopoEdge qfTie;
    qfTie.edgeId = 502;
    qfTie.equipId = 502;
    qfTie.name = QStringLiteral("母联断路器");
    qfTie.kind = TopoEdgeKind::Breaker;
    qfTie.nodeA = 30;
    qfTie.nodeB = 31;
    qfTie.stateYxId = 5002;
    g.addEdge(qfTie);

    TopoEdge qsTie2;
    qsTie2.edgeId = 503;
    qsTie2.equipId = 503;
    qsTie2.name = QStringLiteral("母联II母刀闸");
    qsTie2.kind = TopoEdgeKind::Disconnector;
    qsTie2.nodeA = 31;
    qsTie2.nodeB = 20;
    qsTie2.stateYxId = 5003;
    g.addEdge(qsTie2);

    TopoEdge qs1;
    qs1.edgeId = 102;
    qs1.equipId = 102;
    qs1.name = QStringLiteral("出线1 I母刀闸");
    qs1.kind = TopoEdgeKind::Disconnector;
    qs1.nodeA = 10;
    qs1.nodeB = 40;
    qs1.stateYxId = 1002;
    qs1.currentYcId = 3001;
    g.addEdge(qs1);

    TopoEdge qs2;
    qs2.edgeId = 103;
    qs2.equipId = 103;
    qs2.name = QStringLiteral("出线1 II母刀闸");
    qs2.kind = TopoEdgeKind::Disconnector;
    qs2.nodeA = 20;
    qs2.nodeB = 40;
    qs2.stateYxId = 1003;
    g.addEdge(qs2);

    TopoEdge qf1;
    qf1.edgeId = 101;
    qf1.equipId = 101;
    qf1.name = QStringLiteral("出线1断路器");
    qf1.kind = TopoEdgeKind::Breaker;
    qf1.nodeA = 40;
    qf1.nodeB = 41;
    qf1.stateYxId = 1001;
    g.addEdge(qf1);

    TopoEdge qe1;
    qe1.edgeId = 104;
    qe1.equipId = 104;
    qe1.name = QStringLiteral("出线1接地刀闸");
    qe1.kind = TopoEdgeKind::GroundSwitch;
    qe1.nodeA = 41;
    qe1.nodeB = 99;
    qe1.stateYxId = 1004;
    g.addEdge(qe1);

    TopoEdge toLoad;
    toLoad.edgeId = 105;
    toLoad.name = QStringLiteral("出线电缆");
    toLoad.kind = TopoEdgeKind::Wire;
    toLoad.nodeA = 41;
    toLoad.nodeB = 42;
    toLoad.normallyClosed = true;
    g.addEdge(toLoad);

    return g;
}

void checkTopologyCoreRules(test::Checks &checks, const WfConfig &config) {
    checks.section(QStringLiteral("一次拓扑带电/接地岛、防误五项与双母线等电位倒母线"));
    const TopologyGraph g = buildDualBusGraph(false);
    TopologyChecker checker(&config, &g);

    // 初始：母联分位，出线1在 I 母运行（QS1_I=1, QF1=1, QS1_II=0, QE1=0）。
    SimulatedStateView view;
    view.setDigital(5001, 1);
    view.setDigital(5002, 0);
    view.setDigital(5003, 1);
    view.setDigital(1002, 1);
    view.setDigital(1003, 0);
    view.setDigital(1001, 1);
    view.setDigital(1004, 0);

    const TopoState liveState = g.evaluate(view);
    checks.expect(liveState.nodeEnergized.value(10) && liveState.nodeEnergized.value(40) &&
                      liveState.nodeEnergized.value(41) && !liveState.nodeEnergized.value(20) &&
                      !liveState.hasShortCircuit,
                  QStringLiteral("带电着色：I母与出线1带电，II母失电，无短路"));

    // 1. 第 3 防：出线1带电时严禁合接地刀闸 QE1(104)。
    OperationRequest closeQe;
    closeQe.EQUIPID = 104;
    closeQe.OPERTYPE = kOperTypeClose;
    CheckResult r = runChecker(&checker, closeQe, view);
    checks.expect(!r.allowed && r.source == CheckSource::Topology &&
                      r.message.contains(QStringLiteral("防带电合接地刀闸")),
                  QStringLiteral("带电合接地刀闸被拓扑防误拒绝：") + r.message);

    // 2. 第 2 防：母联未合且断路器 QF1 在合位，严禁带负荷拉 I 母刀闸 QS1_I(102)！
    OperationRequest openQs1;
    openQs1.EQUIPID = 102;
    openQs1.OPERTYPE = kOperTypeOpen;
    r = runChecker(&checker, openQs1, view);
    checks.expect(!r.allowed && r.source == CheckSource::Topology &&
                      r.message.contains(QStringLiteral("防带负荷拉隔离开关")),
                  QStringLiteral("断路器合位时拉 I 母刀闸被拒绝：") + r.message);

    // 3. 双母线等电位倒母线：合上母联断路器 QF_Tie(5002=1)，此时 II 母经母联与 I 母等电位！
    view.setDigital(5002, 1);
    const TopoState tieClosed = g.evaluate(view);
    checks.expect(tieClosed.nodeEnergized.value(20),
                  QStringLiteral("合母联后 II 母带电并与 I 母等电位"));

    OperationRequest closeQs2;
    closeQs2.EQUIPID = 103;
    closeQs2.OPERTYPE = kOperTypeClose;
    r = runChecker(&checker, closeQs2, view);
    checks.expect(r.allowed, QStringLiteral("双母线等电位倒母线：合 II 母刀闸合法放行"));

    // II 母刀闸合上后，拉 I 母刀闸同样存在经 II 母与母联的等电位旁通路径 -> 合法放行！
    view.setDigital(1003, 1);
    r = runChecker(&checker, openQs1, view);
    checks.expect(r.allowed, QStringLiteral("双母线等电位倒母线：拉 I 母刀闸合法放行"));

    // 此时若拉掉母联断路器（5002=0），I 母刀闸已分（1002=0），II 母失电；恢复 5002=1 后再拉 1002=0，
    // 尝试在 QF1 合位拉唯一运行刀闸 QS1_II(103)（无旁通）-> 必须拒绝！
    view.setDigital(1002, 0);
    OperationRequest openQs2;
    openQs2.EQUIPID = 103;
    openQs2.OPERTYPE = kOperTypeOpen;
    r = runChecker(&checker, openQs2, view);
    checks.expect(!r.allowed && r.message.contains(QStringLiteral("防带负荷拉隔离开关")),
                  QStringLiteral("无旁通路径且断路器合位，拉 II 母刀闸被拒绝：") + r.message);

    // 4. 断开断路器 QF1(1001=0) 后，拉 II 母刀闸合法；断路器分位后线路失电，合接地刀闸 QE1(104) 合法！
    view.setDigital(1001, 0);
    r = runChecker(&checker, openQs2, view);
    checks.expect(r.allowed, QStringLiteral("断路器分位后拉 II 母刀闸允许"));
    view.setDigital(1003, 0);
    r = runChecker(&checker, closeQe, view);
    checks.expect(r.allowed, QStringLiteral("线路停电隔离后合接地刀闸允许"));

    // 5. 第 4 防：接地刀闸合位（1004=1）时严禁合断路器 QF1(101)！
    view.setDigital(1004, 1);
    const TopoState gndState = g.evaluate(view);
    checks.expect(gndState.nodeGrounded.value(41) && !gndState.hasShortCircuit,
                  QStringLiteral("地刀合位后线路侧进入接地岛"));
    OperationRequest closeQf1;
    closeQf1.EQUIPID = 101;
    closeQf1.OPERTYPE = kOperTypeClose;
    r = runChecker(&checker, closeQf1, view);
    checks.expect(!r.allowed && r.message.contains(QStringLiteral("防带接地线")),
                  QStringLiteral("带接地刀闸合断路器被拒绝：") + r.message);

    // 6. 临时接地线挂牌联动：拉开实体地刀（1004=0），但给设备 101 挂一块「已接地（临时接地线）」牌（MODELID=99）！
    view.setDigital(1004, 0);
    WfTables signTables = config.tables();
    arp::HISSIGNDATA gndSign;
    gndSign.ID = 999;
    gndSign.MODELID = 99;
    gndSign.EQUIPID = 101;
    gndSign.SIGNONLINE = 1;
    signTables.activeSigns.append(gndSign);
    WfConfig signCfg(signTables);
    TopologyChecker groundTagChecker(&signCfg, &g);
    QSet<qint64> gndModels;
    gndModels.insert(99);
    groundTagChecker.setGroundSignModelIds(gndModels);
    r = runChecker(&groundTagChecker, closeQf1, view);
    checks.expect(!r.allowed && r.message.contains(QStringLiteral("防带接地线")),
                  QStringLiteral("挂临时接地线牌（无实体地刀遥信）同样触发拓扑防带地线合闸：") +
                      r.message);

    // 7. 遥测负荷电流兜底判据：即使断路器遥信误报分位，若刀闸电流遥测有效且 > 0.5A 仍禁拉刀闸！
    view.setDigital(1002, 1);
    view.setDigital(1001, 0);
    view.setAnalog(3001, 12.5);
    r = runChecker(&checker, openQs1, view);
    checks.expect(!r.allowed && r.message.contains(QStringLiteral("负荷电流")),
                  QStringLiteral("遥测监测到负荷电流 12.5A 时拒绝拉隔离开关：") + r.message);
    view.setAnalog(3001, 0.0);

    // 8. 故障安全：相邻开关遥信品质坏（IV）时拒绝操作！
    view.setDigital(1001, 0.0, scada::quality::Invalid);
    r = runChecker(&checker, openQs1, view);
    checks.expect(!r.allowed && r.message.contains(QStringLiteral("状态不明")),
                  QStringLiteral("相关一次设备遥信品质不可用时 fail-safe 拒绝：") + r.message);

    // 9. 独立双电源严禁用隔离开关直接合环并列（无旁通路径）！
    const TopologyGraph dualSrc = buildDualBusGraph(true);
    TopologyChecker dualSrcChecker(&config, &dualSrc);
    SimulatedStateView srcView;
    srcView.setDigital(5001, 1);
    srcView.setDigital(5002, 0);
    srcView.setDigital(5003, 1);
    srcView.setDigital(1002, 1);
    srcView.setDigital(1003, 0);
    srcView.setDigital(1001, 0);
    srcView.setDigital(1004, 0);
    r = runChecker(&dualSrcChecker, closeQs2, srcView);
    checks.expect(!r.allowed && r.message.contains(QStringLiteral("合环或并列")),
                  QStringLiteral("禁止用隔离开关直接合环并列两独立电源：") + r.message);
}

void checkCompositeAndNs3000Translator(test::Checks &checks, const WfConfig &config) {
    checks.section(QStringLiteral("组合校验器（拓扑+公式）与 NS3000 原生风格规则翻译"));
    const TopologyGraph g = buildDualBusGraph(false);
    TopologyChecker topo(&config, &g);
    LuaRuleEvaluator eval;
    IntegratedChecker formula(&config, &eval);
    CompositeChecker composite(&topo, &formula);
    Gate gate(&config, &composite);

    // 出线1停电隔离，拓扑允许合 QF1(101)，但夹具规则 7 要求手动刀闸 1006=1：
    // 设 1006=0 -> 拓扑通过，组合校验器在公式规则 7 处拦截！
    SimulatedStateView view;
    view.setDigital(5001, 0);
    view.setDigital(5002, 0);
    view.setDigital(5003, 0);
    view.setDigital(1001, 0);
    view.setDigital(1002, 1);
    view.setDigital(1003, 0);
    view.setDigital(1004, 0);
    view.setDigital(1006, 0);
    OperationRequest closeQf1;
    closeQf1.EQUIPID = 101;
    closeQf1.CTRLSIGNALID = 2001;
    closeQf1.OPERTYPE = kOperTypeClose;
    CheckResult r = runChecker(&gate, closeQf1, view);
    checks.expect(!r.allowed && r.source == CheckSource::Rule && r.RULEID == 7,
                  QStringLiteral("组合校验器：拓扑通过后再经公式规则 7 拦截：") + r.message);

    // 设 1006=1 -> 拓扑与公式双重通过！
    view.setDigital(1006, 1);
    r = runChecker(&gate, closeQf1, view);
    checks.expect(r.allowed && r.wfResult == WfResultPassed,
                  QStringLiteral("组合校验器：拓扑与公式全部满足放行"));

    // NS3000 规则翻译器 + LuaRuleEvaluator 实测
    Ns3000RuleTranslator translator;
    LuaRuleEvaluator nsEval(&translator);
    QString lua;
    QString err;
    checks.expect(translator.toLua(QStringLiteral("YX[1001] == 0 && YX(1004) != 1 && !(@1003 == 1)"),
                                   &lua, &err),
                  QStringLiteral("翻译 C/SCADA 风格布尔公式成功：") + lua);
    RuleOutcome o1 = nsEval.evaluate(QStringLiteral("YX[1001] == 0 && YX(1004) != 1 && !(@1003 == 1)"),
                                     view);
    checks.expect(o1.verdict == RuleOutcome::Verdict::Satisfied,
                  QStringLiteral("翻译后的 C 风格公式求值为满足"));

    view.setDigital(1004, 1);
    RuleOutcome o2 = nsEval.evaluate(QStringLiteral("YX[1001] = 0 AND YX[1004] <> 1"), view);
    checks.expect(o2.verdict == RuleOutcome::Verdict::Violated,
                  QStringLiteral("翻译后的 AND/<>/单等号公式在条件不满足时判违反"));

    // 既有 ALL/NEED 写法原样透传，保留负提示编码！
    RuleOutcome o3 = nsEval.evaluate(QStringLiteral("NEED(EQ(yx(1004), 0), 14)"), view);
    checks.expect(o3.verdict == RuleOutcome::Verdict::Violated && o3.warningCode == 14,
                  QStringLiteral("既有 Lua ALL/NEED 表达式原样透传并保留提示编码 14"));

    // 括号不匹配拒绝
    checks.expect(!translator.toLua(QStringLiteral("(YX[1001] == 0"), &lua, &err),
                  QStringLiteral("未闭合括号表达式被翻译器安全拒绝"));

    // WF-01 回归：数值 0/1/MISSING 完整真值表与混用语法（杜绝 Lua 原生 and/or/not 把 0 当真值放行）。
    {
        SimulatedStateView tv;
        tv.setDigital(1101, 0);
        tv.setDigital(1102, 1);
        tv.setDigital(1103, 0, scada::quality::Invalid);
        // 1104 缺失（不在断面）

        // AND / && 真值表：0&&0=0, 0&&1=0（关键！修复前曾误放行）, 1&&0=0, 1&&1=1, 含 MISSING 一律 Unknown
        checks.expect(nsEval.evaluate(QStringLiteral("YX[1101] && YX[1101]"), tv).verdict ==
                          RuleOutcome::Verdict::Violated,
                      QStringLiteral("WF-01: 0 && 0 -> Violated"));
        checks.expect(nsEval.evaluate(QStringLiteral("YX[1101] && YX[1102]"), tv).verdict ==
                          RuleOutcome::Verdict::Violated,
                      QStringLiteral("WF-01: 0 && 1 -> Violated（杜绝数值 0 按真值放行）"));
        checks.expect(nsEval.evaluate(QStringLiteral("YX[1102] AND YX[1101]"), tv).verdict ==
                          RuleOutcome::Verdict::Violated,
                      QStringLiteral("WF-01: 1 AND 0 -> Violated"));
        checks.expect(nsEval.evaluate(QStringLiteral("YX[1102] && YX[1102]"), tv).verdict ==
                          RuleOutcome::Verdict::Satisfied,
                      QStringLiteral("WF-01: 1 && 1 -> Satisfied"));
        checks.expect(nsEval.evaluate(QStringLiteral("YX[1101] && YX[1103]"), tv).verdict ==
                          RuleOutcome::Verdict::StateUnknown,
                      QStringLiteral("WF-01: 0 && INVALID -> StateUnknown"));
        checks.expect(nsEval.evaluate(QStringLiteral("YX[1102] && YX[1104]"), tv).verdict ==
                          RuleOutcome::Verdict::StateUnknown,
                      QStringLiteral("WF-01: 1 && MISSING -> StateUnknown"));
        checks.expect(nsEval.evaluate(QStringLiteral("YX[1104] AND YX[1102]"), tv).verdict ==
                          RuleOutcome::Verdict::StateUnknown,
                      QStringLiteral("WF-01: MISSING AND 1 -> StateUnknown"));

        // OR / || 真值表：0||0=0, 0||1=1（修复前 0 or 1 得 0）, 1||0=1, 1||1=1, 含 MISSING 一律 Unknown
        checks.expect(nsEval.evaluate(QStringLiteral("YX[1101] || YX[1101]"), tv).verdict ==
                          RuleOutcome::Verdict::Violated,
                      QStringLiteral("WF-01: 0 || 0 -> Violated"));
        checks.expect(nsEval.evaluate(QStringLiteral("YX[1101] || YX[1102]"), tv).verdict ==
                          RuleOutcome::Verdict::Satisfied,
                      QStringLiteral("WF-01: 0 || 1 -> Satisfied"));
        checks.expect(nsEval.evaluate(QStringLiteral("YX[1102] OR YX[1101]"), tv).verdict ==
                          RuleOutcome::Verdict::Satisfied,
                      QStringLiteral("WF-01: 1 OR 0 -> Satisfied"));
        checks.expect(nsEval.evaluate(QStringLiteral("YX[1102] || YX[1102]"), tv).verdict ==
                          RuleOutcome::Verdict::Satisfied,
                      QStringLiteral("WF-01: 1 || 1 -> Satisfied"));
        checks.expect(nsEval.evaluate(QStringLiteral("YX[1101] || YX[1104]"), tv).verdict ==
                          RuleOutcome::Verdict::StateUnknown,
                      QStringLiteral("WF-01: 0 || MISSING -> StateUnknown"));
        checks.expect(nsEval.evaluate(QStringLiteral("YX[1102] || YX[1103]"), tv).verdict ==
                          RuleOutcome::Verdict::StateUnknown,
                      QStringLiteral("WF-01: 1 || INVALID -> StateUnknown"));

        // NOT / ! 真值表：!0=1（修复前 not 0 得 false）, !1=0, !MISSING=Unknown
        checks.expect(nsEval.evaluate(QStringLiteral("!YX[1101]"), tv).verdict ==
                          RuleOutcome::Verdict::Satisfied,
                      QStringLiteral("WF-01: !0 -> Satisfied"));
        checks.expect(nsEval.evaluate(QStringLiteral("NOT YX[1102]"), tv).verdict ==
                          RuleOutcome::Verdict::Violated,
                      QStringLiteral("WF-01: NOT 1 -> Violated"));
        checks.expect(nsEval.evaluate(QStringLiteral("!YX[1103]"), tv).verdict ==
                          RuleOutcome::Verdict::StateUnknown,
                      QStringLiteral("WF-01: !INVALID -> StateUnknown"));
        checks.expect(nsEval.evaluate(QStringLiteral("NOT YX[1104]"), tv).verdict ==
                          RuleOutcome::Verdict::StateUnknown,
                      QStringLiteral("WF-01: NOT MISSING -> StateUnknown"));

        // 混用语法（收紧第 32 行透传判定：AND/OR/NOT/!/=/YX( 不再误透传）
        const RuleOutcome mix1 =
            nsEval.evaluate(QStringLiteral("NEED(YX(1101) = 1, 14)"), tv);
        checks.expect(mix1.verdict == RuleOutcome::Verdict::Violated && mix1.warningCode == 14,
                      QStringLiteral("WF-01: NEED(YX(1101) = 1, 14) 正确翻译并保留提示码 14"));
        const RuleOutcome mix2 =
            nsEval.evaluate(QStringLiteral("EQ(yx(1101), 0) AND EQ(yx(1102), 1)"), tv);
        checks.expect(mix2.verdict == RuleOutcome::Verdict::Satisfied,
                      QStringLiteral("WF-01: EQ(...) AND EQ(...) 混用语法正确翻译为满足"));
        const RuleOutcome mix3 =
            nsEval.evaluate(QStringLiteral("EQ(yx(1101), 0) AND EQ(yx(1102), 0)"), tv);
        checks.expect(mix3.verdict == RuleOutcome::Verdict::Violated,
                      QStringLiteral("WF-01: EQ(...) AND EQ(...) 假分支判违反"));
        const RuleOutcome mix4 =
            nsEval.evaluate(QStringLiteral("NEED(NOT YX(1102), 11)"), tv);
        checks.expect(mix4.verdict == RuleOutcome::Verdict::Violated && mix4.warningCode == 11,
                      QStringLiteral("WF-01: NEED(NOT YX(1102), 11) 正确翻译并保留提示码 11"));
        const RuleOutcome mix5 =
            nsEval.evaluate(QStringLiteral("NEED(!YX(1101), 11)"), tv);
        checks.expect(mix5.verdict == RuleOutcome::Verdict::Satisfied,
                      QStringLiteral("WF-01: NEED(!YX(1101), 11) 在 YX=0 时满足"));
        const RuleOutcome mix6 =
            nsEval.evaluate(QStringLiteral("ALL(NEED(YX(1101) = 0, 11), NEED(YX(1102) = 1, 12))"),
                            tv);
        checks.expect(mix6.verdict == RuleOutcome::Verdict::Satisfied,
                      QStringLiteral("WF-01: ALL(NEED(YX(...)=...), ...) 混用语法正确满足"));

        // NEED() 返回负提示码与 && / || 混用：绝不可因 -code ~= 0 被 WF_AND/WF_OR 误判为真（fail-open）！
        const RuleOutcome needAndFail1 = nsEval.evaluate(
            QStringLiteral("NEED(YX(1102) = 0, 11) && NEED(YX(1101) = 0, 12)"), tv);
        checks.expect(needAndFail1.verdict == RuleOutcome::Verdict::Violated &&
                          needAndFail1.warningCode == 11,
                      QStringLiteral("WF-01: NEED 违反(-11) && NEED 满足(1) 判违反并保留提示码 11"));
        const RuleOutcome needAndFail2 = nsEval.evaluate(
            QStringLiteral("NEED(YX(1101) = 0, 11) && NEED(YX(1102) = 0, 12)"), tv);
        checks.expect(needAndFail2.verdict == RuleOutcome::Verdict::Violated &&
                          needAndFail2.warningCode == 12,
                      QStringLiteral("WF-01: NEED 满足(1) && NEED 违反(-12) 判违反并保留提示码 12"));
        const RuleOutcome needOrBothFail = nsEval.evaluate(
            QStringLiteral("NEED(YX(1102) = 0, 11) || NEED(YX(1101) = 1, 12)"), tv);
        checks.expect(needOrBothFail.verdict == RuleOutcome::Verdict::Violated &&
                          needOrBothFail.warningCode == 11,
                      QStringLiteral("WF-01: NEED 违反(-11) || NEED 违反(-12) 判违反并保留提示码 11"));
        const RuleOutcome needOrOnePass = nsEval.evaluate(
            QStringLiteral("NEED(YX(1102) = 0, 11) || NEED(YX(1101) = 0, 12)"), tv);
        checks.expect(needOrOnePass.verdict == RuleOutcome::Verdict::Satisfied,
                      QStringLiteral("WF-01: NEED 违反(-11) || NEED 满足(1) 判满足"));

        // 遥测或表达式产出 NaN / Inf：严格故障安全返回 StateUnknown，不得因 NaN ~= 0 放行！
        tv.setAnalog(2101, std::numeric_limits<double>::quiet_NaN());
        const RuleOutcome nanAnd =
            nsEval.evaluate(QStringLiteral("YC(2101) && YX(1102)"), tv);
        checks.expect(nanAnd.verdict == RuleOutcome::Verdict::StateUnknown,
                      QStringLiteral("WF-01: YC=NaN && 1 判 StateUnknown（不放行）"));
        const RuleOutcome nanOr =
            nsEval.evaluate(QStringLiteral("YC(2101) || YX(1101)"), tv);
        checks.expect(nanOr.verdict == RuleOutcome::Verdict::StateUnknown,
                      QStringLiteral("WF-01: YC=NaN || 0 判 StateUnknown（不放行）"));
        const RuleOutcome rawNanAnd =
            nsEval.evaluate(QStringLiteral("WF_AND(0/0, 1)"), tv);
        checks.expect(rawNanAnd.verdict == RuleOutcome::Verdict::StateUnknown,
                      QStringLiteral("WF-01: WF_AND(0/0, 1) 判 StateUnknown（不放行）"));
        const RuleOutcome rawInfOr =
            nsEval.evaluate(QStringLiteral("WF_OR(1/0, 0)"), tv);
        checks.expect(rawInfOr.verdict == RuleOutcome::Verdict::StateUnknown,
                      QStringLiteral("WF-01: WF_OR(1/0, 0) 判 StateUnknown（不放行）"));
    }
}

void checkWf02AndWf03Regressions(test::Checks &checks, const WfConfig &config) {
    checks.section(QStringLiteral("WF-02 未知电源节点故障安全 与 WF-03 待合开关自身挂临时地线牌拦截"));

    // WF-02：构造带 liveYxId 的电源节点，验证缺失与坏品质在三类核心防误场景均故障安全拒绝。
    {
        TopologyGraph g;
        TopoNode srcA;
        srcA.nodeId = 1;
        srcA.name = QStringLiteral("进线电源A");
        srcA.kind = TopoNodeKind::Source;
        srcA.liveYxId = 8001;
        g.addNode(srcA);

        TopoNode bus;
        bus.nodeId = 2;
        bus.name = QStringLiteral("10kV母线");
        bus.kind = TopoNodeKind::Bus;
        g.addNode(bus);

        TopoNode loadSide;
        loadSide.nodeId = 3;
        loadSide.name = QStringLiteral("出线刀闸负荷侧");
        loadSide.kind = TopoNodeKind::Bus;
        g.addNode(loadSide);

        TopoNode load;
        load.nodeId = 4;
        load.name = QStringLiteral("出线负荷");
        load.kind = TopoNodeKind::Load;
        g.addNode(load);

        TopoNode earth;
        earth.nodeId = 99;
        earth.name = QStringLiteral("大地");
        earth.kind = TopoNodeKind::Ground;
        g.addNode(earth);

        TopoNode srcB;
        srcB.nodeId = 5;
        srcB.name = QStringLiteral("备用进线电源B");
        srcB.kind = TopoNodeKind::Source;
        srcB.liveYxId = 8002;
        g.addNode(srcB);

        TopoEdge feed;
        feed.edgeId = 1;
        feed.kind = TopoEdgeKind::Wire;
        feed.nodeA = 1;
        feed.nodeB = 2;
        feed.normallyClosed = true;
        g.addEdge(feed);

        TopoEdge qs;
        qs.edgeId = 2;
        qs.equipId = 8102;
        qs.name = QStringLiteral("出线刀闸QS");
        qs.kind = TopoEdgeKind::Disconnector;
        qs.nodeA = 2;
        qs.nodeB = 3;
        qs.stateYxId = 8102;
        g.addEdge(qs);

        TopoEdge qf;
        qf.edgeId = 3;
        qf.equipId = 8103;
        qf.name = QStringLiteral("出线断路器QF");
        qf.kind = TopoEdgeKind::Breaker;
        qf.nodeA = 3;
        qf.nodeB = 4;
        qf.stateYxId = 8103;
        g.addEdge(qf);

        TopoEdge qe;
        qe.edgeId = 4;
        qe.equipId = 8104;
        qe.name = QStringLiteral("母线接地刀闸QE");
        qe.kind = TopoEdgeKind::GroundSwitch;
        qe.nodeA = 2;
        qe.nodeB = 99;
        qe.stateYxId = 8104;
        g.addEdge(qe);

        TopoEdge tieQs;
        tieQs.edgeId = 5;
        tieQs.equipId = 8105;
        tieQs.name = QStringLiteral("联络刀闸QS_Tie");
        tieQs.kind = TopoEdgeKind::Disconnector;
        tieQs.nodeA = 2;
        tieQs.nodeB = 5;
        tieQs.stateYxId = 8105;
        g.addEdge(tieQs);

        TopologyChecker checker(&config, &g);

        // 场景 A：电源A liveYxId(8001) 缺失 -> nodeUnknown=true、reachesLiveSource=true，
        // 严禁按无电放行合地刀 QE(8104) 与带负荷拉刀闸 QS(8102)！
        SimulatedStateView view;
        view.setDigital(8102, 1);  // QS 合
        view.setDigital(8103, 1);  // QF 合
        view.setDigital(8104, 0);  // QE 分
        view.setDigital(8105, 0);  // 联络刀闸分
        view.setDigital(8002, 0);  // 电源B 确知无电
        const TopoState stMiss = g.evaluate(view);
        checks.expect(stMiss.nodeUnknown.value(1, false) && stMiss.nodeEnergized.value(1, false),
                      QStringLiteral("WF-02: 电源A liveYxId 缺失时 nodeUnknown=true 且保守按带电处理"));
        checks.expect(g.reachesLiveSource(2, 4, stMiss, view),
                      QStringLiteral("WF-02: reachesLiveSource 遇缺失电源遥信返回 true（不按无电放行）"));

        OperationRequest closeQe;
        closeQe.EQUIPID = 8104;
        closeQe.OPERTYPE = kOperTypeClose;
        CheckResult r = runChecker(&checker, closeQe, view);
        checks.expect(!r.allowed && r.message.contains(QStringLiteral("状态不明")),
                      QStringLiteral("WF-02: 电源遥信缺失时拒绝合地刀：") + r.message);

        OperationRequest openQs;
        openQs.EQUIPID = 8102;
        openQs.OPERTYPE = kOperTypeOpen;
        r = runChecker(&checker, openQs, view);
        checks.expect(!r.allowed && r.message.contains(QStringLiteral("状态不明")),
                      QStringLiteral("WF-02: 电源遥信缺失时拒绝拉刀闸：") + r.message);

        // 场景 B：电源A 确知带电(1)，电源B liveYxId(8002) 坏品质(Invalid) -> 禁止用联络刀闸合环！
        view.setDigital(8001, 1);
        view.setDigital(8002, 0, scada::quality::Invalid);
        OperationRequest closeTie;
        closeTie.EQUIPID = 8105;
        closeTie.OPERTYPE = kOperTypeClose;
        r = runChecker(&checker, closeTie, view);
        checks.expect(!r.allowed && r.message.contains(QStringLiteral("状态不明")),
                      QStringLiteral("WF-02: 备用电源遥信坏品质时拒绝非同期合环：") + r.message);

        // 电源A/B 均确知无电且品质正常后，合地刀与拉刀闸放行。
        view.setDigital(8001, 0);
        view.setDigital(8002, 0);
        r = runChecker(&checker, closeQe, view);
        checks.expect(r.allowed, QStringLiteral("WF-02: 电源确知无电且品质有效时允许合地刀"));
    }

    // WF-03：临时接地线牌直接挂在待合开关自身（且两端节点 equipId 均为 0），
    // 不得被 sideIsGrounded 的 ignoreEdgeId 跳过！
    {
        TopologyGraph g;
        TopoNode busA;
        busA.nodeId = 10;
        busA.name = QStringLiteral("母线侧");
        busA.kind = TopoNodeKind::Bus;
        g.addNode(busA);

        TopoNode lineB;
        lineB.nodeId = 20;
        lineB.name = QStringLiteral("线路侧");
        lineB.kind = TopoNodeKind::Bus;
        // 刻意保持 equipId = 0，确保两端节点本身不带接地线牌，仅待合断路器自身挂临时接地线牌！
        g.addNode(lineB);

        TopoEdge qf;
        qf.edgeId = 301;
        qf.equipId = 9301;
        qf.name = QStringLiteral("独立断路器QF9301");
        qf.kind = TopoEdgeKind::Breaker;
        qf.nodeA = 10;
        qf.nodeB = 20;
        qf.stateYxId = 9301;
        g.addEdge(qf);

        WfTables tables = config.tables();
        arp::HISSIGNDATA gndTag;
        gndTag.ID = 9301;
        gndTag.MODELID = 99;
        gndTag.EQUIPID = 9301;
        gndTag.SIGNONLINE = 1;
        tables.activeSigns.append(gndTag);
        WfConfig signCfg(tables);

        TopologyChecker checker(&signCfg, &g);
        QSet<qint64> gndModels;
        gndModels.insert(99);
        checker.setGroundSignModelIds(gndModels);

        SimulatedStateView view;
        view.setDigital(9301, 0);
        OperationRequest closeQf;
        closeQf.EQUIPID = 9301;
        closeQf.OPERTYPE = kOperTypeClose;
        const CheckResult r = runChecker(&checker, closeQf, view);
        checks.expect(!r.allowed && r.source == CheckSource::Topology &&
                          r.message.contains(QStringLiteral("临时接地线")),
                      QStringLiteral("WF-03: 临时接地线牌直接挂在待合开关自身时强制拦截合闸：") +
                          r.message);
    }
}

void checkLoadSwitchAndFuseTopology(test::Checks &checks, const WfConfig &config) {
    checks.section(QStringLiteral("负荷开关与熔断器拓扑防误（带负荷开断、防带接地合闸、熔断隔离）"));

    // 10kV 箱变典型进线：电源A(1) - 负荷开关LBS(201, yx 6001) - 节点(2) - 熔断器FU(202, yx 6002) - 负荷(3)；
    // 接地刀闸 QE(203, yx 6003) 接节点(2)-大地(99)；另有独立电源B(4) 经负荷开关 LBS_Tie(204, yx 6004) 接节点(2)。
    TopologyGraph g;
    TopoNode srcA;
    srcA.nodeId = 1;
    srcA.name = QStringLiteral("10kV进线A");
    srcA.kind = TopoNodeKind::Source;
    srcA.alwaysEnergized = true;
    g.addNode(srcA);

    TopoNode mid;
    mid.nodeId = 2;
    mid.name = QStringLiteral("箱变高压节点");
    mid.kind = TopoNodeKind::Bus;
    g.addNode(mid);

    TopoNode load;
    load.nodeId = 3;
    load.name = QStringLiteral("箱变负荷");
    load.kind = TopoNodeKind::Load;
    g.addNode(load);

    TopoNode srcB;
    srcB.nodeId = 4;
    srcB.name = QStringLiteral("10kV备用电源B");
    srcB.kind = TopoNodeKind::Source;
    srcB.alwaysEnergized = true;
    g.addNode(srcB);

    TopoNode earth;
    earth.nodeId = 99;
    earth.name = QStringLiteral("大地");
    earth.kind = TopoNodeKind::Ground;
    g.addNode(earth);

    TopoEdge lbs;
    lbs.edgeId = 201;
    lbs.equipId = 9201;
    lbs.name = QStringLiteral("负荷开关LBS1");
    lbs.kind = TopoEdgeKind::LoadSwitch;
    lbs.nodeA = 1;
    lbs.nodeB = 2;
    lbs.stateYxId = 6001;
    g.addEdge(lbs);

    TopoEdge fuse;
    fuse.edgeId = 202;
    fuse.equipId = 9202;
    fuse.name = QStringLiteral("高压熔断器FU1");
    fuse.kind = TopoEdgeKind::Fuse;
    fuse.nodeA = 2;
    fuse.nodeB = 3;
    fuse.stateYxId = 6002;
    g.addEdge(fuse);

    TopoEdge qe;
    qe.edgeId = 203;
    qe.equipId = 9203;
    qe.name = QStringLiteral("地刀QE");
    qe.kind = TopoEdgeKind::GroundSwitch;
    qe.nodeA = 2;
    qe.nodeB = 99;
    qe.stateYxId = 6003;
    g.addEdge(qe);

    TopoEdge lbsTie;
    lbsTie.edgeId = 204;
    lbsTie.equipId = 9204;
    lbsTie.name = QStringLiteral("联络负荷开关LBS2");
    lbsTie.kind = TopoEdgeKind::LoadSwitch;
    lbsTie.nodeA = 4;
    lbsTie.nodeB = 2;
    lbsTie.stateYxId = 6004;
    g.addEdge(lbsTie);

    TopologyChecker checker(&config, &g);
    SimulatedStateView view;
    view.setDigital(6001, 1);  // LBS1 合
    view.setDigital(6002, 1);  // FU1 完好
    view.setDigital(6003, 0);  // QE 分
    view.setDigital(6004, 0);  // LBS2 分

    // 1. 负荷开关允许直接带负荷分闸
    OperationRequest openLbs;
    openLbs.EQUIPID = 9201;
    openLbs.OPERTYPE = kOperTypeOpen;
    CheckResult r = runChecker(&checker, openLbs, view);
    checks.expect(r.allowed, QStringLiteral("负荷开关允许正常带负荷分闸"));

    // 2. 跌落式熔断器严禁带负荷拉闸
    OperationRequest openFuse;
    openFuse.EQUIPID = 9202;
    openFuse.OPERTYPE = kOperTypeOpen;
    r = runChecker(&checker, openFuse, view);
    checks.expect(!r.allowed && r.message.contains(QStringLiteral("防带负荷拉熔断器")),
                  QStringLiteral("跌落式熔断器带负荷拉闸被拒：") + r.message);

    // 3. 熔断器熔断（遥信 0）后隔离下游带电
    view.setDigital(6002, 0);
    const TopoState blown = g.evaluate(view);
    checks.expect(blown.nodeEnergized.value(2) && !blown.nodeEnergized.value(3),
                  QStringLiteral("熔断器熔断后下游负荷节点失电隔离"));

    // 4. 联络负荷开关严禁非同期合环并列两个独立带电电源
    OperationRequest closeLbsTie;
    closeLbsTie.EQUIPID = 9204;
    closeLbsTie.OPERTYPE = kOperTypeClose;
    r = runChecker(&checker, closeLbsTie, view);
    checks.expect(!r.allowed && r.message.contains(QStringLiteral("合环或并列")),
                  QStringLiteral("禁止用负荷开关直接合环并列两独立电源：") + r.message);

    // 5. 地刀合位时负荷开关严禁带接地合闸
    view.setDigital(6001, 0);
    view.setDigital(6003, 1);
    OperationRequest closeLbs;
    closeLbs.EQUIPID = 9201;
    closeLbs.OPERTYPE = kOperTypeClose;
    r = runChecker(&checker, closeLbs, view);
    checks.expect(!r.allowed && r.message.contains(QStringLiteral("防带接地线")),
                  QStringLiteral("地刀合位时拒绝负荷开关合闸：") + r.message);
}

class DeferredPassChecker : public Checker {
public:
    void check(const OperationRequest &, const StateView &, Callback done) override {
        pendingDone = done;
    }

    void triggerPass() {
        if (pendingDone) {
            CheckResult ok;
            ok.allowed = true;
            ok.wfResult = WfResultPassed;
            ok.source = CheckSource::Device;
            Callback cb = pendingDone;
            pendingDone = Callback();
            cb(ok);
        }
    }

    Callback pendingDone;
};

void checkWf04AndAsyncCompositeRegressions(test::Checks &checks, const WfConfig &config) {
    checks.section(QStringLiteral("WF-04 双电源直接联络刀闸解环拦截与等电位倒母放行 + WF-08 异步组合校验防 UAF"));

    // 1. WF-04：两独立带电电源仅经直接联络刀闸连接（无 Load 节点且旁路断路器在分位）时，非等电位拉刀闸解环必须拒绝；
    //    合上旁路断路器形成等电位旁通后，倒母线拉刀闸合法放行！
    {
        TopologyGraph g;
        TopoNode srcA;
        srcA.nodeId = 1;
        srcA.name = QStringLiteral("独立电源A");
        srcA.kind = TopoNodeKind::Source;
        srcA.alwaysEnergized = true;
        g.addNode(srcA);

        TopoNode srcB;
        srcB.nodeId = 2;
        srcB.name = QStringLiteral("独立电源B");
        srcB.kind = TopoNodeKind::Source;
        srcB.alwaysEnergized = true;
        g.addNode(srcB);

        TopoEdge tieQs;
        tieQs.edgeId = 701;
        tieQs.equipId = 9701;
        tieQs.name = QStringLiteral("双源直接联络刀闸QS_Tie");
        tieQs.kind = TopoEdgeKind::Disconnector;
        tieQs.nodeA = 1;
        tieQs.nodeB = 2;
        tieQs.stateYxId = 9701;
        g.addEdge(tieQs);

        TopoEdge bypassQf;
        bypassQf.edgeId = 702;
        bypassQf.equipId = 9702;
        bypassQf.name = QStringLiteral("旁路联络断路器QF_Bypass");
        bypassQf.kind = TopoEdgeKind::Breaker;
        bypassQf.nodeA = 1;
        bypassQf.nodeB = 2;
        bypassQf.stateYxId = 9702;
        g.addEdge(bypassQf);

        TopologyChecker checker(&config, &g);
        SimulatedStateView view;
        view.setDigital(9701, 1);  // 联络刀闸在合位
        view.setDigital(9702, 0);  // 旁路断路器在分位（无等电位旁通）

        OperationRequest openTieQs;
        openTieQs.EQUIPID = 9701;
        openTieQs.OPERTYPE = kOperTypeOpen;
        CheckResult r = runChecker(&checker, openTieQs, view);
        checks.expect(!r.allowed && r.source == CheckSource::Topology &&
                          r.message.contains(QStringLiteral("解环或解列")),
                      QStringLiteral("WF-04: 无等电位旁通时严禁用隔离开关解环拉双电源联络：") +
                          r.message);

        // 合上旁路联络断路器（9702=1）建立等电位闭环旁通 -> 允许拉开刀闸倒母线！
        view.setDigital(9702, 1);
        r = runChecker(&checker, openTieQs, view);
        checks.expect(r.allowed && r.wfResult == WfResultPassed,
                      QStringLiteral("WF-04: 旁路断路器合位等电位旁通时允许拉联络刀闸倒母线"));
    }

    // 2. WF-08：CompositeChecker 异步 primary 返回前，调用方释放原 StateView（模拟 TicketRunner::abort 销毁 m_view），
    //    随后 primary 异步回调触发 secondary（IntegratedChecker）读取断面，绝不触发悬垂引用 UAF！
    {
        DeferredPassChecker asyncPrimary;
        LuaRuleEvaluator eval;
        IntegratedChecker secondary(&config, &eval);
        CompositeChecker composite(&asyncPrimary, &secondary);

        OperationRequest closeQf1;
        closeQf1.EQUIPID = 101;
        closeQf1.CTRLSIGNALID = 2001;
        closeQf1.OPERTYPE = kOperTypeClose;

        CheckResult finalRes;
        bool callbackCalled = false;
        {
            std::unique_ptr<SimulatedStateView> transientView(new SimulatedStateView());
            transientView->setDigital(1004, 0);
            transientView->setDigital(1006, 0);  // 违反规则 7
            composite.check(closeQf1, *transientView, [&](const CheckResult &res) {
                finalRes = res;
                callbackCalled = true;
            });
            // 立即销毁原 transientView，验证异步回调不依赖原 &view 引用
            transientView.reset();
        }
        asyncPrimary.triggerPass();
        checks.expect(callbackCalled && !finalRes.allowed && finalRes.source == CheckSource::Rule &&
                          finalRes.RULEID == 7,
                      QStringLiteral("WF-08: 原断面释放后异步 CompositeChecker 安全按快照拦截规则 7：") +
                          finalRes.message);
    }
}

int run(const QStringList &args) {
    test::Checks checks(kProgram);
    QTemporaryDir dir;
    db::Database db;
    QString error;
    if (!test::openFixture(args, dir, &db, &error)) {
        std::fprintf(stderr, "%s: %s\n", kProgram, error.toUtf8().constData());
        return 1;
    }
    WfTables tables;
    if (!test::loadTables(&db, &tables, &error)) {
        std::fprintf(stderr, "%s: %s\n", kProgram, error.toUtf8().constData());
        return 1;
    }
    WfConfig config(tables);
    checkTopologyCoreRules(checks, config);
    checkCompositeAndNs3000Translator(checks, config);
    checkWf02AndWf03Regressions(checks, config);
    checkLoadSwitchAndFuseTopology(checks, config);
    checkWf04AndAsyncCompositeRegressions(checks, config);
    return checks.finish();
}

}  // namespace
}  // namespace wf
}  // namespace arp

int main(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    const int early = arp::wf::test::standardOptions(args, arp::wf::kProgram, arp::wf::kSummary);
    if (early >= 0) {
        return early;
    }
    return arp::wf::run(args);
}
