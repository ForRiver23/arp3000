// arp_agvc_studio_check：组态工具「AGVC 控制组态」组件（arp_agvc_studio）端到端自检：
//   1. 注册分区、页面工厂与全库校验钩子，检查导航树与页面打开；
//   2. 通过 createDefaultAgvcObject + RecordPage（对象信息 / 控制参数 / 虚装置映射 / 可控机组）
//      修改 AGVCADJUSTOBJ、CFGAGVCPARAM、CFGAGVCVIRTUAL、CFGAGVCUNIT 并保存；
//   3. 核对单事务写入 SQLite + OnlineModifyLog 递增，AgvcStore::loadObjectById 读回与
//      buildObjectPackageFromStore 逐字段及规范 CRC32 完全一致；
//   4. 核对 validateAgvcConfig 拦截非法限值与 CALCID>0 虚点冲突；
//   5. 核对加密 .arpctl 策略包导出、deleteAgvcObject 删除、applyObjectPackageToStore 导入往返；
//   6. 核对运行中 AgvcRuntime 在 Studio 保存修改并发布 configStamp 后无重启无扰热重载。

#include "arp/agvc/agvc_package.h"
#include "arp/agvc/agvc_runtime.h"
#include "arp/agvc/agvc_store.h"
#include "arp/agvc/register_studio.h"
#include "arp/core/cli.h"
#include "arp/core/text.h"
#include "arp/db/database.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/studio/config_page.h"
#include "arp/studio/message_log.h"
#include "arp/studio/navigator_section.h"
#include "arp/studio/param_form.h"
#include "arp/studio/record_buffer.h"
#include "arp/studio/record_grid.h"
#include "arp/studio/record_page.h"
#include "arp/studio/schema.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_registry.h"
#include "arp/studio/studio_store.h"
#include "arp/ui/role.h"
#include "arp/ui/session.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QToolBar>
#include <QUndoStack>

#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace {

const char kProgramName[] = "arp_agvc_studio_check";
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

qint64 scalar(arp::db::Database *db, const QString &sql) {
    QList<arp::DbRow> rows;
    QString err;
    if (!db->queryRows(sql, QList<arp::DbParam>(), &rows, &err) || rows.isEmpty()
        || rows.first().isEmpty() || rows.first().first().isNull()) {
        return -1;
    }
    return rows.first().first().toInteger(-1);
}

