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

#include "arp/wf/gate.h"
#include "arp/wf/integrated_checker.h"
#include "arp/wf/rule_evaluator.h"
#include "arp/wf/sign_store.h"
#include "arp/wf/state_view.h"
#include "arp/wf/ticket_builder.h"
#include "arp/wf/ticket_runner.h"
#include "arp/wf/ticket_store.h"
#include "arp/wf/wf_config.h"
#include "arp/wf/wf_convention.h"

#include "arp/db/database.h"
#include "arp/operate/config_watch.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QStringList>
#include <QTemporaryDir>
#include <QTimer>

#include <cstdio>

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
