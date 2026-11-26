/*
 * arp_wf_integrated_check：一体化五防自检（ctest wf_integrated）。
 *
 * 用法：arp_wf_integrated_check <arp_db_sqlite 驱动> <01_schema.sql> <wf_fixture.sql>
 *       arp_wf_integrated_check --help | --version
 *
 * 在临时目录建 SQLite 库，装合成五防配置，核对：
 *  - 装载：各表行数，规则的取法（按设备编号与 RULETYPE、按遥控的 CLOSERULEID，无效规则不取）；
 *  - 一体化校验：允许；禁止并带 RULEID 与提示（两个条件各一例）；经遥控指过来的规则；
 *    状态不明（点不存在、品质无效）；规则写错；只返回 0 的规则用缺省提示；没有规则的设备；
 *  - 实时库断面（进程内后端）上的允许与禁止；
 *  - 五防入口：没有五防、NEEDWFCHECK 为 0、方式不认识、没有接入五防装置、只给遥控号时补齐设备；
 *    闭锁投入时 WFINVALIDYK 为 1 的遥控平时照样校验，五防不可用时按设置允许（结果仍是不可用）；
 *  - 是否允许下发的统一规则：闭锁投入、退出与 WFINVALIDYK、五防结果的全部组合，提示文字；
 *    闭锁退出时照实校验、一律允许下发，命令照实带不通过和规则号；
 *  - 规则写法转换的挂接点：自定义转换器被调用，转换失败按规则有误；
 *  - 命令字段：五防结果、规则号、操作人、监护人、票号、项号。
 * 夹具是虚构数据。返回 0 表示全部通过。
 */

#include "check_support.h"

#include "arp/wf/control_sink.h"
#include "arp/wf/gate.h"
#include "arp/wf/integrated_checker.h"
#include "arp/wf/rtdb_state_view.h"
#include "arp/wf/rule_evaluator.h"
#include "arp/wf/state_view.h"
#include "arp/wf/wf_config.h"
#include "arp/wf/wf_convention.h"

#include "arp/db/database.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QCoreApplication>
#include <QStringList>
#include <QTemporaryDir>

#include <cstdio>

