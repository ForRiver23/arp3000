/*
 * arp_wf_sign_check：挂牌硬闭锁与间隔五防闭锁自检（ctest wf_sign）。
 *
 * 用法：arp_wf_sign_check <arp_db_sqlite 驱动> <01_schema.sql> <wf_fixture.sql>
 *       arp_wf_sign_check --help | --version
 *
 * 在临时目录建 SQLite 库，核对：
 *  - SignStore：保存/读取模板，挂牌/摘牌原子写入 HISSIGNDATA + SIGNDATA + 在线改库版本（CFGMODIFYINDEXLOG
 *    / RTMODIFYONLINE）并立即发布到实时库 configStamp；
 *  - 同设备多牌叠加：两块禁止合闸牌加一块提示牌，摘除第一块仍硬闭锁，摘除第二块才解除，提示牌不闭锁；
 *  - BANTYPE（0 提示、1 禁合、2 禁分、3 全禁、未知非零从严、缺失模板从严）与
 *    BANOBJECT（0 本设备、1 同间隔、2 同厂站）；
 *  - 挂牌硬闭锁不可旁路：ISWFEXIST=0、WFLOCK=0、NEEDWFCHECK=0、WFINVALIDYK=1 下均强制拒绝；
 *  - 操作票预演：挂牌时预演不通过并给出挂牌提示，摘牌后预演通过；
 *  - CFGBAY.BAYWFLOCKYXID：间隔五防闭锁投入、状态不明、解除以及 WFLOCK=0 退出闭锁。
 * 夹具是虚构数据。返回 0 表示全部通过。
 */

#include "check_support.h"

#include "arp/wf/control_sink.h"
#include "arp/wf/gate.h"
#include "arp/wf/integrated_checker.h"
#include "arp/wf/rule_evaluator.h"
#include "arp/wf/sign_store.h"
#include "arp/wf/state_view.h"
#include "arp/wf/ticket_builder.h"
#include "arp/wf/ticket_formatter.h"
#include "arp/wf/ticket_runner.h"
#include "arp/wf/ticket_store.h"
#include "arp/wf/wf_config.h"
#include "arp/wf/wf_convention.h"

#include "arp/db/database.h"
#include "arp/operate/config_watch.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QSet>
#include <QStringList>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>

#include <cstdio>
#include <thread>