void seedBaseStation(arp::db::Database *db) {
    QString err;
    auto run = [&](const QString &sql) {
        if (!db->exec(sql, &err)) {
            ++g_failed;
            std::fprintf(stderr, "%s: seed SQL failed: %s\n", kProgramName,
                         err.toUtf8().constData());
        }
    };
    run(QStringLiteral(
        "INSERT INTO \"SYSINFOTABLE\" (\"ID\", \"SERVERMODE\", \"CONTROLSTATE\", \"AGVCON\") "
        "VALUES (1, 0, 0, 1)"));
    run(QStringLiteral(
        "INSERT INTO \"CFGSITE\" (\"SITEID\", \"SITENAME\", \"SITETYPE\") VALUES (1, '示例电站', 1)"));
    run(QStringLiteral(
        "INSERT INTO \"CFGBAY\" (\"BAYID\", \"BAYNAME\", \"SITEID\", \"ABNORMALFLASHFLAG\") "
        "VALUES (1, '主变间隔', 1, 0)"));
    run(QStringLiteral(
        "INSERT INTO \"CFGEQUIP\" (\"EQUIPID\", \"EQUIPNAME\", \"BAYID\") VALUES (1, '1号PCS', 1)"));
    run(QStringLiteral(
        "INSERT INTO \"RTUNITINFO\" (\"UNITID\", \"UNITNAME\", \"SITEID\", \"BAYID\", "
        "\"UNITMODELID\", \"NODEALIAID\", \"COMMADDR\", \"UNITOPERPROP\", \"RETURNTYPE\") "
        "VALUES (1, 'PCS测控1', 1, 1, 1, 1, 1, 0, 0)"));

    auto addYc = [&](qint64 id, const QString &name, qint64 calcId) {
        run(QStringLiteral(
                "INSERT INTO \"RTANALOG\" ("
                "\"YCSIGNALID\", \"YCSIGNALNAME\", \"SITEID\", \"BAYID\", \"EQUIPID\", "
                "\"PROPERTY\", \"SIGNALGRADE\", \"TYPE\", \"NODEALIAID\", \"UNITID\", "
                "\"UNITMODELID\", \"POINTID\", \"ALARMAVAILBLE\", \"ALARMTOP\", "
                "\"ALARMTOPDEATH\", \"ALARMBOTTOM\", \"ALARMBOTTOMDEATH\", \"ALARMGRADE\", "
                "\"ALARMHITOP\", \"ALARMHITOPDEATH\", \"ALARMLOWBOTTOM\", "
                "\"ALARMLOWBOTTOMDEATH\", \"ALARMCHANGEVALUE\", \"PTORCT\", \"TIMESPARA\", "
                "\"ADDPARA\", \"SIGUNITNAMEID\", \"SENSITY\", \"CALCID\", \"STOREMODE\", "
                "\"LINKCTRLID\", \"SCALE\", \"SCOPE\", \"YCMAXVALUE\") "
                "VALUES (%1, '%2', 1, 1, 1, 0, 1, 1, 1, 1, 1, %1, 0, 0, 0, 0, 0, 0, "
                "0, 0, 0, 0, 0, 0, 0, 0, 0, 0, %3, 0, 0, 0, 0, 0)")
                .arg(id)
                .arg(name)
                .arg(calcId));
    };
    addYc(101, QStringLiteral("GridP"), 0);
    addYc(102, QStringLiteral("GridQ"), 0);
    addYc(103, QStringLiteral("GridV"), 0);
    addYc(104, QStringLiteral("GridF"), 0);
    addYc(111, QStringLiteral("U1P"), 0);
    addYc(112, QStringLiteral("U1Q"), 0);
    addYc(199, QStringLiteral("CalcPoint"), 9);

    auto addYx = [&](qint64 id, const QString &name) {
        run(QStringLiteral(
                "INSERT INTO \"RTDIGITAL\" ("
                "\"YXSIGNALID\", \"YXSIGNALNAME\", \"SITEID\", \"BAYID\", \"EQUIPID\", "
                "\"PROPERTY\", \"TYPE\", \"NODEALIAID\", \"UNITID\", \"UNITMODELID\", "
                "\"POINTTYPE\", \"POINTID\", \"ALARMFLAGOPEN\", \"ALARMFLAGCLOSE\", "
                "\"CALCID\", \"ALWAYSONOFF\", \"OPENALWAYSONOFF\", \"CLOSEALWAYSONOFF\") "
                "VALUES (%1, '%2', 1, 1, 1, 0, 1, 1, 1, 1, 0, %1, 0, 0, 0, 0, 0, 0)")
                .arg(id)
                .arg(name));
    };
    addYx(201, QStringLiteral("GridBreaker"));
    addYx(211, QStringLiteral("U1Online"));

    run(QStringLiteral(
        "INSERT INTO \"ARPSET\" (\"YSSIGNALID\", \"YSSIGNALNAME\", \"SITEID\", \"BAYID\", "
        "\"EQUIPID\", \"CHANNELTYPE\", \"NODEALIAID\", \"UNITLOGICID\", \"UNITID\", "
        "\"UNITMODELID\", \"CPUADR\", \"SEQINNODE\", \"POINTID\") "
        "VALUES (301, 'U1PSet', 1, 1, 1, 0, 1, 0, 1, 1, 0, 1, 1)"));
    run(QStringLiteral(
        "INSERT INTO \"ARPSET\" (\"YSSIGNALID\", \"YSSIGNALNAME\", \"SITEID\", \"BAYID\", "
        "\"EQUIPID\", \"CHANNELTYPE\", \"NODEALIAID\", \"UNITLOGICID\", \"UNITID\", "
        "\"UNITMODELID\", \"CPUADR\", \"SEQINNODE\", \"POINTID\") "
        "VALUES (302, 'U1QSet', 1, 1, 1, 0, 1, 0, 1, 1, 0, 2, 2)"));
}

}  // namespace