namespace arp {
namespace wf {
namespace {

const char kProgram[] = "arp_wf_integrated_check";
const char kSummary[] =
    "在临时目录建 SQLite 库，装合成五防配置，核对一体化五防的规则校验与五防入口。";

const qint64 kInvalidQuality = 0x80;

// 送电前的断面：断路器、两把隔离刀闸、接地刀闸都在分位，手动刀闸在合位。
void setOpenState(SimulatedStateView *view) {
    view->clear();
    view->setDigital(1001, 0);
    view->setDigital(1002, 0);
    view->setDigital(1003, 0);
    view->setDigital(1004, 0);
    view->setDigital(1005, 0);
    view->setDigital(1006, 1);
    view->setDigital(1007, 0);
}

OperationRequest operation(qint64 EQUIPID, qint64 CTRLSIGNALID, qint64 OPERTYPE) {
    OperationRequest request;
    request.EQUIPID = EQUIPID;
    request.CTRLSIGNALID = CTRLSIGNALID;
    request.OPERTYPE = OPERTYPE;
    request.operatorName = QStringLiteral("测试操作人");
    request.supervisorName = QStringLiteral("测试监护人");
    return request;
}

CheckResult viaChecker(Checker *checker, const OperationRequest &request, const StateView &view) {
    CheckResult out;
    bool called = false;
    checker->check(request, view, [&out, &called](const CheckResult &result) {
        out = result;
        called = true;
    });
    if (!called) {
        out.message = QStringLiteral("没有同步回调");
    }
    return out;
}

QList<qint64> ruleIds(const WfConfig &config, qint64 EQUIPID, qint64 CTRLSIGNALID,
                      qint64 OPERTYPE) {
    QList<qint64> ids;
    for (const arp::CFGWFRULE *rule : config.rulesFor(EQUIPID, CTRLSIGNALID, OPERTYPE)) {
        ids.append(rule->RULEID);
    }
    return ids;
}

void checkLoad(test::Checks &checks, const WfConfig &config) {
    checks.section(QStringLiteral("装载合成五防配置"));
    const WfTables &t = config.tables();
    checks.expectInt(t.rules.size(), 11, QStringLiteral("CFGWFRULE 行数"));
    checks.expectInt(t.warningTypes.size(), 6, QStringLiteral("CFGWFRULEWARNINGTYPE 行数"));
    checks.expectInt(t.equips.size(), 7, QStringLiteral("CFGEQUIP 行数"));
    checks.expectInt(t.digitals.size(), 7, QStringLiteral("RTDIGITAL 行数"));
    checks.expectInt(t.controls.size(), 7, QStringLiteral("RTCONTROL 行数"));
    checks.expectInt(t.defaultTerms.size(), 6, QStringLiteral("CFGWFDEFAULTOPERTERM 行数"));
    checks.expectInt(t.equipTerms.size(), 1, QStringLiteral("CFGWFEQUIPOPERTERM 行数"));
    checks.expectInt(t.linkDefines.size(), 1, QStringLiteral("CFGWFLINKDEFINE 行数"));
    checks.expectInt(t.ticketTemplates.size(), 1, QStringLiteral("CFGWFTICKETTEMPLATEPARA 行数"));
    checks.expectInt(t.hosts.size(), 1, QStringLiteral("WFHOSTCFG 行数"));
    checks.expectInt(config.sysInfo().ISWFEXIST, 1, QStringLiteral("ISWFEXIST"));
    checks.expectInt(config.sysInfo().WFTYPE, kWfTypeIntegrated, QStringLiteral("WFTYPE"));
    checks.expect(config.hasSysParam() && config.rehearsalRequired(),
                  QStringLiteral("ISNEEDREHEARSEBEFOREEXE 为 1，要求预演"));
    checks.expectText(config.findEquip(102)->WFEQUIPSN, QStringLiteral("QS102"),
                      QStringLiteral("设备 102 的五防编号"));
    checks.expectInt(config.findControl(2001)->CLOSERULEID, 7,
                     QStringLiteral("遥控 2001 合闸规则"));
    checks.expectText(t.rules.at(0).WFEXP,
                      QStringLiteral("ALL(NEED(EQ(yx(1001), 0), 11), NEED(EQ(yx(1004), 0), 12))"),
                      QStringLiteral("规则 1 的表达式"));
    checks.expect(ruleIds(config, 102, 2002, kOperTypeClose) == (QList<qint64>() << 1),
                  QStringLiteral("合母线刀闸只取规则 1（规则 9 无效不取）"));
    checks.expect(ruleIds(config, 102, 2002, kOperTypeOpen) == (QList<qint64>() << 2),
                  QStringLiteral("拉母线刀闸取规则 2"));
    checks.expect(ruleIds(config, 101, 2001, kOperTypeClose) == (QList<qint64>() << 6 << 7),
                  QStringLiteral("经遥控 2001 合断路器取规则 6、7"));
    checks.expect(ruleIds(config, 101, 0, kOperTypeClose) == (QList<qint64>() << 6),
                  QStringLiteral("不经遥控合断路器只取规则 6"));
    checks.expect(ruleIds(config, 105, 2005, kOperTypeClose).isEmpty(),
                  QStringLiteral("无规则设备没有规则"));
    checks.expectInt(config.controlOfDigital(1001), 2001, QStringLiteral("遥信 1001 对应的遥控"));
    checks.expectInt(config.controlOfDigital(1006), 0, QStringLiteral("手动刀闸没有遥控"));
    // 未关联设备的遥信（EQUIPID=0、LINKCTRLID=0）不能误匹配到同样 EQUIPID=0 的遥控。
    WfTables unlinked = t;
    arp::RTDIGITAL looseYx;
    looseYx.YXSIGNALID = 9001;
    looseYx.EQUIPID = 0;
    looseYx.LINKCTRLID = 0;
    unlinked.digitals.append(looseYx);
    arp::RTCONTROL looseCtrl;
    looseCtrl.CTRLSIGNALID = 9002;
    looseCtrl.EQUIPID = 0;
    unlinked.controls.append(looseCtrl);
    const WfConfig unlinkedConfig(unlinked);
    checks.expectInt(unlinkedConfig.controlOfDigital(9001), 0,
                     QStringLiteral("未关联一次设备的遥信不能误匹配 EQUIPID=0 的遥控"));
}

void checkIntegrated(test::Checks &checks, const WfConfig &config) {
    checks.section(QStringLiteral("一体化五防：合成 Lua 规则"));
    LuaRuleEvaluator evaluator;
    IntegratedChecker checker(&config, &evaluator);
    SimulatedStateView live;
    setOpenState(&live);

    CheckResult r = viaChecker(&checker, operation(102, 2002, kOperTypeClose), live);
    checks.expect(r.allowed, QStringLiteral("各设备在分位时合母线刀闸允许：") + r.message);
    checks.expectInt(r.wfResult, WfResultPassed, QStringLiteral("允许时 wfResult"));
    checks.expect(r.source == CheckSource::Rule, QStringLiteral("允许时来源是规则"));
    checks.expectInt(r.RULEID, 0, QStringLiteral("允许时 RULEID"));

    live.setDigital(1004, 1);
    r = viaChecker(&checker, operation(102, 2002, kOperTypeClose), live);
    checks.expect(!r.allowed, QStringLiteral("接地刀闸合位时合母线刀闸禁止"));
    checks.expectInt(r.wfResult, WfResultRejected, QStringLiteral("禁止时 wfResult"));
    checks.expectInt(r.RULEID, 1, QStringLiteral("禁止时 RULEID"));
    checks.expectInt(r.WARNINGCODE, 12, QStringLiteral("禁止时提示编码"));
    checks.expectInt(r.WARNINGTYPEID, 2, QStringLiteral("禁止时提示类型"));
    checks.expectText(r.message, QStringLiteral("接地刀闸在合位，不能合隔离刀闸"),
                      QStringLiteral("禁止时的提示"));

    setOpenState(&live);
    live.setDigital(1001, 1);
    r = viaChecker(&checker, operation(102, 2002, kOperTypeClose), live);
    checks.expect(
        !r.allowed && r.WARNINGCODE == 11 &&
            r.message == QStringLiteral("断路器在合位，不能操作隔离刀闸"),
        QStringLiteral("断路器合位时合母线刀闸禁止，提示第一个不满足的条件：") + r.message);

    setOpenState(&live);
    live.setDigital(1006, 0);
    r = viaChecker(&checker, operation(101, 2001, kOperTypeClose), live);
    checks.expect(!r.allowed && r.RULEID == 7 &&
                      r.message == QStringLiteral("测试手动刀闸没有合上，不能合断路器"),
                  QStringLiteral("经遥控合断路器取 CLOSERULEID 指的规则 7：") + r.message);
    r = viaChecker(&checker, operation(101, 0, kOperTypeClose), live);
    checks.expect(r.allowed, QStringLiteral("不经遥控合断路器只看规则 6，允许：") + r.message);
    live.setDigital(1006, 1);
    r = viaChecker(&checker, operation(101, 2001, kOperTypeClose), live);
    checks.expect(r.allowed, QStringLiteral("手动刀闸合上后经遥控合断路器允许：") + r.message);

    r = viaChecker(&checker, operation(107, 2008, kOperTypeOpen), live);
    checks.expect(!r.allowed && r.RULEID == 10 && r.message.contains(QStringLiteral("状态不明")),
                  QStringLiteral("规则用到不存在的点：状态不明，不通过：") + r.message);
    live.setDigital(1004, 0, kInvalidQuality);
    r = viaChecker(&checker, operation(102, 2002, kOperTypeClose), live);
    checks.expect(!r.allowed && r.RULEID == 1 && r.message.contains(QStringLiteral("状态不明")),
                  QStringLiteral("接地刀闸品质无效：状态不明，不通过：") + r.message);
    setOpenState(&live);

    r = viaChecker(&checker, operation(107, 2008, kOperTypeClose), live);
    checks.expect(!r.allowed && r.RULEID == 8 && r.source == CheckSource::Config &&
                      r.message.contains(QStringLiteral("规则有误")) && !r.detail.isEmpty(),
                  QStringLiteral("规则写错：规则有误，不通过：") + r.message +
                      QStringLiteral(" / ") + r.detail);

    r = viaChecker(&checker, operation(106, 0, kOperTypeOpen), live);
    checks.expectText(r.message, QStringLiteral("不满足五防规则（规则 11）"),
                      QStringLiteral("只返回 0 的规则用缺省提示"));
    checks.expectInt(r.WARNINGCODE, 0, QStringLiteral("缺省提示没有提示编码"));

    r = viaChecker(&checker, operation(105, 0, kOperTypeClose), live);
    checks.expect(r.allowed && r.wfResult == WfResultPassed,
                  QStringLiteral("没有规则的设备允许：") + r.message);

    OperationRequest byYx;
    byYx.YXID = 1002;
    byYx.OPERTYPE = kOperTypeClose;
    live.setDigital(1004, 1);
    r = viaChecker(&checker, byYx, live);
    checks.expect(!r.allowed && r.RULEID == 1,
                  QStringLiteral("只给状态遥信时按遥信补齐设备，照样校验"));
}

void checkRtdbView(test::Checks &checks, const WfConfig &config) {
    checks.section(QStringLiteral("一体化五防：实时库断面（进程内后端）"));
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    rtdb::Capacity capacity;
    capacity.digitalPoints = 16;
    capacity.analogPoints = 4;
    capacity.yxQueue = 16;
    if (!checks.expect(realtime.open(capacity) == rtdb::kOk, QStringLiteral("进程内实时库打开"))) {
        return;
    }
    const qint64 ids[] = {1001, 1002, 1003, 1004};
    for (const qint64 id : ids) {
        rtdb::DigitalValue value;
        value.YXSIGNALID = id;
        value.REALVALUE = 0.0;
        value.STATUS = 0;
        value.CURRENTTIMETAG = 0;
        value.unacked = 0;
        realtime.writeYx(value);
    }
    LuaRuleEvaluator evaluator;
    IntegratedChecker checker(&config, &evaluator);
    RtdbStateView view(&realtime);
    CheckResult r = checker.checkNow(operation(103, 2003, kOperTypeClose), view);
    checks.expect(r.allowed, QStringLiteral("实时库断面上合线路刀闸允许：") + r.message);

    rtdb::DigitalValue earth;
    earth.YXSIGNALID = 1004;
    earth.REALVALUE = 1.0;
    earth.STATUS = 0;
    earth.CURRENTTIMETAG = 0;
    earth.unacked = 0;
    realtime.updateYxImage(earth);
    r = checker.checkNow(operation(103, 2003, kOperTypeClose), view);
    checks.expect(!r.allowed && r.RULEID == 3 && r.WARNINGCODE == 12,
                  QStringLiteral("实时库里接地刀闸合上后合线路刀闸禁止：") + r.message);

    earth.REALVALUE = 0.0;
    earth.STATUS = kInvalidQuality;
    realtime.updateYxImage(earth);
    r = checker.checkNow(operation(103, 2003, kOperTypeClose), view);
    checks.expect(!r.allowed && r.message.contains(QStringLiteral("状态不明")),
                  QStringLiteral("实时库里品质无效：状态不明，不通过：") + r.message);
    realtime.close();
}

void checkGate(test::Checks &checks, const WfTables &tables) {
    checks.section(
        QStringLiteral("五防入口（闭锁投入）：方式选择、不经五防、五防不可用时按设置放行"));
    const WfConfig config(tables);
    LuaRuleEvaluator evaluator;
    IntegratedChecker integrated(&config, &evaluator);
    Gate gate(&config, &integrated);
    SimulatedStateView live;
    setOpenState(&live);
    live.setDigital(1004, 1);

    OperationRequest onlyControl;
    onlyControl.CTRLSIGNALID = 2002;
    onlyControl.OPERTYPE = kOperTypeClose;
    CheckResult r = viaChecker(&gate, onlyControl, live);
    checks.expect(!r.allowed && r.RULEID == 1 && r.permit == Permit::Refused &&
                      r.cause == QStringLiteral("接地刀闸在合位，不能合隔离刀闸") &&
                      r.message == QStringLiteral("五防不通过：接地刀闸在合位，不能合隔离刀闸"),
                  QStringLiteral("只给遥控号：补齐设备后按规则禁止：") + r.message);

    r = viaChecker(&gate, operation(105, 2005, kOperTypeClose), live);
    checks.expect(r.allowed && r.wfResult == WfResultNotChecked &&
                      r.source == CheckSource::NotChecked && r.permit == Permit::NotChecked,
                  QStringLiteral("NEEDWFCHECK 为 0 的遥控不经五防：") + r.message);
    r = viaChecker(&gate, operation(101, 2007, kOperTypeClose), live);
    checks.expect(
        !r.allowed && r.wfResult == WfResultRejected && r.RULEID == 6,
        QStringLiteral("WFINVALIDYK 为 1 的遥控平时照样校验，违反规则不通过：") + r.message);
    live.setDigital(1004, 0);
    r = viaChecker(&gate, operation(101, 2007, kOperTypeClose), live);
    checks.expect(r.allowed && r.wfResult == WfResultPassed && r.permit == Permit::Passed,
                  QStringLiteral("WFINVALIDYK 为 1 的遥控满足规则时通过：") + r.message);
    live.setDigital(1004, 1);

    WfTables none = tables;
    none.sysInfo[0].ISWFEXIST = 0;
    const WfConfig noneConfig(none);
    Gate noneGate(&noneConfig, nullptr);
    r = viaChecker(&noneGate, operation(102, 2002, kOperTypeClose), live);
    checks.expect(r.allowed && r.wfResult == WfResultNotChecked,
                  QStringLiteral("ISWFEXIST 为 0：不经五防，允许：") + r.message);

    WfTables unknown = tables;
    unknown.sysInfo[0].WFTYPE = 9;
    const WfConfig unknownConfig(unknown);
    Gate unknownGate(&unknownConfig, &integrated);
    r = viaChecker(&unknownGate, operation(105, 0, kOperTypeClose), live);
    checks.expect(!r.allowed && r.wfResult == WfResultUnavailable,
                  QStringLiteral("WFTYPE 不认识：五防不可用，不通过：") + r.message);
    r = viaChecker(&unknownGate, operation(104, 2004, kOperTypeClose), live);
    checks.expect(!r.allowed && r.wfResult == WfResultUnavailable && r.permit == Permit::Refused &&
                      r.message == QStringLiteral("五防不可用：五防方式设置有误"),
                  QStringLiteral("五防不可用、WFINVALIDYK 为 0：不通过：") + r.message);
    r = viaChecker(&unknownGate, operation(101, 2007, kOperTypeClose), live);
    checks.expect(
        r.allowed && r.wfResult == WfResultUnavailable && r.permit == Permit::BySetting &&
            r.message == QStringLiteral("五防不可用（五防方式设置有误），按设置允许遥控") &&
            r.cause == QStringLiteral("五防方式设置有误"),
        QStringLiteral("五防不可用、WFINVALIDYK 为 1：按设置允许，结果仍是不可用：") + r.message);
    Gate emptyGate(&config, nullptr);
    r = viaChecker(&emptyGate, operation(105, 0, kOperTypeClose), live);
    checks.expect(!r.allowed && r.wfResult == WfResultUnavailable,
                  QStringLiteral("有五防但没有校验器：不通过：") + r.message);
    WfTables device = tables;
    device.sysInfo[0].WFTYPE = kWfTypeDevice;
    const WfConfig deviceConfig(device);
    Gate deviceGate(&deviceConfig, nullptr);
    r = viaChecker(&deviceGate, operation(104, 2004, kOperTypeClose), live);
    checks.expect(!r.allowed && r.wfResult == WfResultUnavailable &&
                      r.message.contains(QStringLiteral("没有接入五防装置")),
                  QStringLiteral("独立装置方式没有接入五防装置：不通过：") + r.message);
    r = viaChecker(&deviceGate, operation(101, 2007, kOperTypeClose), live);
    checks.expect(r.permit == Permit::BySetting,
                  QStringLiteral("没有接入五防装置、WFINVALIDYK 为 1：按设置允许：") + r.message);
    Gate manualGate(&config, &integrated);
    OperationRequest manual;
    manual.YXID = 1006;
    manual.OPERTYPE = kOperTypeOpen;
    r = viaChecker(&manualGate, manual, live);
    checks.expect(!r.allowed && r.RULEID == 11,
                  QStringLiteral("没有遥控的操作（人工项）只看 ISWFEXIST，照样校验：") + r.message);

    checks.section(QStringLiteral("命令字段"));
    OperationRequest request = operation(102, 2002, kOperTypeClose);
    request.ticketId = 5;
    request.ticketItem = 3;
    CheckResult denied;
    denied.allowed = false;
    denied.wfResult = WfResultRejected;
    denied.RULEID = 1;
    ControlOrder order = controlOrderOf(request, denied);
    checks.expect(order.CTRLSIGNALID == 2002 && order.OPERTYPE == kOperTypeClose &&
                      order.wfResult == WfResultRejected && order.wfRuleId == 1 &&
                      order.operatorName == QStringLiteral("测试操作人") &&
                      order.supervisorName == QStringLiteral("测试监护人") && order.ticketId == 5 &&
                      order.ticketItem == 3,
                  QStringLiteral("不通过时命令带五防结果、规则号、人员、票号、项号"));
    CheckResult passed;
    passed.allowed = true;
    passed.wfResult = WfResultPassed;
    passed.RULEID = 0;
    order = controlOrderOf(request, passed);
    checks.expect(order.wfResult == WfResultPassed && order.wfRuleId == 0,
                  QStringLiteral("通过时规则号为 0"));
    CheckResult released = denied;
    released.allowed = true;
    released.permit = Permit::LockReleased;
    order = controlOrderOf(request, released);
    checks.expect(order.wfResult == WfResultRejected && order.wfRuleId == 1,
                  QStringLiteral("闭锁退出时下发的不通过遥控照实带五防结果和规则号"));
    CheckResult bySetting;
    bySetting.allowed = true;
    bySetting.wfResult = WfResultUnavailable;
    order = controlOrderOf(request, bySetting);
    checks.expect(order.wfResult == WfResultUnavailable && order.wfRuleId == 0,
                  QStringLiteral("按设置允许时命令的五防结果是五防不可用"));
}

// 是否允许下发的统一规则：permitOf 全部组合、controlSkipsWf、decidePermit 的提示。
void checkPermitRule(test::Checks &checks) {
    checks.section(QStringLiteral("是否允许下发的统一规则"));
    checks.expect(controlSkipsWf(0, 1) && controlSkipsWf(1, 0) && controlSkipsWf(0, 0) &&
                      !controlSkipsWf(1, 1),
                  QStringLiteral("只有 ISWFEXIST、NEEDWFCHECK 都非 0 时才查"));
    struct Case {
        qint64 lock;
        qint64 invalidYk;
        qint64 wfResult;
        Permit permit;
    };
    const Case cases[] = {
        {1, 0, WfResultPassed, Permit::Passed},
        {1, 1, WfResultPassed, Permit::Passed},
        {1, 0, WfResultRejected, Permit::Refused},
        {1, 1, WfResultRejected, Permit::Refused},
        {1, 0, WfResultUnavailable, Permit::Refused},
        {1, 1, WfResultUnavailable, Permit::BySetting},
        {1, 1, WfResultNotChecked, Permit::Refused},
        {0, 0, WfResultPassed, Permit::Passed},
        {0, 0, WfResultRejected, Permit::LockReleased},
        {0, 1, WfResultRejected, Permit::LockReleased},
        {0, 0, WfResultUnavailable, Permit::LockReleased},
        {0, 1, WfResultUnavailable, Permit::LockReleased},
    };
    int wrong = 0;
    for (const Case &c : cases) {
        const Permit permit = permitOf(c.lock, c.invalidYk, c.wfResult);
        const bool allowed = permitAllows(permit);
        if (permit != c.permit || allowed != (c.permit != Permit::Refused)) {
            ++wrong;
            checks.fail(QStringLiteral("闭锁 %1、WFINVALIDYK %2、五防结果 %3 的结论不对")
                            .arg(c.lock)
                            .arg(c.invalidYk)
                            .arg(c.wfResult));
        }
    }
    checks.expectInt(wrong, 0, QStringLiteral("闭锁投入、退出共 12 种组合"));

    CheckResult verdict;
    verdict.wfResult = WfResultRejected;
    verdict.message = QStringLiteral("接地刀闸在合位，不能合隔离刀闸");
    CheckResult r = decidePermit(0, 0, verdict);
    checks.expect(r.allowed && r.wfResult == WfResultRejected &&
                      r.message == QStringLiteral("五防不通过（接地刀闸在合位，不能合隔离刀闸），"
                                                  "五防闭锁已退出，仍允许下发"),
                  QStringLiteral("闭锁退出、不通过：提示照实给：") + r.message);
    verdict.wfResult = WfResultUnavailable;
    verdict.message = QStringLiteral("五防装置没有应答");
    r = decidePermit(0, 0, verdict);
    checks.expectText(r.message,
                      QStringLiteral("五防不可用（五防装置没有应答），五防闭锁已退出，仍允许下发"),
                      QStringLiteral("闭锁退出、不可用的提示"));
    r = decidePermit(1, 0, verdict);
    checks.expect(!r.allowed && r.message == QStringLiteral("五防不可用：五防装置没有应答"),
                  QStringLiteral("闭锁投入、不可用、WFINVALIDYK 为 0：不允许：") + r.message);
}

// 五防闭锁退出：要查的照查，结果照实，一律允许下发；不查的照旧。
void checkLockReleased(test::Checks &checks, const WfTables &tables) {
    checks.section(QStringLiteral("五防入口（闭锁退出）：照实校验，一律允许下发"));
    WfTables released = tables;
    released.sysInfo[0].WFLOCK = 0;
    const WfConfig config(released);
    LuaRuleEvaluator evaluator;
    IntegratedChecker integrated(&config, &evaluator);
    Gate gate(&config, &integrated);
    SimulatedStateView live;
    setOpenState(&live);
    live.setDigital(1004, 1);
    CheckResult r = viaChecker(&gate, operation(102, 2002, kOperTypeClose), live);
    checks.expect(r.allowed && r.wfResult == WfResultRejected && r.RULEID == 1 &&
                      r.permit == Permit::LockReleased &&
                      r.message == QStringLiteral("五防不通过（接地刀闸在合位，不能合隔离刀闸），"
                                                  "五防闭锁已退出，仍允许下发"),
                  QStringLiteral("闭锁退出、违反规则：允许下发，结果照实：") + r.message);
    ControlOrder order = controlOrderOf(operation(102, 2002, kOperTypeClose), r);
    checks.expect(order.wfResult == WfResultRejected && order.wfRuleId == 1,
                  QStringLiteral("闭锁退出时命令照实带不通过和规则号"));
    live.setDigital(1004, 0);
    r = viaChecker(&gate, operation(102, 2002, kOperTypeClose), live);
    checks.expect(r.allowed && r.wfResult == WfResultPassed && r.permit == Permit::Passed,
                  QStringLiteral("闭锁退出、满足规则：通过"));
    r = viaChecker(&gate, operation(105, 2005, kOperTypeClose), live);
    checks.expect(r.allowed && r.wfResult == WfResultNotChecked && r.permit == Permit::NotChecked,
                  QStringLiteral("闭锁退出、NEEDWFCHECK 为 0：照旧不查"));
    WfTables unknown = released;
    unknown.sysInfo[0].WFTYPE = 9;
    const WfConfig unknownConfig(unknown);
    Gate unknownGate(&unknownConfig, &integrated);
    r = viaChecker(&unknownGate, operation(104, 2004, kOperTypeClose), live);
    checks.expect(r.allowed && r.wfResult == WfResultUnavailable &&
                      r.permit == Permit::LockReleased &&
                      r.message == QStringLiteral("五防不可用（五防方式设置有误），五防闭锁已退出，"
                                                  "仍允许下发"),
                  QStringLiteral("闭锁退出、五防不可用、WFINVALIDYK 为 0：仍允许：") + r.message);
    WfTables none = released;
    none.sysInfo[0].ISWFEXIST = 0;
    const WfConfig noneConfig(none);
    Gate noneGate(&noneConfig, nullptr);
    r = viaChecker(&noneGate, operation(102, 2002, kOperTypeClose), live);
    checks.expect(r.allowed && r.wfResult == WfResultNotChecked && r.permit == Permit::NotChecked,
                  QStringLiteral("ISWFEXIST 为 0：不查，与闭锁无关"));
}

// 自检用的「原写法」：SAMPLE: 开头，后面是 Lua。只用来验证挂接点被调用，不是 NS3000 的写法。
class SampleTranslator : public RuleTranslator {
public:
    SampleTranslator() : calls(0) {}