namespace arp {
namespace wf {
namespace {

const char kProgram[] = "arp_wf_sign_check";
const char kSummary[] =
    "在临时目录建 SQLite 库，核对挂牌/摘牌事务与版本广播、同设备多牌叠加、不可旁路挂牌硬闭锁及间隔五防闭锁。";

const qint64 kInvalidQuality = 0x80;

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

OperationRequest operation(qint64 EQUIPID, qint64 CTRLSIGNALID, qint64 OPERTYPE) {
    OperationRequest req;
    req.EQUIPID = EQUIPID;
    req.CTRLSIGNALID = CTRLSIGNALID;
    req.OPERTYPE = OPERTYPE;
    req.operatorName = QStringLiteral("测试操作人");
    return req;
}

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

arp::CFGSIGNMODEL makeModel(qint64 id, const QString &name, qint64 banObj, qint64 banType) {
    arp::CFGSIGNMODEL m;
    m.SIGNID = id;
    m.SIGNNAME = name;
    m.BANOBJECT = banObj;
    m.BANTYPE = banType;
    m.ORGSIZEX = 64;
    m.ORGSIZEY = 32;
    m.SHOWTYPE = 1;
    return m;
}

void seedModelsAndBays(test::Checks &checks, db::Database *db, SignStore *store) {
    checks.section(QStringLiteral("准备间隔与标志牌模板"));
    QString error;
    checks.expect(
        db->exec(QStringLiteral("INSERT INTO \"CFGBAY\" (\"BAYID\", \"BAYNAME\", \"SITEID\", "
                                "\"ABNORMALFLASHFLAG\", \"BAYWFLOCKYXID\") "
                                "VALUES (1, '测试间隔一', 1, 0, -1)"),
                 &error),
        QStringLiteral("写入间隔 1：") + error);
    checks.expect(
        db->exec(QStringLiteral("INSERT INTO \"CFGBAY\" (\"BAYID\", \"BAYNAME\", \"SITEID\", "
                                "\"ABNORMALFLASHFLAG\", \"BAYWFLOCKYXID\") "
                                "VALUES (2, '测试间隔二', 1, 0, -1)"),
                 &error),
        QStringLiteral("写入间隔 2：") + error);
    checks.expect(
        db->exec(QStringLiteral("INSERT INTO \"CFGEQUIP\" (\"EQUIPID\", \"EQUIPNAME\", \"BAYID\", "
                                "\"EQUIPTYPE\", \"VOLTID\", \"WFEQUIPSN\", \"STATEYXID\") "
                                "VALUES (201, '间隔二断路器', 2, 1, 0, 'QF201', 1005)"),
                 &error),
        QStringLiteral("写入间隔二设备 201：") + error);

    checks.expect(store->saveModel(makeModel(1, QStringLiteral("禁止合闸，有人工作"),
                                             kSignBanObjectEquip, kSignBanClose),
                                   &error),
                  QStringLiteral("保存禁合模板 1：") + error);
    checks.expect(store->saveModel(makeModel(2, QStringLiteral("禁止合闸，线路有人工作"),
                                             kSignBanObjectEquip, kSignBanClose),
                                   &error),
                  QStringLiteral("保存禁合模板 2：") + error);
    checks.expect(store->saveModel(makeModel(3, QStringLiteral("禁止分闸"),
                                             kSignBanObjectEquip, kSignBanOpen),
                                   &error),
                  QStringLiteral("保存禁分模板 3：") + error);
    checks.expect(store->saveModel(makeModel(4, QStringLiteral("禁止操作，设备检修"),
                                             kSignBanObjectEquip, kSignBanAll),
                                   &error),
                  QStringLiteral("保存全禁模板 4：") + error);
    checks.expect(store->saveModel(makeModel(5, QStringLiteral("在此工作"),
                                             kSignBanObjectEquip, kSignBanNone),
                                   &error),
                  QStringLiteral("保存提示牌模板 5：") + error);
    checks.expect(store->saveModel(makeModel(6, QStringLiteral("本间隔检修禁止操作"),
                                             kSignBanObjectBay, kSignBanAll),
                                   &error),
                  QStringLiteral("保存间隔级模板 6：") + error);
    checks.expect(store->saveModel(makeModel(7, QStringLiteral("全站检修禁止合闸"),
                                             kSignBanObjectSite, kSignBanClose),
                                   &error),
                  QStringLiteral("保存全站级模板 7：") + error);

    QList<arp::CFGSIGNMODEL> models;
    checks.expect(store->listModels(&models, &error) && models.size() == 7,
                  QStringLiteral("读回 7 个标志牌模板"));
}

void checkSignStoreAndStacking(test::Checks &checks, db::Database *db, SignStore *store) {
    checks.section(QStringLiteral("挂牌/摘牌原子提交、改库版本广播与同设备多牌叠加"));
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    rtdb::Capacity cap;
    cap.digitalPoints = 16;
    checks.expect(realtime.open(cap) == rtdb::kOk, QStringLiteral("打开进程内实时库以验配置版本发布"));

    QString error;
    PlaceSignRequest badPerson;
    badPerson.MODELID = 1;
    badPerson.EQUIPID = 101;
    checks.expect(!store->placeSign(badPerson, nullptr, &error),
                  QStringLiteral("缺少挂牌人应拒绝挂牌"));

    PlaceSignRequest badModel;
    badModel.MODELID = 999;
    badModel.EQUIPID = 101;
    badModel.CREATEPERSON = QStringLiteral("张三");
    checks.expect(!store->placeSign(badModel, nullptr, &error),
                  QStringLiteral("不存在的标志牌模板应拒绝挂牌"));

    // 在断路器 101 上叠加三块牌：禁合牌 #1（带画面牌）、禁合牌 #2、提示牌 #3。
    PlaceSignRequest req1;
    req1.MODELID = 1;
    req1.EQUIPID = 101;
    req1.CREATEPERSON = QStringLiteral("张三");
    req1.PICNAME = QStringLiteral("main.wir");
    req1.POINTX = 120;
    req1.POINTY = 240;
    PlaceSignResult res1;
    checks.expect(store->placeSign(req1, &res1, &error), QStringLiteral("挂第一块禁合牌：") + error);
    checks.expect(res1.historyRow.ID > 0 && res1.wrotePictureSign && res1.pictureRow.SIGNINDEX == res1.historyRow.ID,
                  QStringLiteral("挂牌同时写入 HISSIGNDATA 与 SIGNDATA"));
    const rtdb::ConfigStamp stamp1 = realtime.configStamp();
    checks.expect(stamp1.generation > 0 && stamp1.version == res1.configVersion,
                  QStringLiteral("挂牌立即向实时库段头发布改库版本号"));
    QSet<QString> touched;
    checks.expect(operate::readChangedTables(db, 0, res1.configVersion, &touched, &error) &&
                      touched.contains(QStringLiteral("HISSIGNDATA")) &&
                      touched.contains(QStringLiteral("SIGNDATA")),
                  QStringLiteral("RTMODIFYONLINE 记录了 HISSIGNDATA 与 SIGNDATA 变更"));

    PlaceSignRequest req2;
    req2.MODELID = 2;
    req2.EQUIPID = 101;
    req2.CREATEPERSON = QStringLiteral("李四");
    PlaceSignResult res2;
    checks.expect(store->placeSign(req2, &res2, &error), QStringLiteral("叠加第二块禁合牌：") + error);

    PlaceSignRequest req3;
    req3.MODELID = 5;
    req3.EQUIPID = 101;
    req3.CREATEPERSON = QStringLiteral("王五");
    PlaceSignResult res3;
    checks.expect(store->placeSign(req3, &res3, &error), QStringLiteral("叠加第三块提示牌：") + error);

    WfTables tables;
    checks.expect(test::loadTables(db, &tables, &error), QStringLiteral("WfConfigLoader 装载挂牌：") + error);
    WfConfig config(tables);
    LuaRuleEvaluator evaluator;
    IntegratedChecker integrated(&config, &evaluator);
    Gate gate(&config, &integrated);
    SimulatedStateView live;
    setOpenState(&live);

    // 合闸：被两块禁合牌同时硬闭锁；分闸：不被禁合牌闭锁。
    CheckResult r = viaChecker(&gate, operation(101, 2001, kOperTypeClose), live);
    checks.expect(!r.allowed && r.source == CheckSource::SafetySign &&
                      r.permit == Permit::Refused && r.message.contains(QStringLiteral("挂牌硬闭锁")) &&
                      r.message.contains(QStringLiteral("2 块")),
                  QStringLiteral("同设备叠加两块禁合牌时合闸被硬闭锁并报牌数：") + r.message);
    r = viaChecker(&gate, operation(101, 2001, kOperTypeOpen), live);
    checks.expect(r.allowed, QStringLiteral("仅挂禁合牌时分闸允许：") + r.message);

    // 摘除第一块禁合牌：剩余 2 块（其中仍有禁合牌 #2），合闸必须继续硬闭锁！
    int remaining = -1;
    checks.expect(store->removeSign(res1.historyRow.ID, QStringLiteral("张三"), &remaining, &error),
                  QStringLiteral("摘除第一块禁合牌：") + error);
    checks.expectInt(remaining, 2, QStringLiteral("摘除第一块后设备 101 剩余在线挂牌数"));
    checks.expect(!store->removeSign(res1.historyRow.ID, QStringLiteral("张三"), nullptr, &error),
                  QStringLiteral("重复摘同一块牌应失败"));

    // 核对关联的画面牌 SIGNDATA.NOACTIVE 已置 1。
    QList<DbRow> picRows;
    checks.expect(db->queryRows(QStringLiteral("SELECT \"NOACTIVE\" FROM \"SIGNDATA\" WHERE \"LOCALID\" = ?"),
                                QList<DbParam>() << DbParam::integerParam(res1.pictureRow.LOCALID),
                                &picRows, &error) &&
                      !picRows.isEmpty() && picRows.first().first().toInteger() == 1,
                  QStringLiteral("摘牌同步停用关联画面牌 SIGNDATA.NOACTIVE=1"));

    QList<arp::HISSIGNDATA> refreshed;
    checks.expect(store->listActiveSigns(&refreshed, &error), QStringLiteral("刷新在线挂牌列表"));
    config.setActiveSigns(refreshed);
    r = viaChecker(&gate, operation(101, 2001, kOperTypeClose), live);
    checks.expect(!r.allowed && r.source == CheckSource::SafetySign &&
                      r.message.contains(QStringLiteral("线路有人工作")),
                  QStringLiteral("摘掉一块后因第二块仍在，合闸仍被硬闭锁：") + r.message);

    // 摘除第二块禁合牌：仅剩提示牌（BANTYPE=0），合闸解除硬闭锁！
    checks.expect(store->removeSign(res2.historyRow.ID, QStringLiteral("李四"), &remaining, &error),
                  QStringLiteral("摘除第二块禁合牌：") + error);
    checks.expectInt(remaining, 1, QStringLiteral("仅剩一块提示牌"));
    checks.expect(store->listActiveSigns(&refreshed, &error), QStringLiteral("刷新在线挂牌列表"));
    config.setActiveSigns(refreshed);
    r = viaChecker(&gate, operation(101, 2001, kOperTypeClose), live);
    checks.expect(r.allowed && r.wfResult == WfResultPassed,
                  QStringLiteral("全部闭锁牌摘除后仅剩提示牌，合闸放行：") + r.message);

    // 清理提示牌，留干净库给下一段。
    checks.expect(store->removeSign(res3.historyRow.ID, QStringLiteral("王五"), &remaining, &error) &&
                      remaining == 0,
                  QStringLiteral("摘除提示牌后在线挂牌归零"));
    realtime.close();
}

void checkHardInterlockCannotBeBypassed(test::Checks &checks, db::Database *db, SignStore *store) {
    checks.section(QStringLiteral("挂牌硬闭锁不可旁路性与作用范围（设备/间隔/厂站）"));
    QString error;
    WfTables base;
    checks.expect(test::loadTables(db, &base, &error), QStringLiteral("装载基线表"));
    SimulatedStateView live;
    setOpenState(&live);

    // 给免五防设备 105（NEEDWFCHECK=0）挂禁合牌；验证 ISWFEXIST=0、WFLOCK=0、NEEDWFCHECK=0、WFINVALIDYK=1 都拦！
    PlaceSignRequest req;
    req.MODELID = 1;
    req.EQUIPID = 105;
    req.CREATEPERSON = QStringLiteral("赵六");
    PlaceSignResult res;
    checks.expect(store->placeSign(req, &res, &error), QStringLiteral("给无五防设备 105 挂禁合牌"));
    QList<arp::HISSIGNDATA> active;
    checks.expect(store->listActiveSigns(&active, &error), QStringLiteral("读在线挂牌"));

    // 1. NEEDWFCHECK=0 仍强制硬闭锁
    base.activeSigns = active;
    WfConfig cfg1(base);
    LuaRuleEvaluator eval;
    IntegratedChecker integrated(&cfg1, &eval);
    Gate gate1(&cfg1, &integrated);
    CheckResult r = viaChecker(&gate1, operation(105, 2005, kOperTypeClose), live);
    checks.expect(!r.allowed && r.source == CheckSource::SafetySign,
                  QStringLiteral("NEEDWFCHECK=0 遥控仍被挂牌硬闭锁：") + r.message);

    // 2. ISWFEXIST=0（全站无五防）仍强制硬闭锁
    WfTables noWf = base;
    noWf.sysInfo[0].ISWFEXIST = 0;
    WfConfig cfgNoWf(noWf);
    Gate gateNoWf(&cfgNoWf, nullptr);
    r = viaChecker(&gateNoWf, operation(105, 2005, kOperTypeClose), live);
    checks.expect(!r.allowed && r.source == CheckSource::SafetySign,
                  QStringLiteral("ISWFEXIST=0 时仍被挂牌硬闭锁：") + r.message);

    // 3. WFLOCK=0（五防闭锁退出）+ WFINVALIDYK=1 仍强制硬闭锁
    WfTables lockOff = base;
    lockOff.sysInfo[0].WFLOCK = 0;
    lockOff.activeSigns[0].EQUIPID = 101;
    WfConfig cfgLockOff(lockOff);
    Gate gateLockOff(&cfgLockOff, nullptr);
    r = viaChecker(&gateLockOff, operation(101, 2007, kOperTypeClose), live);
    checks.expect(!r.allowed && r.source == CheckSource::SafetySign,
                  QStringLiteral("WFLOCK=0 且 WFINVALIDYK=1 时仍被挂牌硬闭锁：") + r.message);

    // 4. 缺失模板 MODELID=9999：从严闭锁一切操作
    WfTables missingModel = base;
    missingModel.activeSigns[0].MODELID = 9999;
    missingModel.activeSigns[0].EQUIPID = 101;
    WfConfig cfgMissing(missingModel);
    Gate gateMissing(&cfgMissing, nullptr);
    r = viaChecker(&gateMissing, operation(101, 2001, kOperTypeOpen), live);
    checks.expect(!r.allowed && r.source == CheckSource::SafetySign,
                  QStringLiteral("未知标志牌模板从严闭锁分合操作：") + r.message);

    // 5. BANOBJECT=1（间隔级）：挂在间隔 1 的设备 101 上，闭锁同间隔设备 102，不闭锁间隔 2 设备 201
    WfTables bayScoped = base;
    bayScoped.activeSigns[0].MODELID = 6;
    bayScoped.activeSigns[0].EQUIPID = 101;
    WfConfig cfgBay(bayScoped);
    Gate gateBay(&cfgBay, nullptr);
    r = viaChecker(&gateBay, operation(102, 2002, kOperTypeOpen), live);
    checks.expect(!r.allowed && r.source == CheckSource::SafetySign,
                  QStringLiteral("间隔级挂牌闭锁同间隔其他设备 102：") + r.message);
    r = viaChecker(&gateBay, operation(201, 0, kOperTypeOpen), live);
    checks.expect(r.source != CheckSource::SafetySign,
                  QStringLiteral("间隔级挂牌不影响另一间隔设备 201"));

    // 6. BANOBJECT=2（全站级）：挂在站 1 间隔 1 设备 101 上，闭锁站 1 间隔 2 设备 201 合闸
    WfTables siteScoped = base;
    siteScoped.activeSigns[0].MODELID = 7;
    siteScoped.activeSigns[0].EQUIPID = 101;
    WfConfig cfgSite(siteScoped);
    Gate gateSite(&cfgSite, nullptr);
    r = viaChecker(&gateSite, operation(201, 0, kOperTypeClose), live);
    checks.expect(!r.allowed && r.source == CheckSource::SafetySign,
                  QStringLiteral("全站级挂牌闭锁同站不同间隔设备 201 合闸：") + r.message);

    // 7. SEQ-05 回归：无 EQUIPID/CTRLSIGNALID 的 ARPSET（仅传 BAYID 或 SITEID）同样受间隔/全站级挂牌与 BAYWFLOCKYXID 闭锁。
    {
        OperationRequest arpSetBay;
        arpSetBay.BAYID = 1;
        arpSetBay.SITEID = 1;
        arpSetBay.OPERTYPE = kOperTypeClose;
        r = viaChecker(&gateBay, arpSetBay, live);
        checks.expect(!r.allowed && r.source == CheckSource::SafetySign,
                      QStringLiteral("SEQ-05: 无 EQUIPID 的 ARPSET 经 BAYID 被间隔级挂牌硬闭锁：") +
                          r.message);

        OperationRequest arpSetOtherBay;
        arpSetOtherBay.BAYID = 2;
        arpSetOtherBay.OPERTYPE = kOperTypeClose;
        r = viaChecker(&gateBay, arpSetOtherBay, live);
        checks.expect(r.source != CheckSource::SafetySign,
                      QStringLiteral("SEQ-05: 间隔 1 挂牌不影响仅属间隔 2 的 ARPSET"));

        r = viaChecker(&gateSite, arpSetOtherBay, live);
        checks.expect(!r.allowed && r.source == CheckSource::SafetySign,
                      QStringLiteral("SEQ-05: 无 EQUIPID 的 ARPSET 经 BAYID->SITEID 被全站级挂牌硬闭锁：") +
                          r.message);

        // 仅传 BAYID（无 EQUIPID/CTRLSIGNALID）时 BAYWFLOCKYXID 亦生效。
        WfTables bayLockTables = base;
        bayLockTables.activeSigns.clear();
        for (int i = 0; i < bayLockTables.bays.size(); ++i) {
            if (bayLockTables.bays.at(i).BAYID == 1) {
                bayLockTables.bays[i].BAYWFLOCKYXID = 1007;
            }
        }
        WfConfig cfgBayLock(bayLockTables);
        IntegratedChecker intBayLock(&cfgBayLock, &eval);
        Gate gateBayLock(&cfgBayLock, &intBayLock);
        SimulatedStateView lockView;
        setOpenState(&lockView);
        lockView.setDigital(1007, 1);
        r = viaChecker(&gateBayLock, arpSetBay, lockView);
        checks.expect(!r.allowed && r.source == CheckSource::BayLock,
                      QStringLiteral("SEQ-05: 无 EQUIPID 的 ARPSET 经 BAYID 触发 BAYWFLOCKYXID 闭锁：") +
                          r.message);
    }

    checks.expect(store->removeSign(res.historyRow.ID, QStringLiteral("赵六"), nullptr, &error),
                  QStringLiteral("清理测试挂牌"));
}

void checkBayWfLockAndTicketRehearsal(test::Checks &checks, db::Database *db, SignStore *store) {
    checks.section(QStringLiteral("间隔五防闭锁遥信（BAYWFLOCKYXID）与操作票预演挂牌拦截"));
    QString error;
    WfTables tables;
    checks.expect(test::loadTables(db, &tables, &error), QStringLiteral("装载配置"));
    for (int i = 0; i < tables.bays.size(); ++i) {
        if (tables.bays.at(i).BAYID == 1) {
            tables.bays[i].BAYWFLOCKYXID = 1007;  // 用 1007 做间隔 1 的五防闭锁遥信
        }
    }
    WfConfig config(tables);
    LuaRuleEvaluator eval;
    IntegratedChecker integrated(&config, &eval);
    Gate gate(&config, &integrated);
    SimulatedStateView live;
    setOpenState(&live);

    // 闭锁遥信=0：放行
    live.setDigital(1007, 0);
    CheckResult r = viaChecker(&gate, operation(102, 2002, kOperTypeClose), live);
    checks.expect(r.allowed, QStringLiteral("间隔闭锁遥信为 0 时允许操作：") + r.message);

    // 闭锁遥信=1：闭锁
    live.setDigital(1007, 1);
    r = viaChecker(&gate, operation(102, 2002, kOperTypeClose), live);
    checks.expect(!r.allowed && r.source == CheckSource::BayLock &&
                      r.message.contains(QStringLiteral("间隔处于五防闭锁")),
                  QStringLiteral("间隔闭锁遥信为 1 时禁止操作：") + r.message);

    // 闭锁遥信品质无效：从严闭锁
    live.setDigital(1007, 0, kInvalidQuality);
    r = viaChecker(&gate, operation(102, 2002, kOperTypeClose), live);
    checks.expect(!r.allowed && r.source == CheckSource::BayLock &&
                      r.message.contains(QStringLiteral("状态不明")),
                  QStringLiteral("间隔闭锁遥信品质无效时按状态不明禁止：") + r.message);

    // WFLOCK=0 时：间隔五防闭锁随五防总开关退出（区别于挂牌硬闭锁）
    WfTables released = tables;
    released.sysInfo[0].WFLOCK = 0;
    WfConfig cfgRel(released);
    IntegratedChecker intRel(&cfgRel, &eval);
    Gate gateRel(&cfgRel, &intRel);
    live.setDigital(1007, 1);
    r = viaChecker(&gateRel, operation(102, 2002, kOperTypeClose), live);
    checks.expect(r.allowed && r.permit == Permit::LockReleased,
                  QStringLiteral("五防总闭锁退出时间隔五防闭锁随总开关放行并提示：") + r.message);

    // 操作票预演：给断路器 101 挂「禁止合闸，有人工作」后，含「合断路器」的操作票预演必须不通过；摘牌后通过。
    live.setDigital(1007, 0);
    PlaceSignRequest req;
    req.MODELID = 1;
    req.EQUIPID = 101;
    req.CREATEPERSON = QStringLiteral("票务测试人");
    PlaceSignResult placed;
    checks.expect(store->placeSign(req, &placed, &error), QStringLiteral("预演前给断路器 101 挂禁合牌"));
    QList<arp::HISSIGNDATA> active;
    checks.expect(store->listActiveSigns(&active, &error), QStringLiteral("刷新在线挂牌"));
    config.setActiveSigns(active);

    TicketStore ticketStore(db);
    TicketBuilder builder(&config);
    Ticket ticket;
    ticket.head.TICKETTYPE = kTicketTypeOperation;
    ticket.head.NAME = QStringLiteral("挂牌拦截测试票");
    checks.expect(builder.appendOperation(101, kOperTypeClose, &ticket.items, &error),
                  QStringLiteral("生成合断路器票项"));
    checks.expect(ticketStore.create(&ticket, &error), QStringLiteral("保存测试操作票"));

    TicketRunner runner(&config, &ticketStore, &gate);
    runner.setLiveView(&live);
    auto runRehearsal = [&runner](qint64 ticketId, bool *passed, QString *msg) {
        QEventLoop loop;
        bool done = false;
        QObject::connect(&runner, &TicketRunner::rehearsalFinished, &loop,
                         [&](qint64 id, bool ok, qint64, const QString &text) {
                             if (id == ticketId) {
                                 *passed = ok;
                                 *msg = text;
                                 done = true;
                                 loop.quit();
                             }
                         });
        QTimer::singleShot(3000, &loop, &QEventLoop::quit);
        QString err;
        if (!runner.rehearse(ticketId, &err)) {
            *passed = false;
            *msg = err;
            return false;
        }
        if (!done) {
            loop.exec();
        }
        return done;
    };

    bool passed = true;
    QString msg;
    checks.expect(runRehearsal(ticket.head.ID, &passed, &msg) && !passed &&
                      msg.contains(QStringLiteral("挂牌硬闭锁")),
                  QStringLiteral("挂牌期间操作票预演被挂牌硬闭锁拦下：") + msg);

    checks.expect(store->removeSign(placed.historyRow.ID, QStringLiteral("票务测试人"), nullptr, &error),
                  QStringLiteral("摘牌后再预演"));
    checks.expect(store->listActiveSigns(&active, &error), QStringLiteral("刷新在线挂牌"));
    config.setActiveSigns(active);
    passed = false;
    msg.clear();
    checks.expect(runRehearsal(ticket.head.ID, &passed, &msg) && passed,
                  QStringLiteral("摘牌后同一张操作票预演通过：") + msg);
}

class InstantControlSink : public ControlSink {
public:
    InstantControlSink(TicketRunner *runner, SimulatedStateView *live, const WfConfig *config)
        : m_runner(runner), m_live(live), m_config(config), sentCount(0) {}