int main(int argc, char *argv[]) {
    arp::core::setupConsoleUtf8();
    QApplication app(argc, argv);

    arp::core::Cli cli(kProgramName, "用法：arp_agvc_studio_check <arp_db_sqlite> <01_schema.sql>");
    int exitCode = arp::core::kExitOk;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    const std::vector<std::string> &pos = cli.positional();
    if (pos.size() < 2) {
        std::fprintf(stderr, "%s: need <arp_db_sqlite> <01_schema.sql>\n", kProgramName);
        return arp::core::kExitUsage;
    }

    const QString driverPath = QString::fromStdString(pos[0]);
    const QString schemaPath = QString::fromStdString(pos[1]);

    QTemporaryDir tempDir;
    check(tempDir.isValid(), "QTemporaryDir valid");

    const QString iniPath = QDir(tempDir.path()).filePath(QStringLiteral("agvc_studio.ini"));
    {
        QFile f(iniPath);
        check(f.open(QIODevice::WriteOnly | QIODevice::Text), "create sqlite ini");
        QByteArray content;
        content += "driver=sqlite\nlibrary=" + driverPath.toUtf8() + "\nhost=\nport=0\n";
        content += "database="
                   + QDir(tempDir.path()).filePath(QStringLiteral("agvc_studio.db")).toUtf8()
                   + "\nuser=\n";
        f.write(content);
    }

    arp::db::Database db;
    QString err;
    check(db.loadFromIni(iniPath, &err) && db.open(&err)
              && db.execScript(schemaPath, nullptr, &err),
          "open sqlite and initialize schema");
    seedBaseStation(&db);

    arp::studio::StudioStore store;
    store.setOperatorName(QStringLiteral("组态自检员"));
    check(store.attach(&db, &err), "StudioStore attaches to SQLite DB");

    arp::studio::StudioRegistry registry;
    arp::agvc::registerStudio(&registry);
    check(registry.sections().size() == 1
              && registry.sections().first()->title() == QStringLiteral("AGVC 控制组态")
              && registry.canCreate(QStringLiteral("agvc.objects"))
              && registry.canCreate(QStringLiteral("agvc.object:1"))
              && registry.fullChecks().size() == 1,
          "registerStudio registers section, page factories, and full check");

    // 1. 新建缺省 AGVC 调节对象（写 AGVCADJUSTOBJ + CFGAGVCPARAM + CFGAGVCVIRTUAL）
    qint64 objId = 0;
    check(arp::agvc::createDefaultAgvcObject(&store, QStringLiteral("测试电站 AGVC"), 1, &objId,
                                             &err)
              && objId == 1,
          "createDefaultAgvcObject creates relational rows atomically");
    check(scalar(&db, QStringLiteral("SELECT COUNT(*) FROM \"AGVCADJUSTOBJ\"")) == 1
              && scalar(&db, QStringLiteral("SELECT COUNT(*) FROM \"CFGAGVCPARAM\"")) == 1
              && scalar(&db, QStringLiteral("SELECT COUNT(*) FROM \"CFGAGVCVIRTUAL\"")) == 1,
          "SQLite holds AGVCADJUSTOBJ, CFGAGVCPARAM, and CFGAGVCVIRTUAL rows");

    // 2. 通过组态页（RecordPage）编辑对象信息、控制参数、虚装置映射并新增 1 台可控机组，保存落库。
    arp::studio::MessageLog messageLog;
    arp::studio::StudioContext context(&store, &messageLog);
    arp::ui::Session session;
    session.begin(QStringLiteral("组态自检员"), arp::ui::Role::Maintenance);
    context.setSession(session, arp::studio::SessionOrigin::Local);

    std::unique_ptr<QWidget> nav(registry.sections().first()->createWidget(&context, nullptr));
    check(nav.get() != nullptr && nav->objectName() == QStringLiteral("nav.agvc"),
          "AgvcSection creates nav.agvc navigator widget");

    std::unique_ptr<arp::studio::ConfigPage> listPage(
        registry.createPage(QStringLiteral("agvc.objects"), &context, nullptr, &err));
    check(listPage.get() != nullptr, "create agvc.objects list page");

    std::unique_ptr<arp::studio::ConfigPage> objPageBase(
        registry.createPage(QStringLiteral("agvc.object:1"), &context, nullptr, &err));
    arp::studio::RecordPage *objPage = dynamic_cast<arp::studio::RecordPage *>(objPageBase.get());
    check(objPage != nullptr && objPage->forms().size() == 3 && objPage->grids().size() == 1
              && objPage->pageToolBars().size() == 2,
          "agvc.object:1 page has 3 ParamForms, 1 RecordGrid, and 2 toolbars");
    objPage->setEditable(true);

    const qint64 verBefore =
        scalar(&db, QStringLiteral("SELECT MAX(\"INDEXID\") FROM \"CFGMODIFYINDEXLOG\""));

    // 改对象信息（投入 AGC/AVC）、控制参数（并网点测点 + 限值 + 斜坡 + 死区）与新增机组
    arp::studio::RecordBuffer *objBuf = objPage->forms().at(0)->buffer();
    arp::studio::RecordBuffer *paramBuf = objPage->forms().at(1)->buffer();
    arp::studio::RecordBuffer *unitBuf = objPage->grids().at(0)->buffer();
    QUndoStack *undo = objPage->undoStack();
    auto pushCell = [&](arp::studio::RecordBuffer *buf, int line, const QString &col,
                        const QString &val) -> bool {
        const int colIdx = buf->definition() != nullptr ? buf->definition()->indexOf(col) : -1;
        if (colIdx < 0) {
            return false;
        }
        undo->push(arp::studio::RecordBuffer::makeSetCell(buf, line, colIdx, val));
        return true;
    };
    check(pushCell(objBuf, 0, QStringLiteral("AGCISON"), QStringLiteral("1"))
              && pushCell(objBuf, 0, QStringLiteral("AVCISON"), QStringLiteral("1"))
              && pushCell(paramBuf, 0, QStringLiteral("GRIDPYCID"), QStringLiteral("101"))
              && pushCell(paramBuf, 0, QStringLiteral("GRIDQYCID"), QStringLiteral("102"))
              && pushCell(paramBuf, 0, QStringLiteral("GRIDVYCID"), QStringLiteral("103"))
              && pushCell(paramBuf, 0, QStringLiteral("GRIDFREQYCID"), QStringLiteral("104"))
              && pushCell(paramBuf, 0, QStringLiteral("GRIDBREAKERYXID"), QStringLiteral("201"))
              && pushCell(paramBuf, 0, QStringLiteral("AGCDEADBANDMW"), QStringLiteral("0.45"))
              && pushCell(paramBuf, 0, QStringLiteral("AGCRAMPMWPERMIN"), QStringLiteral("85"))
              && pushCell(paramBuf, 0, QStringLiteral("AVCTARGETVOLTAGEKV"),
                          QStringLiteral("35.4")),
          "edit AGVCADJUSTOBJ and CFGAGVCPARAM via RecordPage undo commands");

    QHash<QString, QString> uDefs;
    uDefs.insert(QStringLiteral("AGVCADJUSTOBJID"), QStringLiteral("1"));
    uDefs.insert(QStringLiteral("SEQNO"), QStringLiteral("0"));
    uDefs.insert(QStringLiteral("UNITID"), QStringLiteral("1"));
    uDefs.insert(QStringLiteral("EQUIPID"), QStringLiteral("1"));
    uDefs.insert(QStringLiteral("BAYID"), QStringLiteral("1"));
    uDefs.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
    uDefs.insert(QStringLiteral("UNITNAME"), QStringLiteral("1号储能PCS"));
    uDefs.insert(QStringLiteral("UNITKIND"), QStringLiteral("2"));
    uDefs.insert(QStringLiteral("PRIORITY"), QStringLiteral("10"));
    uDefs.insert(QStringLiteral("ENABLED"), QStringLiteral("1"));
    uDefs.insert(QStringLiteral("FASTETHERNETPCS"), QStringLiteral("1"));
    uDefs.insert(QStringLiteral("PMEASYCID"), QStringLiteral("111"));
    uDefs.insert(QStringLiteral("QMEASYCID"), QStringLiteral("112"));
    uDefs.insert(QStringLiteral("ONLINEYXID"), QStringLiteral("211"));
    uDefs.insert(QStringLiteral("PSETTARGETKIND"), QStringLiteral("1"));
    uDefs.insert(QStringLiteral("PSETTARGETID"), QStringLiteral("301"));
    uDefs.insert(QStringLiteral("PSETCONTROLTYPE"), QStringLiteral("-1"));
    uDefs.insert(QStringLiteral("QSETTARGETKIND"), QStringLiteral("1"));
    uDefs.insert(QStringLiteral("QSETTARGETID"), QStringLiteral("302"));
    uDefs.insert(QStringLiteral("QSETCONTROLTYPE"), QStringLiteral("-1"));
    uDefs.insert(QStringLiteral("PRATED"), QStringLiteral("20"));
    uDefs.insert(QStringLiteral("PMIN"), QStringLiteral("-20"));
    uDefs.insert(QStringLiteral("PMAX"), QStringLiteral("20"));
    uDefs.insert(QStringLiteral("QMIN"), QStringLiteral("-10"));
    uDefs.insert(QStringLiteral("QMAX"), QStringLiteral("10"));
    uDefs.insert(QStringLiteral("SRATED"), QStringLiteral("22"));
    uDefs.insert(QStringLiteral("PDEADBAND"), QStringLiteral("0.05"));
    uDefs.insert(QStringLiteral("QDEADBAND"), QStringLiteral("0.05"));
    undo->push(arp::studio::RecordBuffer::makeInsert(unitBuf, 0, unitBuf->newRow(uDefs)));
    check(unitBuf->count() == 1 && objPage->isModified(),
          "insert CFGAGVCUNIT row via RecordPage undo command");

    check(objPage->save(&err), "RecordPage::save persists all AGVC tables atomically");
    const qint64 verAfter =
        scalar(&db, QStringLiteral("SELECT MAX(\"INDEXID\") FROM \"CFGMODIFYINDEXLOG\""));
    check(verAfter > verBefore, "RecordPage::save advances CFGMODIFYINDEXLOG for hot-reload");

    // 3. AgvcStore（运行期服务加载器）与 buildObjectPackageFromStore 逐字段 + 规范 CRC32 完全一致
    arp::agvc::ObjectPackage fromStore;
    arp::agvc::ObjectPackage fromDb;
    check(arp::agvc::buildObjectPackageFromStore(&store, 1, &fromStore, &err)
              && arp::agvc::AgvcStore::loadObjectById(&db, 1, &fromDb, &err)
              && fromStore.crc32 == fromDb.crc32 && fromStore.sha256 == fromDb.sha256
              && std::fabs(fromDb.agc.deadbandMw - 0.45) < 1e-6
              && std::fabs(fromDb.agc.rampMwPerMin - 85.0) < 1e-6
              && std::fabs(fromDb.avc.targetVoltageKv - 35.4) < 1e-6
              && fromDb.units.size() == 1 && fromDb.units.at(0).name == QStringLiteral("1号储能PCS"),
          "AgvcStore::loadObjectById matches Studio-edited config and canonical CRC32");

    // 4. 校验器测试：合法配置 0 问题；篡改限值与 CALCID>0 虚点被精准拦截
    check(arp::agvc::validateAgvcConfig(&store).isEmpty(),
          "validateAgvcConfig reports 0 issues on valid config");
    {
        const int pRow =
            store.findRow(QStringLiteral("CFGAGVCPARAM"), QStringLiteral("AGVCADJUSTOBJID"),
                          QStringLiteral("1"));
        const int vRow =
            store.findRow(QStringLiteral("CFGAGVCVIRTUAL"), QStringLiteral("AGVCADJUSTOBJID"),
                          QStringLiteral("1"));
        QHash<QString, QString> badP;
        badP.insert(QStringLiteral("AGCPMINSTATIONMW"), QStringLiteral("500"));
        QHash<QString, QString> badV;
        badV.insert(QStringLiteral("ACTIVEPTARGETYCID"), QStringLiteral("199"));
        check(store.updateCells(QStringLiteral("CFGAGVCPARAM"), pRow, badP, &err)
                  && store.updateCells(QStringLiteral("CFGAGVCVIRTUAL"), vRow, badV, &err),
              "inject invalid station pMin and CALCID>0 virtual output");
        const QVector<arp::studio::ValidationIssue> badIssues =
            arp::agvc::validateAgvcConfig(&store);
        check(badIssues.size() >= 2,
              "validateAgvcConfig catches both pMin>pMax and CALCID>0 virtual output");
        badP.insert(QStringLiteral("AGCPMINSTATIONMW"), QStringLiteral("0"));
        badV.insert(QStringLiteral("ACTIVEPTARGETYCID"), QStringLiteral("0"));
        check(store.updateCells(QStringLiteral("CFGAGVCPARAM"), pRow, badP, &err)
                  && store.updateCells(QStringLiteral("CFGAGVCVIRTUAL"), vRow, badV, &err),
              "restore valid CFGAGVCPARAM and CFGAGVCVIRTUAL values");
    }

    // 5. 运行中 AgvcRuntime 热重载联动：Studio 修改 AGCRAMPMWPERMIN 并保存 -> configStamp 触发无重启热重载
    {
        arp::rtdb::RtdbMng &rtdb = arp::rtdb::RtdbMng::instance();
        arp::rtdb::Capacity cap;
        cap.analogPoints = 64;
        cap.digitalPoints = 64;
        cap.autoSetpointSlots = 32;
        cap.virtualDownQueue = 32;
        check(rtdb.open(cap) == arp::rtdb::kOk, "open in-proc RtdbMng for studio hot-reload check");

        arp::agvc::AgvcRuntime runtime;
        arp::agvc::AgvcRuntimeConfig rcfg;
        rcfg.externalRtdb = &rtdb;
        rcfg.externalDb = &db;
        rcfg.requireFrontBeat = false;
        check(runtime.start(rcfg, &err) && runtime.findEngine(1) != nullptr
                  && std::fabs(runtime.findEngine(1)->package().agc.rampMwPerMin - 85.0) < 1e-6,
              "AgvcRuntime boots directly from Studio-authored relational config");

        // Studio 侧在线将斜坡速率改为 42 MW/min 并保存，随后推送 configStamp
        const int pRow =
            store.findRow(QStringLiteral("CFGAGVCPARAM"), QStringLiteral("AGVCADJUSTOBJID"),
                          QStringLiteral("1"));
        QHash<QString, QString> edit;
        edit.insert(QStringLiteral("AGCRAMPMWPERMIN"), QStringLiteral("42"));
        check(store.updateCells(QStringLiteral("CFGAGVCPARAM"), pRow, edit, &err),
              "StudioStore updates AGCRAMPMWPERMIN to 42");
        const qint64 nextVer =
            scalar(&db, QStringLiteral("SELECT MAX(\"INDEXID\") FROM \"CFGMODIFYINDEXLOG\""));
        rtdb.publishConfigVersion(nextVer);
        runtime.tick(1700000100000LL, 1000LL);
        check(runtime.stats().configReloads == 1 && runtime.findEngine(1) != nullptr
                  && std::fabs(runtime.findEngine(1)->package().agc.rampMwPerMin - 42.0) < 1e-6,
              "running AgvcRuntime hot-reloads Studio edit without restart");
        runtime.stop();
        rtdb.close();
    }

    // 6. .arpctl 加密策略包导出 -> 删除对象 -> 重新导入往返一致
    {
        arp::agvc::ObjectPackage exported;
        check(arp::agvc::buildObjectPackageFromStore(&store, 1, &exported, &err),
              "build package before export");
        const QString pkgFile = QDir(tempDir.path()).filePath(QStringLiteral("studio_obj1.arpctl"));
        check(arp::agvc::AgvcPackageCodec::savePackageFile(pkgFile, exported, &err),
              "save encrypted .arpctl from Studio config");
        check(arp::agvc::deleteAgvcObject(&store, 1, &err)
                  && scalar(&db, QStringLiteral("SELECT COUNT(*) FROM \"AGVCADJUSTOBJ\"")) == 0
                  && scalar(&db, QStringLiteral("SELECT COUNT(*) FROM \"CFGAGVCPARAM\"")) == 0
                  && scalar(&db, QStringLiteral("SELECT COUNT(*) FROM \"CFGAGVCUNIT\"")) == 0,
              "deleteAgvcObject removes object and all relational children atomically");

        arp::agvc::ObjectPackage reimported;
        check(arp::agvc::AgvcPackageCodec::loadPackageFile(pkgFile, &reimported, &err)
                  && arp::agvc::applyObjectPackageToStore(&store, reimported, &err),
              "re-import .arpctl into StudioStore");

        arp::agvc::ObjectPackage reloaded;
        check(arp::agvc::AgvcStore::loadObjectById(&db, 1, &reloaded, &err)
                  && reloaded.crc32 == exported.crc32 && reloaded.units.size() == 1,
              "re-imported relational config matches exported package CRC32");
    }

    std::printf("%s: passed=%d failed=%d\n", kProgramName, g_passed, g_failed);
    return g_failed == 0 ? arp::core::kExitOk : arp::core::kExitFailure;
}