    bool toLua(const QString &WFEXP, QString *lua, QString *error) const override {
        ++calls;
        if (!WFEXP.startsWith(QStringLiteral("SAMPLE:"))) {
            *error = QStringLiteral("不是样例写法");
            return false;
        }
        *lua = WFEXP.mid(7);
        return true;
    }

    mutable int calls;
};

void checkTranslator(test::Checks &checks) {
    checks.section(QStringLiteral("规则写法转换的挂接点"));
    SampleTranslator translator;
    LuaRuleEvaluator evaluator(&translator);
    SimulatedStateView live;
    setOpenState(&live);
    RuleOutcome outcome =
        evaluator.evaluate(QStringLiteral("SAMPLE:NEED(EQ(yx(1004), 1), 12)"), live);
    checks.expect(outcome.verdict == RuleOutcome::Verdict::Violated && outcome.warningCode == 12,
                  QStringLiteral("转换后的规则照常求值"));
    outcome = evaluator.evaluate(QStringLiteral("SAMPLE:NEED(EQ(yx(1004), 1), 12)"), live);
    checks.expectInt(translator.calls, 1, QStringLiteral("同一条规则只转换、编译一次"));
    outcome = evaluator.evaluate(QStringLiteral("NEED(EQ(yx(1004), 0), 12)"), live);
    checks.expect(outcome.verdict == RuleOutcome::Verdict::Invalid &&
                      outcome.detail == QStringLiteral("不是样例写法"),
                  QStringLiteral("转换失败按规则有误"));
}

int run(const QStringList &args) {
    test::Checks checks(kProgram);
    QTemporaryDir dir;
    db::Database db;
    QString error;
    WfTables tables;
    if (!test::openFixture(args, dir, &db, &error) || !test::loadTables(&db, &tables, &error)) {
        std::fprintf(stderr, "%s: %s\n", kProgram, error.toUtf8().constData());
        return 1;
    }
    const WfConfig config(tables);
    checkLoad(checks, config);
    checkIntegrated(checks, config);
    checkRtdbView(checks, config);
    checkGate(checks, tables);
    checkPermitRule(checks);
    checkLockReleased(checks, tables);
    checkTranslator(checks);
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