    bool sendControl(const ControlOrder &order, QString *error) override {
        Q_UNUSED(error);
        ++sentCount;
        double target = 0.0;
        if (targetPositionOf(order.OPERTYPE, &target)) {
            const arp::RTCONTROL *ctrl = m_config->findControl(order.CTRLSIGNALID);
            if (ctrl != nullptr) {
                const arp::CFGEQUIP *eq = m_config->findEquip(ctrl->EQUIPID);
                if (eq != nullptr && eq->STATEYXID > 0) {
                    m_live->setDigital(eq->STATEYXID, target);
                }
            }
        }
        const qint64 tid = order.ticketId;
        const qint64 itemIdx = order.ticketItem;
        TicketRunner *runner = m_runner;
        QTimer::singleShot(0, runner, [runner, tid, itemIdx]() {
            runner->controlFinished(tid, itemIdx, true, QStringLiteral("模拟装置执行成功"));
        });
        return true;
    }

    TicketRunner *m_runner;
    SimulatedStateView *m_live;
    const WfConfig *m_config;
    int sentCount;
};

void checkResponsibilityAndTicketSignItems(test::Checks &checks, db::Database *db,
                                           SignStore *store) {
    std::printf("== 摘牌权责校验与操作票自动挂/摘牌预演及执行\n");
    QString error;

    // 1. 「谁挂牌、谁摘牌」：非原挂牌人无监护确认拒摘，自监护拒摘，带监护确认代摘成功。
    PlaceSignRequest req;
    req.MODELID = 1;
    req.EQUIPID = 101;
    req.CREATEPERSON = QStringLiteral("原挂牌员甲");
    PlaceSignResult placed;
    checks.expect(store->placeSign(req, &placed, &error), QStringLiteral("原挂牌员甲挂牌成功"));

    RemoveSignRequest bad1;
    bad1.signHistoryId = placed.historyRow.ID;
    bad1.OVERPERSON = QStringLiteral("值班员乙");
    bad1.requireSamePersonOrSupervisor = true;
    checks.expect(!store->removeSign(bad1, nullptr, &error),
                  QStringLiteral("非原挂牌人未填监护确认拒摘"));

    RemoveSignRequest bad2 = bad1;
    bad2.supervisorName = QStringLiteral("值班员乙");
    checks.expect(!store->removeSign(bad2, nullptr, &error),
                  QStringLiteral("代摘牌不能由摘牌人自己充当监护人"));

    RemoveSignRequest okDelegated = bad1;
    okDelegated.supervisorName = QStringLiteral("当值值长丙");
    int rem = -1;
    checks.expect(store->removeSign(okDelegated, &rem, &error) && rem == 0,
                  QStringLiteral("带值长监护确认代摘牌成功且设备剩余 0 块"));

    // 2. 操作票自动摘牌 + 送电（RemoveSign -> Close）与错序拦截（Close -> RemoveSign）。
    PlaceSignRequest req2;
    req2.MODELID = 1;
    req2.EQUIPID = 101;
    req2.CREATEPERSON = QStringLiteral("检修甲");
    PlaceSignResult placed2;
    checks.expect(store->placeSign(req2, &placed2, &error), QStringLiteral("为送电票挂一块禁合牌"));

    WfTables tables;
    checks.expect(test::loadTables(db, &tables, &error), QStringLiteral("加载含在线挂牌的五防配置"));
    WfConfig config(tables);
    LuaRuleEvaluator evaluator;
    IntegratedChecker integrated(&config, &evaluator);
    Gate gate(&config, &integrated);
    SimulatedStateView live;
    live.setDigital(1001, 0);
    live.setDigital(1002, 1);
    live.setDigital(1003, 1);
    live.setDigital(1004, 0);
    live.setDigital(1006, 1);  // 规则 7 要求手动刀闸 106 在合位
    live.setDigital(1007, 0);  // 间隔未闭锁

    TicketStore ticketStore(db);
    TicketBuilder builder(&config);

    // 2a. 错序票：先合断路器再摘牌 -> 预演必须在第 1 项被挂牌硬闭锁拦截！
    Ticket wrongOrder;
    wrongOrder.head.TICKETTYPE = kTicketTypeOperation;
    wrongOrder.head.NAME = QStringLiteral("错序送电票");
    checks.expect(builder.appendOperation(101, kOperTypeClose, &wrongOrder.items, &error) &&
                      builder.appendRemoveSign(101, 1, &wrongOrder.items, &error) &&
                      ticketStore.create(&wrongOrder, &error),
                  QStringLiteral("生成错序送电票"));

    // 2b. 正序票：先摘牌再合断路器 -> 模拟预演自动推演摘牌并通过；真实执行自动摘牌后合闸成功！
    Ticket energize;
    energize.head.TICKETTYPE = kTicketTypeOperation;
    energize.head.NAME = QStringLiteral("正序摘牌送电票");
    checks.expect(builder.appendRemoveSign(101, 1, &energize.items, &error) &&
                      builder.appendOperation(101, kOperTypeClose, &energize.items, &error) &&
                      ticketStore.create(&energize, &error),
                  QStringLiteral("生成正序摘牌送电票"));

    TicketRunner runner(&config, &ticketStore, &gate);
    runner.setLiveView(&live);
    runner.setSignStore(store);
    InstantControlSink sink(&runner, &live, &config);
    runner.setControlSink(&sink);
    QObject::connect(&runner, &TicketRunner::signsChanged, [&config, store]() {
        QList<arp::HISSIGNDATA> fresh;
        QString err;
        if (store->listActiveSigns(&fresh, &err)) {
            config.setActiveSigns(fresh);
        }
    });

    auto runRehearsal = [&runner](qint64 ticketId, bool *passed, QString *msg) {
        QEventLoop loop;
        bool done = false;
        QObject::connect(&runner, &TicketRunner::rehearsalFinished, &loop,
                         [&](qint64 id, bool ok, qint64, const QString &text) {
                             if (id == ticketId) {
                                 *passed = ok;
                                 *msg = text;
                                 done = true;
                                 loop.quit();
                             }
                         });
        QTimer::singleShot(3000, &loop, &QEventLoop::quit);
        QString err;
        if (!runner.rehearse(ticketId, &err)) {
            *passed = false;
            *msg = err;
            return false;
        }
        if (!done) {
            loop.exec();
        }
        return done;
    };

    auto runExecution = [&runner](qint64 ticketId, const arp::WFEXECUTETICKET &who, bool *completed,
                                  QString *msg) {
        QEventLoop loop;
        bool done = false;
        QObject::connect(&runner, &TicketRunner::itemAwaitingConfirmation, &loop,
                         [&runner, ticketId](qint64 id, qint64) {
                             if (id == ticketId) {
                                 QTimer::singleShot(0, &runner, &TicketRunner::confirmItem);
                             }
                         });
        QObject::connect(&runner, &TicketRunner::executionFinished, &loop,
                         [&](qint64 id, bool ok, qint64, const QString &text) {
                             if (id == ticketId) {
                                 *completed = ok;
                                 *msg = text;
                                 done = true;
                                 loop.quit();
                             }
                         });
        QTimer::singleShot(3000, &loop, &QEventLoop::quit);
        QString err;
        if (!runner.execute(ticketId, who, &err)) {
            *completed = false;
            *msg = err;
            return false;
        }
        if (!done) {
            loop.exec();
        }
        return done;
    };

    bool ok = false;
    QString msg;
    checks.expect(runRehearsal(wrongOrder.head.ID, &ok, &msg) && !ok &&
                      msg.contains(QStringLiteral("挂牌硬闭锁")),
                  QStringLiteral("错序送电票（先合后摘）预演被挂牌硬闭锁拦下：") + msg);

    ok = false;
    msg.clear();
    checks.expect(runRehearsal(energize.head.ID, &ok, &msg) && ok,
                  QStringLiteral("正序送电票（先摘后合）预演推演摘牌并通过：") + msg);
    // 预演绝不能真的改动数据库里的在线挂牌！
    QList<arp::HISSIGNDATA> afterRehearse;
    checks.expect(store->listActiveSignsForEquip(101, &afterRehearse, &error) &&
                      afterRehearse.size() == 1,
                  QStringLiteral("预演推演摘牌不修改真实数据库挂牌"));

    arp::WFEXECUTETICKET who;
    who.OPERATOR = QStringLiteral("操作人甲");
    who.SUPERVISOR = QStringLiteral("监护人乙");
    who.WATCH = QStringLiteral("值长丙");
    who.EXECUTEMODE = kExecuteModeContinuous;
    who.CREATETICKETMODE = kCreateModeDiagram;
    ok = false;
    msg.clear();
    checks.expect(runExecution(energize.head.ID, who, &ok, &msg) && ok && sink.sentCount == 1,
                  QStringLiteral("正序送电票真实执行自动摘牌并合闸成功：") + msg);
    QList<arp::HISSIGNDATA> afterExec;
    checks.expect(store->listActiveSignsForEquip(101, &afterExec, &error) && afterExec.isEmpty(),
                  QStringLiteral("送电票执行后数据库在线挂牌已自动摘除"));

    // 3. 停电检修票（Open -> Check -> PlaceSign）：若在 PlaceSign 后误加 Close，预演必须拦下！
    Ticket badOutage;
    badOutage.head.TICKETTYPE = kTicketTypeOperation;
    badOutage.head.NAME = QStringLiteral("停电挂牌后误合闸票");
    checks.expect(builder.appendOperation(101, kOperTypeOpen, &badOutage.items, &error) &&
                      builder.appendPlaceSign(101, 1, &badOutage.items, &error) &&
                      builder.appendOperation(101, kOperTypeClose, &badOutage.items, &error) &&
                      ticketStore.create(&badOutage, &error),
                  QStringLiteral("生成停电挂牌后误合闸票"));
    ok = true;
    msg.clear();
    checks.expect(runRehearsal(badOutage.head.ID, &ok, &msg) && !ok &&
                      msg.contains(QStringLiteral("挂牌硬闭锁")),
                  QStringLiteral("预演捕获停电自动挂牌后的违规合闸项：") + msg);

    Ticket outage;
    outage.head.TICKETTYPE = kTicketTypeOperation;
    outage.head.NAME = QStringLiteral("标准停电挂牌票");
    checks.expect(builder.appendOperation(101, kOperTypeOpen, &outage.items, &error),
                  QStringLiteral("停电票加拉开断路器项"));
    builder.appendItem(kExecuteTypeCheck, QStringLiteral("检查断路器确在分位"), 1001, kOperTypeOpen,
                       &outage.items);
    checks.expect(builder.appendPlaceSign(101, 1, &outage.items, &error) &&
                      ticketStore.create(&outage, &error),
                  QStringLiteral("生成标准停电挂牌票"));
    ok = false;
    msg.clear();
    checks.expect(runRehearsal(outage.head.ID, &ok, &msg) && ok,
                  QStringLiteral("标准停电挂牌票预演通过：") + msg);
    ok = false;
    msg.clear();
    checks.expect(runExecution(outage.head.ID, who, &ok, &msg) && ok,
                  QStringLiteral("标准停电挂牌票执行完成：") + msg);
    QList<arp::HISSIGNDATA> afterOutage;
    checks.expect(store->listActiveSignsForEquip(101, &afterOutage, &error) &&
                      afterOutage.size() == 1 && afterOutage.first().MODELID == 1,
                  QStringLiteral("停电票执行后已自动挂牌落库并生效"));
    // 清理挂牌前核对批量摘牌同样强制校验「本人摘牌或他人经独立监护人摘牌」（P0-2）
    int removedCount = 0;
    int leftCount = 0;
    checks.expect(!store->removeSignsForEquip(101, 0, QStringLiteral("无关值班员"), QString(),
                                              &removedCount, &leftCount, &error) &&
                      error.contains(QStringLiteral("监护人")),
                  QStringLiteral("removeSignsForEquip 拒绝无监护人代摘他人挂牌：") + error);
    checks.expect(!store->removeSignsForEquip(101, 0, QStringLiteral("无关值班员"),
                                              QStringLiteral("无关值班员"), &removedCount,
                                              &leftCount, &error) &&
                      error.contains(QStringLiteral("监护人")),
                  QStringLiteral("removeSignsForEquip 拒绝摘牌人与监护人同名代摘：") + error);
    checks.expect(store->removeSignsForEquip(101, 0, QStringLiteral("无关值班员"),
                                             QStringLiteral("独立监护人丁"), &removedCount,
                                             &leftCount, &error) &&
                      removedCount == 1 && leftCount == 0,
                  QStringLiteral("removeSignsForEquip 经独立监护人核准后可代摘牌：") + error);

    // 4. 票内自动挂牌传入 PictureSignResolver 时同步写入 SIGNDATA 画面坐标（P0-2）
    runner.setPictureSignResolver(
        [](qint64 equipId, QString *picName, qint64 *pointX, qint64 *pointY) {
            if (equipId != 101) {
                return false;
            }
            *picName = QStringLiteral("substation_main.wir");
            *pointX = 360;
            *pointY = 480;
            return true;
        });
    Ticket outageWithPic;
    outageWithPic.head.TICKETTYPE = kTicketTypeOperation;
    outageWithPic.head.NAME = QStringLiteral("带画面坐标的自动挂牌票");
    checks.expect(builder.appendPlaceSign(101, 1, &outageWithPic.items, &error) &&
                      ticketStore.create(&outageWithPic, &error),
                  QStringLiteral("创建带画面坐标定位器的自动挂牌票"));
    ok = false;
    msg.clear();
    checks.expect(runRehearsal(outageWithPic.head.ID, &ok, &msg) && ok &&
                      runExecution(outageWithPic.head.ID, who, &ok, &msg) && ok,
                  QStringLiteral("执行带画面坐标定位器的自动挂牌票：") + msg);
    QList<arp::HISSIGNDATA> withPicSigns;
    QList<DbRow> picCoordRows;
    checks.expect(
        store->listActiveSignsForEquip(101, &withPicSigns, &error) && withPicSigns.size() == 1 &&
            db->queryRows(
                QStringLiteral("SELECT \"PICNAME\", \"POINTX\", \"POINTY\", \"NOACTIVE\" "
                               "FROM \"SIGNDATA\" WHERE \"SIGNINDEX\" = ?"),
                QList<DbParam>() << DbParam::integerParam(withPicSigns.first().ID), &picCoordRows,
                &error) &&
            !picCoordRows.isEmpty() &&
            picCoordRows.first().at(0).text() == QStringLiteral("substation_main.wir") &&
            picCoordRows.first().at(1).toInteger() == 360 &&
            picCoordRows.first().at(2).toInteger() == 480 &&
            picCoordRows.first().at(3).toInteger() == 0,
        QStringLiteral("票内自动挂牌同步写入 SIGNDATA 画面名与坐标"));
    checks.expect(store->removeSign(withPicSigns.first().ID, QStringLiteral("操作人甲"), nullptr,
                                    &error),
                  QStringLiteral("清理带画面坐标的自动挂牌"));
}

void checkReviewGrowModeAndFormatter(test::Checks &checks, db::Database *db) {
    std::printf("== 审核流、按月/按年票号清零与票面分页格式化\n");
    QString error;

    // 1. 开启开票后审核（ISNEEDCHECKAFTERTICKET = 1），核对审核状态流。
    checks.expect(
        db->exec(QStringLiteral("UPDATE CFGWFSYSPARAM SET ISNEEDCHECKAFTERTICKET = 1, "
                                "ISNEEDREHEARSEBEFOREEXE = 1"),
                 &error),
        QStringLiteral("开启操作票审核与预演双重门槛"));
    WfTables tables;
    checks.expect(test::loadTables(db, &tables, &error), QStringLiteral("重新装载审核参数配置"));
    WfConfig config(tables);
    checks.expect(config.reviewRequired() && config.rehearsalRequired(),
                  QStringLiteral("配置正确读取 ISNEEDCHECKAFTERTICKET=1"));
    LuaRuleEvaluator evaluator;
    IntegratedChecker integrated(&config, &evaluator);
    Gate gate(&config, &integrated);
    SimulatedStateView live;
    live.setDigital(1001, 0);
    live.setDigital(1002, 1);
    live.setDigital(1003, 1);
    live.setDigital(1004, 0);
    live.setDigital(1007, 0);

    TicketStore store(db);
    TicketBuilder builder(&config);
    Ticket t;
    t.head.TICKETTYPE = kTicketTypeOperation;
    t.head.NAME = QStringLiteral("审核流验证票<110kV>");
    builder.appendItem(kExecuteTypePrompt, QStringLiteral("核对设备名称编号"), 0, 0, &t.items);
    builder.appendItem(kExecuteTypePrompt, QStringLiteral("验电确认无电压"), 0, 0, &t.items);
    builder.appendItem(kExecuteTypePrompt, QStringLiteral("检查接地良好"), 0, 0, &t.items);
    builder.appendItem(kExecuteTypePrompt, QStringLiteral("悬挂标示牌"), 0, 0, &t.items);
    builder.appendItem(kExecuteTypePrompt, QStringLiteral("汇报调度操作完毕"), 0, 0, &t.items);
    checks.expect(store.create(&t, &error), QStringLiteral("创建审核流验证票"));

    TicketRunner runner(&config, &store, &gate);
    runner.setLiveView(&live);
    InstantControlSink sink(&runner, &live, &config);
    runner.setControlSink(&sink);

    arp::WFEXECUTETICKET who;
    who.OPERATOR = QStringLiteral("操作甲");
    who.SUPERVISOR = QStringLiteral("监护乙");
    who.WATCH = QStringLiteral("值长丙");
    who.EXECUTEMODE = kExecuteModeContinuous;
    checks.expect(!runner.execute(t.head.ID, who, &error),
                  QStringLiteral("未审核未预演的票拒绝执行"));

    // 提交审核 -> 退回修改 -> 重新提交 -> 批准 -> 未预演仍拒执行 -> 预演通过变为 ReadyToExecute
    checks.expect(store.submitForReview(t.head.ID, &error), QStringLiteral("提交审核"));
    checks.expect(store.rejectReview(t.head.ID, &error), QStringLiteral("审核退回修改回到 Draft"));
    Ticket reloaded;
    checks.expect(store.load(t.head.ID, &reloaded, &error) && reloaded.state() == TicketState::Draft,
                  QStringLiteral("退回后状态为 Draft"));
    checks.expect(store.submitForReview(t.head.ID, &error) && store.approve(t.head.ID, &error),
                  QStringLiteral("再次提交审核并批准为 Approved"));
    checks.expect(!runner.execute(t.head.ID, who, &error),
                  QStringLiteral("已审核但未预演时仍拒绝执行"));

    // 对 Approved 票执行预演 -> 升级为 ReadyToExecute
    {
        QEventLoop loop;
        bool passed = false;
        QObject::connect(&runner, &TicketRunner::rehearsalFinished, &loop,
                         [&](qint64 id, bool ok, qint64, const QString &) {
                             if (id == t.head.ID) {
                                 passed = ok;
                                 loop.quit();
                             }
                         });
        QTimer::singleShot(3000, &loop, &QEventLoop::quit);
        checks.expect(runner.rehearse(t.head.ID, &error), QStringLiteral("对已批准票发起预演"));
        loop.exec();
        checks.expect(passed && store.load(t.head.ID, &reloaded, &error) &&
                          reloaded.state() == TicketState::ReadyToExecute,
                      QStringLiteral("已批准票预演通过后进入 ReadyToExecute"));
    }

    // 2. 票号按月清零与按年清零 + {YYYYMM} 前缀替换
    checks.expect(
        db->exec(QStringLiteral(
                     "UPDATE CFGWFTICKETTEMPLATEPARA SET TICKETNO = 12, TICKETNOLENGTH = 4, "
                     "PREFIXOFTICKETNO = 'CZ-{YYYYMM}-', TICKETNOGROWMODE = 1"),
                 &error),
        QStringLiteral("配置按月清零票号参数"));
    qint64 no1 = 0;
    QString disp1;
    const QDateTime sameMonth = QDateTime::fromString(QStringLiteral("2026-11-29 10:00:00"),
                                                      QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    // 清理前面用例归档的历史票，使按月/按年票号清零的时间锚点完全确定（不依赖本机系统日期）。
    checks.expect(
        db->exec(QStringLiteral("DELETE FROM WFHISTORYTICKET"), &error) &&
            db->exec(QStringLiteral("DELETE FROM WFEXECUTETICKET"), &error) &&
            db->exec(QStringLiteral(
                         "INSERT INTO WFHISTORYTICKET (ID, WFHISTORYTICKETNAME, STARTTIME, TICKETNO, "
                         "EXECUTERESULT) VALUES (9901, '十一月历史票', '2026-11-15 09:00:00', 12, 1)"),
                     &error),
        QStringLiteral("写入 2026-11 历史票时间锚点"));
    checks.expect(store.nextTicketNoAt(sameMonth, &no1, &disp1, &error) && no1 == 13 &&
                      disp1 == QStringLiteral("CZ-202611-0013"),
                  QStringLiteral("同月票号顺延递增：") + disp1);

    const QDateTime nextMonth = QDateTime::fromString(QStringLiteral("2026-12-01 08:00:00"),
                                                      QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    qint64 no2 = 0;
    QString disp2;
    checks.expect(store.nextTicketNoAt(nextMonth, &no2, &disp2, &error) && no2 == 1 &&
                      disp2 == QStringLiteral("CZ-202612-0001"),
                  QStringLiteral("跨月票号自动清零从 1 重编：") + disp2);

    checks.expect(
        db->exec(QStringLiteral(
                     "UPDATE CFGWFTICKETTEMPLATEPARA SET TICKETNO = 88, "
                     "PREFIXOFTICKETNO = 'ND-{YYYY}-', TICKETNOGROWMODE = 2"),
                 &error),
        QStringLiteral("配置按年清零票号参数"));
    const QDateTime nextYear = QDateTime::fromString(QStringLiteral("2027-01-01 00:05:00"),
                                                     QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    qint64 no3 = 0;
    QString disp3;
    checks.expect(store.nextTicketNoAt(nextYear, &no3, &disp3, &error) && no3 == 1 &&
                      disp3 == QStringLiteral("ND-2027-0001"),
                  QStringLiteral("跨年票号自动清零从 1 重编：") + disp3);

    // 3. WFTICKETTEMPLATEPARA 装载与 TicketFormatter 分页/HTML/纯文本输出
    checks.expect(
        db->exec(QStringLiteral(
                     "INSERT INTO WFTICKETTEMPLATEPARA (ID, TEMPLATENAME, TEMPLATEDIR, "
                     "PAGENOBEGINX, PAGENOBEGINY, ITEMNOBEGINX, ITEMNOBEGINY, PAGEROWS, PAGECOLS, "
                     "TASKNAMEBEGINX, TASKNAMEBEGINY, TASKNAMEROWS, TASKNAMECOLS, ITEMBEGINX, "
                     "ITEMBEGINY, ITEMROWS, ITEMCOLS, REMARKBEGINX, REMARKBEGINY, REMARKROWS, "
                     "REMARKCOLS, TASKNAMEPARA, PAGENOBEGIN, PAGENOADDPARA, PAGENOPREFIX, "
                     "PAGENODIGIT, UPFOLLOW, UPFOLLOWPOSPARA, DOWNFOLLOW, DOWNFOLLOWPOSPARA) "
                     "VALUES (1, '变电站倒闸操作票标准模板', '', 0, 0, 0, 0, 2, 1, 0, 0, 1, 1, 0, "
                     "0, 2, 1, 0, 0, 1, 1, 0, 1, 1, 'P', 2, '承上页续', 0, '接下页续', 0)"),
                 &error),
        QStringLiteral("写入 WFTICKETTEMPLATEPARA 打印模板"));
    arp::WFTICKETTEMPLATEPARA printTpl;
    bool tplFound = false;
    checks.expect(store.loadPrintTemplate(&printTpl, &tplFound, &error) && tplFound &&
                      printTpl.ITEMROWS == 2,
                  QStringLiteral("装载打印模板成功"));
    const QList<TicketPrintPage> pages = TicketFormatter::paginate(reloaded, &printTpl);
    checks.expect(pages.size() == 3 && pages.at(0).pageNoText == QStringLiteral("P01") &&
                      pages.at(0).upFollowText.isEmpty() &&
                      pages.at(0).downFollowText == QStringLiteral("接下页续") &&
                      pages.at(1).upFollowText == QStringLiteral("承上页续") &&
                      pages.at(1).downFollowText == QStringLiteral("接下页续") &&
                      pages.at(2).pageNoText == QStringLiteral("P03") &&
                      pages.at(2).downFollowText.isEmpty() && pages.at(2).items.size() == 1,
                  QStringLiteral("5 项按每页 2 项分为 3 页，页号与承上页/接下页正确"));

    TicketPrintMeta meta;
    meta.stationName = QStringLiteral("测试变电站");
    meta.bayName = QStringLiteral("110kV 出线间隔");
    meta.ticketNoDisplay = disp2;
    meta.operatorName = QStringLiteral("操作甲");
    meta.supervisorName = QStringLiteral("监护乙");
    meta.watchName = QStringLiteral("值长丙");
    meta.executeResultText = QStringLiteral("已就绪");
    const QString html = TicketFormatter::formatHtml(reloaded, meta, &printTpl);
    const QString plain = TicketFormatter::formatText(reloaded, meta, &printTpl);
    checks.expect(html.contains(QStringLiteral("&lt;110kV&gt;")) &&
                      html.contains(QStringLiteral("变电站倒闸操作票标准模板")) &&
                      html.contains(QStringLiteral("接下页续")) &&
                      plain.contains(QStringLiteral("CZ-202612-0001")) &&
                      plain.contains(QStringLiteral("汇报调度操作完毕")),
                  QStringLiteral("HTML 转义与纯文本票面输出完整"));

    // 4. CFGWFTICKETTEMPLATEPARA 负值隐藏开关（UPFOLLOWPROP=-1, DOWNFOLLOWPROP=-1, TASKNAMESHOW=-1）
    arp::CFGWFTICKETTEMPLATEPARA hidePara;
    hidePara.UPFOLLOWPROP = -1;
    hidePara.DOWNFOLLOWPROP = -1;
    hidePara.TASKNAMESHOW = -1;
    const QList<TicketPrintPage> hiddenPages =
        TicketFormatter::paginate(reloaded, &printTpl, &hidePara);
    const QString hiddenPlain =
        TicketFormatter::formatText(reloaded, meta, &printTpl, &hidePara);
    checks.expect(hiddenPages.size() == 3 && hiddenPages.at(0).downFollowText.isEmpty() &&
                      hiddenPages.at(1).upFollowText.isEmpty() &&
                      !hiddenPlain.contains(QStringLiteral("操作任务：")),
                  QStringLiteral("CFGWFTICKETTEMPLATEPARA 负值开关正确隐藏承上页/接下页与操作任务栏"));
}

void checkWf05AndSeam03Regressions(test::Checks &checks, db::Database *db, SignStore *store) {
    checks.section(QStringLiteral("WF-05/SEAM-03：saveModel 改库版本、即时挂牌门铃 bumpSignGeneration 与并发挂牌防撞号"));
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    rtdb::Capacity cap;
    cap.digitalPoints = 16;
    checks.expect(realtime.open(cap) == rtdb::kOk,
                  QStringLiteral("打开实时库核对即时挂牌门铃与模板改库版本"));

    int doorbellHits = 0;
    store->setSignDoorbell([&doorbellHits]() { ++doorbellHits; });

    QString error;
    qint64 verBefore = 0;
    checks.expect(operate::readConfigVersion(db, &verBefore, &error),
                  QStringLiteral("读取保存模板前的配置版本"));
    const std::uint32_t signGen0 = realtime.signGeneration();

    // 1. saveModel 更新已有模板 BANTYPE -> 写入 OnlineModifyLog (CFGSIGNMODEL) 并递增 signGeneration + 回调门铃！
    arp::CFGSIGNMODEL updatedModel =
        makeModel(5, QStringLiteral("在此工作（升级禁合）"), kSignBanObjectEquip, kSignBanClose);
    checks.expect(store->saveModel(updatedModel, QStringLiteral("维护员甲"), &error),
                  QStringLiteral("WF-05: saveModel 更新模板写 OnlineModifyLog：") + error);
    qint64 verAfterModel = 0;
    QSet<QString> modelTouched;
    checks.expect(operate::readConfigVersion(db, &verAfterModel, &error) &&
                      verAfterModel > verBefore &&
                      operate::readChangedTables(db, verBefore, verAfterModel, &modelTouched,
                                                 &error) &&
                      modelTouched.contains(QStringLiteral("CFGSIGNMODEL")),
                  QStringLiteral("WF-05: saveModel 在 RTMODIFYONLINE 登记 CFGSIGNMODEL 变更"));
    checks.expect(realtime.configStamp().version == verAfterModel &&
                      realtime.signGeneration() > signGen0 && doorbellHits == 1,
                  QStringLiteral("SEAM-03: saveModel 即时发布版本并递增 signGeneration 门铃"));

    // 恢复模板 5 为提示牌，并检验 placeSign / removeSign 即时递增 signGeneration！
    checks.expect(store->saveModel(makeModel(5, QStringLiteral("在此工作"), kSignBanObjectEquip,
                                             kSignBanNone),
                                   &error),
                  QStringLiteral("恢复模板 5 为提示牌"));
    const std::uint32_t signGen1 = realtime.signGeneration();
    PlaceSignRequest pReq;
    pReq.MODELID = 1;
    pReq.EQUIPID = 101;
    pReq.CREATEPERSON = QStringLiteral("门铃测试员");
    PlaceSignResult pRes;
    checks.expect(store->placeSign(pReq, &pRes, &error) &&
                      realtime.signGeneration() == signGen1 + 1 && doorbellHits == 3,
                  QStringLiteral("SEAM-03: placeSign 成功后立即 bumpSignGeneration"));
    checks.expect(store->removeSign(pRes.historyRow.ID, QStringLiteral("门铃测试员"), nullptr,
                                    &error) &&
                      realtime.signGeneration() == signGen1 + 2 && doorbellHits == 4,
                  QStringLiteral("SEAM-03: removeSign 成功后立即 bumpSignGeneration"));

    // 2. 双独立数据库连接多线程并发 placeSign：核对 HISSIGNDATA.ID 与 SIGNDATA.LOCALID 严格唯一无撞号！
    // 注意 QSqlDatabase 具有线程亲和性，连接必须在各自工作线程内打开与关闭。
    db::DatabaseConfig cfg;
    cfg.driver = db->driver();
    cfg.library = db->libraryPath();
    cfg.database = db->databaseName();

    const int kPerThread = 6;
    QList<qint64> idsA;
    QList<qint64> idsB;
    bool okA = true;
    bool okB = true;
    QString errA;
    QString errB;

    std::thread workerA([&]() {
        db::Database connA;
        if (!connA.loadFromConfig(cfg, QString(), &errA) || !connA.open(&errA)) {
            okA = false;
            return;
        }
        connA.exec(QStringLiteral("PRAGMA busy_timeout = 3000"), &errA);
        SignStore storeA(&connA);
        for (int i = 0; i < kPerThread; ++i) {
            PlaceSignRequest r;
            r.MODELID = 1;
            r.EQUIPID = 101;
            r.CREATEPERSON = QStringLiteral("并发甲");
            r.PICNAME = QStringLiteral("concurrent.wir");
            PlaceSignResult out;
            if (!storeA.placeSign(r, &out, &errA)) {
                okA = false;
                break;
            }
            idsA.append(out.historyRow.ID);
        }
        connA.close();
    });
    std::thread workerB([&]() {
        db::Database connB;
        if (!connB.loadFromConfig(cfg, QString(), &errB) || !connB.open(&errB)) {
            okB = false;
            return;
        }
        connB.exec(QStringLiteral("PRAGMA busy_timeout = 3000"), &errB);
        SignStore storeB(&connB);
        for (int i = 0; i < kPerThread; ++i) {
            PlaceSignRequest r;
            r.MODELID = 2;
            r.EQUIPID = 101;
            r.CREATEPERSON = QStringLiteral("并发乙");
            r.PICNAME = QStringLiteral("concurrent.wir");
            PlaceSignResult out;
            if (!storeB.placeSign(r, &out, &errB)) {
                okB = false;
                break;
            }
            idsB.append(out.historyRow.ID);
        }
        connB.close();
    });
    workerA.join();
    workerB.join();

    QSet<qint64> uniqueIds;
    for (int i = 0; i < idsA.size(); ++i) {
        uniqueIds.insert(idsA.at(i));
    }
    for (int i = 0; i < idsB.size(); ++i) {
        uniqueIds.insert(idsB.at(i));
    }
    checks.expect(okA && okB && uniqueIds.size() == kPerThread * 2,
                  QStringLiteral("WF-05: 双连接并发挂牌 12 块全部成功且 HISSIGNDATA.ID 无任何撞号：") +
                      errA + errB);

    int cleaned = 0;
    int left = -1;
    checks.expect(store->removeSignsForEquip(101, 0, QStringLiteral("并发甲"),
                                             QStringLiteral("当值值长"), &cleaned, &left, &error) &&
                      cleaned == kPerThread * 2 && left == 0,
                  QStringLiteral("WF-05: 批量摘除全部 12 块并发挂牌无遗留：") + error);

    store->setSignDoorbell(SignStore::SignDoorbell());
    realtime.close();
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
    SignStore store(&db);
    seedModelsAndBays(checks, &db, &store);
    checkSignStoreAndStacking(checks, &db, &store);
    checkHardInterlockCannotBeBypassed(checks, &db, &store);
    checkBayWfLockAndTicketRehearsal(checks, &db, &store);
    checkResponsibilityAndTicketSignItems(checks, &db, &store);
    checkReviewGrowModeAndFormatter(checks, &db);
    checkWf05AndSeam03Regressions(checks, &db, &store);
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
