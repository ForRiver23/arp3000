/*
 * arp_mysql_flow_check：核心业务主流程在真实数据库上的端到端核对（ctest mysql_flow）。
 *
 * 用法：arp_mysql_flow_check <arp_db_sqlite 路径> <arp_db_mysql 路径>
 *                            <sqlite/01_schema.sql> <mysql/01_schema.sql>
 *       arp_mysql_flow_check --help | --version
 *
 * 在临时 SQLite 库上总是完整跑一遍；设了 ARP_MYSQL_HOST 时（CI 的 MySQL 8.0 服务），
 * 再建一个隔离的临时 MySQL 库（ARP_FLOW_<pid>_<rand>），套用 mysql/01_schema.sql，
 * 把同样的五条流程完整跑一遍，结束时无论成败都删掉临时库。
 *
 * 五条流程：
 *   1. 组态保存（StudioStore 增/改/重读/批量回滚 + OnlineModifyLog + ConfigLoader）；
 *   2. 画面保存（PictureRepository 新建/保存 QTCONTENT 与 SYMBOLGRPPOLICYINFO/读回/改名）；
 *   3. 数据导入（dbmaint_archive 单表 CSV 导入五张点表 + studio importUnitModel 导入 61850 ICD，校验 ICDFILE BLOB 与版本记录）；
 *   4. SCADA 事件入库（ScadaEventStore 写入 HTCOSLOG/HTSOELOG/HTBREAKLIMITLOG/HTOPERATIONLOG、
 *      变位确认与 HTLOCALID 推进，核对 DATETIME 与 DECIMAL(38,10) 读回）；
 *   5. 报表（RelationalBackend 写/读/流式读 HTDAYSTORE_DATA、ReportRepository 保存/更新、
 *      ReportRunEngine 运行计算、ReportArchive 归档与读回 WEBREPORT）。
 */

#include "arp/canvas/canvas_document.h"
#include "arp/canvas/picture_repository.h"
#include "arp/canvas/picture_store.h"
#include "arp/config/config_loader.h"
#include "arp/db/database.h"
#include "arp/db/sql_dialect.h"
#include "arp/dbmaint/package_service.h"
#include "arp/hisstore/curve_codec.h"
#include "arp/hisstore/history_backend.h"
#include "arp/hisstore/relational_backend.h"
#include "arp/hisstore/store_units.h"
#include "arp/report/report_archive.h"
#include "arp/report/report_constants.h"
#include "arp/report/report_document.h"
#include "arp/report/report_period.h"
#include "arp/report/report_repository.h"
#include "arp/report/report_run_engine.h"
#include "arp/scada/records.h"
#include "arp/studio/message_log.h"
#include "arp/studio/schema.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_store.h"
#include "arp/symbols/symbol_kind.h"
#include "database_pages.h"
#include "scada_event_store.h"

#include <QApplication>
#include <QByteArray>
#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QList>
#include <QRandomGenerator>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTime>

#include <cstdio>

namespace {

const char kProgram[] = "arp_mysql_flow_check";
const char kVersionText[] = "arp_mysql_flow_check 1.0";

int g_passed = 0;
int g_failed = 0;

void expect(bool ok, const QString &what) {
    if (ok) {
        ++g_passed;
        return;
    }
    ++g_failed;
    std::fprintf(stderr, "%s: 失败：%s\n", kProgram, what.toUtf8().constData());
}

void expectStep(bool ok, const QString &what, const QString &error) {
    expect(ok, ok || error.isEmpty() ? what : what + QStringLiteral("：") + error);
}

qint64 queryInt(arp::db::Database *db, const QString &sql,
                const QList<arp::DbParam> &params = QList<arp::DbParam>()) {
    QList<arp::DbRow> rows;
    QString error;
    if (!db->queryRows(sql, params, &rows, &error) || rows.isEmpty() || rows.first().isEmpty()) {
        expect(false, QStringLiteral("查询整数失败：%1 (%2)").arg(sql, error));
        return -1;
    }
    return rows.first().first().toInteger(-1);
}

QString queryText(arp::db::Database *db, const QString &sql,
                  const QList<arp::DbParam> &params = QList<arp::DbParam>()) {
    QList<arp::DbRow> rows;
    QString error;
    if (!db->queryRows(sql, params, &rows, &error) || rows.isEmpty() || rows.first().isEmpty()) {
        expect(false, QStringLiteral("查询文本失败：%1 (%2)").arg(sql, error));
        return QString();
    }
    return rows.first().first().isNull() ? QStringLiteral("<NULL>") : rows.first().first().text();
}

/* 切分脚本（忽略行首 -- 注释、尊重单引号）；MySQL 场景过滤 CREATE DATABASE / USE。 */
bool splitSqlStatements(const QString &path, bool skipMysqlDbSwitch, QStringList *out,
                        QString *error) {
    out->clear();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("无法读取建表脚本：%1").arg(path);
        return false;
    }
    const QString text = QString::fromUtf8(file.readAll());
    QString current;
    bool inQuote = false;
    bool lineHead = true;
    const int size = text.size();
    for (int i = 0; i < size; ++i) {
        const QChar c = text.at(i);
        if (!inQuote && lineHead && c == QLatin1Char('-') && i + 1 < size
            && text.at(i + 1) == QLatin1Char('-')) {
            while (i + 1 < size && text.at(i + 1) != QLatin1Char('\n')) {
                ++i;
            }
            continue;
        }
        if (c == QLatin1Char('\n')) {
            current += inQuote ? c : QLatin1Char(' ');
            lineHead = true;
            continue;
        }
        if (c == QLatin1Char('\'')) {
            if (inQuote && i + 1 < size && text.at(i + 1) == QLatin1Char('\'')) {
                current += QLatin1String("''");
                ++i;
                lineHead = false;
                continue;
            }
            inQuote = !inQuote;
        } else if (!inQuote && c == QLatin1Char(';')) {
            const QString stmt = current.trimmed();
            if (!stmt.isEmpty()) {
                const QString upper = stmt.left(32).toUpper();
                const bool skipped = skipMysqlDbSwitch
                                     && (upper.startsWith(QLatin1String("CREATE DATABASE "))
                                         || upper.startsWith(QLatin1String("USE ")));
                if (!skipped) {
                    out->append(stmt);
                }
            }
            current.clear();
            lineHead = true;
            continue;
        }
        if (!c.isSpace()) {
            lineHead = false;
        }
        current += c;
    }
    if (inQuote || !current.trimmed().isEmpty()) {
        *error = QStringLiteral("建表脚本格式不完整：%1").arg(path);
        return false;
    }
    return true;
}

/* 在已连好的库上套用建表脚本；MySQL 跳过 CREATE DATABASE / USE，让表建在隔离的临时库里。 */
bool applySchemaScript(arp::db::Database *db, const QString &path, bool skipMysqlDbSwitch,
                       QString *error) {
    if (!skipMysqlDbSwitch) {
        int count = 0;
        return db->execScript(path, &count, error);
    }
    QStringList statements;
    if (!splitSqlStatements(path, true, &statements, error)) {
        return false;
    }
    for (int i = 0; i < statements.size(); ++i) {
        if (!db->exec(statements.at(i), error)) {
            *error = QStringLiteral("执行第 %1 条建表语句失败：%2").arg(i + 1).arg(*error);
            return false;
        }
    }
    return true;
}

/* 流程 1：组态保存（StudioStore 增/改/删/重读/批量回滚 + OnlineModifyLog + ConfigLoader）。 */
void checkStudioFlow(arp::db::Database *db, const QString &label) {
    QString error;
    arp::studio::StudioStore store;
    expect(store.attach(db, &error), label + QStringLiteral(" [组态] 附着数据库：") + error);
    store.setOperatorName(QStringLiteral("合成维护"));

    const QString siteTable = QStringLiteral("CFGSITE");
    arp::studio::RecordRow site = store.blankRow(siteTable);
    site[store.columnIndex(siteTable, QStringLiteral("SITEID"))] = QStringLiteral("1");
    site[store.columnIndex(siteTable, QStringLiteral("SITENAME"))] = QStringLiteral("测试站一");
    site[store.columnIndex(siteTable, QStringLiteral("SITETYPE"))] = QStringLiteral("0");
    expect(store.insertRow(siteTable, site, &error),
           label + QStringLiteral(" [组态] 插入厂站：") + error);

    const QString bayTable = QStringLiteral("CFGBAY");
    arp::studio::RecordRow bay = store.blankRow(bayTable);
    bay[store.columnIndex(bayTable, QStringLiteral("BAYID"))] = QStringLiteral("1");
    bay[store.columnIndex(bayTable, QStringLiteral("SITEID"))] = QStringLiteral("1");
    bay[store.columnIndex(bayTable, QStringLiteral("BAYNAME"))] = QStringLiteral("测试间隔一");
    expect(store.insertRow(bayTable, bay, &error),
           label + QStringLiteral(" [组态] 插入间隔：") + error);

    const QString equipTable = QStringLiteral("CFGEQUIP");
    arp::studio::RecordRow equip = store.blankRow(equipTable);
    equip[store.columnIndex(equipTable, QStringLiteral("EQUIPID"))] = QStringLiteral("1");
    equip[store.columnIndex(equipTable, QStringLiteral("BAYID"))] = QStringLiteral("1");
    equip[store.columnIndex(equipTable, QStringLiteral("EQUIPNAME"))] = QStringLiteral("测试开关一");
    expect(store.insertRow(equipTable, equip, &error),
           label + QStringLiteral(" [组态] 插入设备：") + error);

    const QString unitTable = QStringLiteral("RTUNITINFO");
    arp::studio::RecordRow unit = store.blankRow(unitTable);
    unit[store.columnIndex(unitTable, QStringLiteral("UNITID"))] = QStringLiteral("1");
    unit[store.columnIndex(unitTable, QStringLiteral("SITEID"))] = QStringLiteral("1");
    unit[store.columnIndex(unitTable, QStringLiteral("BAYID"))] = QStringLiteral("1");
    unit[store.columnIndex(unitTable, QStringLiteral("UNITNAME"))] = QStringLiteral("测试装置一");
    expect(store.insertRow(unitTable, unit, &error),
           label + QStringLiteral(" [组态] 插入装置：") + error);

    // 重新从库装载，核对 DECIMAL(38,10) 归一、suggestId，再在重读后的行上做 UPDATE。
    arp::studio::StudioStore reopened;
    expect(reopened.attach(db, &error), label + QStringLiteral(" [组态] 重读库：") + error);
    expect(reopened.rowCount(siteTable) == 1
               && reopened.cell(siteTable, 0, QStringLiteral("SITEID")) == QLatin1String("1")
               && reopened.suggestId(siteTable) == QLatin1String("2"),
           label + QStringLiteral(" [组态] 重读主键归一与递增编号（实际 SITEID=%1, next=%2）")
                       .arg(reopened.cell(siteTable, 0, QStringLiteral("SITEID")),
                            reopened.suggestId(siteTable)));

    reopened.setOperatorName(QStringLiteral("合成维护"));
    QHash<QString, QString> patch;
    patch.insert(QStringLiteral("SITENAME"), QStringLiteral("测试站一改"));
    expect(reopened.updateCells(siteTable, 0, patch, &error),
           label + QStringLiteral(" [组态] 重读后更新厂站：") + error);
    expect(queryText(db, QStringLiteral("SELECT \"SITENAME\" FROM \"CFGSITE\" WHERE \"SITEID\" = 1"))
               == QStringLiteral("测试站一改"),
           label + QStringLiteral(" [组态] 更新后的厂站名落库"));

    // 批量事务失败回滚：第二行撞主键，第一行应一起回滚。
    arp::studio::RecordRow site2 = reopened.blankRow(siteTable);
    site2[reopened.columnIndex(siteTable, QStringLiteral("SITEID"))] = QStringLiteral("2");
    site2[reopened.columnIndex(siteTable, QStringLiteral("SITENAME"))] = QStringLiteral("回滚站");
    site2[reopened.columnIndex(siteTable, QStringLiteral("SITETYPE"))] = QStringLiteral("0");
    reopened.beginBatch();
    const bool firstOk = reopened.insertRow(siteTable, site2, &error);
    const bool secondOk = reopened.insertRow(siteTable, site, &error);
    QString batchErr;
    const bool committed = reopened.endBatch(&batchErr);
    expect(firstOk && !secondOk && !committed
               && queryInt(db, QStringLiteral("SELECT COUNT(*) FROM \"CFGSITE\"")) == 1,
           label + QStringLiteral(" [组态] 失败批次整批回滚"));

    expect(queryInt(db, QStringLiteral("SELECT COUNT(*) FROM \"CFGMODIFYINDEXLOG\"")) == 5
               && queryInt(db, QStringLiteral("SELECT COUNT(*) FROM \"RTMODIFYONLINE\"")) == 5,
           label + QStringLiteral(" [组态] 在线修改版本与明细已记账"));

    // ConfigLoader 读回全部配置表，核对 DECIMAL(38,10) 整数列解析。
    arp::config::ConfigLoader loader;
    arp::config::ConfigSnapshot snapshot;
    error.clear();
    const bool loaded = loader.load(*db, &snapshot, &error);
    expectStep(loaded, label + QStringLiteral(" [组态] ConfigLoader 整库装载"), error);
    expect(snapshot.sites.size() == 1 && snapshot.sites.first().row.SITEID == 1
               && snapshot.units.size() == 1 && snapshot.units.first().row.UNITID == 1,
           label + QStringLiteral(" [组态] ConfigLoader 读回厂站与装置"));
}

/* 流程 2：画面保存（PictureRepository 新建/保存 QTCONTENT 与策略行/清单/读回/改名）。 */
void checkPictureFlow(arp::db::Database *db, const QString &label) {
    QString error;
    arp::studio::StudioStore store;
    arp::studio::MessageLog log;
    expect(store.attach(db, &error), label + QStringLiteral(" [画面] 附着配置库：") + error);
    arp::studio::StudioContext context(&store, &log);
    arp::ui::Session session;
    session.begin(QStringLiteral("合成维护"), arp::ui::Role::Maintenance);
    context.setSession(session, arp::studio::SessionOrigin::Local);

    arp::canvas::PictureRepository *repo = arp::canvas::PictureRepository::of(&context);
    qint64 picId = 0;
    expect(repo->create(QStringLiteral("测试主接线图"), 1, &picId, &error) && picId == 1,
           label + QStringLiteral(" [画面] 新建画面：") + error);

    arp::canvas::CanvasDocument doc;
    expect(repo->load(picId, &doc, &error), label + QStringLiteral(" [画面] 载入新建画面：") + error);

    arp::canvas::CanvasElement breaker;
    breaker.id = QStringLiteral("el_breaker_1");
    breaker.graId = arp::symbols::SymbolKindBreaker;
    breaker.label = QStringLiteral("101 断路器");
    breaker.x = 120.0;
    breaker.y = 80.0;
    breaker.width = 24.0;
    breaker.height = 48.0;
    breaker.decision.policyRowId = repo->nextPolicyRowId(doc.sceneData());
    breaker.decision.GRPID = 1;
    breaker.decision.POLID = breaker.decision.policyRowId;
    breaker.decision.remark = QStringLiteral("v2;0:open;1:close");
    doc.sceneData().elements().append(breaker);

    expect(repo->save(&doc, &error), label + QStringLiteral(" [画面] 保存画面与策略：") + error);

    QList<arp::canvas::PictureEntry> entries;
    expect(arp::canvas::listPictures(*db, &entries, &error) && entries.size() == 1
               && entries.first().picId == picId && entries.first().siteId == 1
               && entries.first().hasContent,
           label + QStringLiteral(" [画面] 清单读回 PICID/SITEID/QTCONTENT：") + error);

    arp::canvas::CanvasDocument reloaded;
    expect(arp::canvas::loadPicture(*db, picId, &reloaded, nullptr, &error)
               && reloaded.sceneData().elements().size() == 1
               && reloaded.sceneData().elements().first().label == QStringLiteral("101 断路器"),
           label + QStringLiteral(" [画面] 从库读回 QTCONTENT 图元：") + error);

    expect(queryInt(db, QStringLiteral("SELECT COUNT(*) FROM \"SYMBOLGRPPOLICYINFO\" WHERE \"ID\" = %1")
                            .arg(breaker.decision.policyRowId))
               == 1,
           label + QStringLiteral(" [画面] 策略行写进 SYMBOLGRPPOLICYINFO"));

    expect(repo->rename(picId, QStringLiteral("测试主接线图二"), &error),
           label + QStringLiteral(" [画面] 画面改名：") + error);
    expect(arp::canvas::listPictures(*db, &entries, &error) && entries.size() == 1
               && entries.first().name == QStringLiteral("测试主接线图二"),
           label + QStringLiteral(" [画面] 改名后清单一致"));
}

/* 流程 3：数据导入（dbmaint_archive 单表 CSV 导入五张点表 + studio importUnitModel 导入 61850 ICD）。 */
void checkImportFlow(arp::db::Database *db, const QString &dirPath, const QString &label) {
    QString error;
    struct CsvCase {
        const char *table;
        const char *fileName;
        const char *content;
    };
    const CsvCase kCsvCases[] = {
        {"RTANALOG", "flow_rtanalog.csv",
         "YCSIGNALID,YCSIGNALNAME,SITEID,BAYID,EQUIPID,PROPERTY,SIGNALGRADE,TYPE,NODEALIAID,"
         "UNITID,UNITMODELID,POINTID,ALARMAVAILBLE,ALARMTOP,ALARMTOPDEATH,ALARMBOTTOM,"
         "ALARMBOTTOMDEATH,ALARMGRADE,ALARMHITOP,ALARMHITOPDEATH,ALARMLOWBOTTOM,"
         "ALARMLOWBOTTOMDEATH,ALARMCHANGEVALUE,PTORCT,TIMESPARA,ADDPARA,SIGUNITNAMEID,SENSITY,"
         "CALCID,STOREMODE,LINKCTRLID,SCALE,SCOPE,YCMAXVALUE,UNITLOGICID,FUN,INF,CPUADR,"
         "LINKYSID\n"
         "90001,测试电流,1,1,1,0,0,0,1,1,1,1,1,600,0,0,0,1,800,0,0,0,0,1,1,0,0,0,0,1,0,1,1000,"
         "1000,0,0,0,0,0\n"},
        {"RTDIGITAL", "flow_rtdigital.csv",
         "YXSIGNALID,YXSIGNALNAME,SITEID,BAYID,EQUIPID,PROPERTY,TYPE,NODEALIAID,UNITID,"
         "UNITMODELID,POINTTYPE,POINTID,ALARMFLAGOPEN,ALARMFLAGCLOSE,CALCID,ALWAYSONOFF,"
         "OPENALWAYSONOFF,CLOSEALWAYSONOFF,SPECCOMPSIGID,UNITLOGICID,FUN,INF,CLOSEFUN,CLOSEINF,"
         "OPENFUN,OPENINF,CPUADR,CLOSECPUADR,OPENCPUADR\n"
         "90101,测试位置,1,1,1,0,0,1,1,1,0,1,1,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0\n"},
        {"RTCONTROL", "flow_rtcontrol.csv",
         "CTRLSIGNALID,CTRLSIGNALNAME,SITEID,BAYID,EQUIPID,NODEALIAID,UNITID,UNITMODELID,"
         "CLOSEPOINTID,TRIPPOINTID,STOPPOINTID,CONTROLTYPE,CONDITIONEXPID,CLOSESEQINNODE,"
         "TRIPSEQINNODE,NEEDCHECKSTATE,NEEDWFCHECK,YKALLOWSTOP,CHANNELTYPE,UNITLOGICID,CLOSEFUN,"
         "CLOSEINF,TRIPFUN,TRIPINF,STOPFUN,STOPINF,CLOSECPUADR,TRIPCPUADR,STOPCPUADR,CLOSERULEID,"
         "TRIPRULEID\n"
         "90201,测试遥控,1,1,1,1,1,1,1,2,0,0,0,0,0,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0\n"},
        {"RTPOWER", "flow_rtpower.csv",
         "YMSIGNALID,YMSIGNALNAME,SITEID,BAYID,EQUIPID,NODEALIAID,UNITID,UNITMODELID,POINTID,"
         "PROPERTY,TYPE,INITVALUE,MAXVALUE,PTORCT,TIMESPARA,ADDPARA,SIGUNITNAMEID,SENSITY,"
         "STOREMODE,SCALE,UNITLOGICID\n"
         "90301,测试电度,1,1,1,1,1,1,1,0,0,0,99999999,1,1,0,0,0,1,1,0\n"},
        {"ARPSET", "flow_arpset.csv",
         "YSSIGNALID,YSSIGNALNAME,SITEID,BAYID,EQUIPID,NODEALIAID,UNITID,UNITMODELID,POINTID,"
         "CHANNELTYPE,UNITLOGICID,CPUADR,SEQINNODE\n"
         "90401,测试设点,1,1,1,1,1,1,1,0,0,0,0\n"},
    };
    const int kCsvCount = static_cast<int>(sizeof(kCsvCases) / sizeof(kCsvCases[0]));
    for (int i = 0; i < kCsvCount; ++i) {
        const QString table = QString::fromLatin1(kCsvCases[i].table);
        const QString csvPath = QDir(dirPath).filePath(QString::fromLatin1(kCsvCases[i].fileName));
        QFile f(csvPath);
        expect(f.open(QIODevice::WriteOnly | QIODevice::Truncate)
                   && f.write(kCsvCases[i].content) > 0,
               label + QStringLiteral(" [导入] 创建临时 CSV %1").arg(table));
        f.close();

        arp::dbmaint::ArchiveSummary summary;
        error.clear();
        const bool imported = arp::dbmaint::importTableCsv(
            db, table, csvPath, arp::dbmaint::ConflictPolicy::Stop, nullptr, &summary, &error);
        expectStep(imported && summary.inserted == 1,
                   label + QStringLiteral(" [导入] 写入点表 %1").arg(table), error);
    }
    expect(queryInt(db, QStringLiteral("SELECT COUNT(*) FROM \"RTANALOG\"")) == 1
               && queryInt(db, QStringLiteral("SELECT COUNT(*) FROM \"RTDIGITAL\"")) == 1
               && queryInt(db, QStringLiteral("SELECT COUNT(*) FROM \"RTCONTROL\"")) == 1
               && queryInt(db, QStringLiteral("SELECT COUNT(*) FROM \"RTPOWER\"")) == 1
               && queryInt(db, QStringLiteral("SELECT COUNT(*) FROM \"ARPSET\"")) == 1,
           label + QStringLiteral(" [导入] 五张点表各落 1 行"));

    // 导入后 ConfigLoader 再装一次，核对导入行能被运行配置正常装载。
    arp::config::ConfigLoader loader;
    arp::config::ConfigSnapshot snapshot;
    error.clear();
    const bool loadedCfg = loader.load(*db, &snapshot, &error);
    expectStep(loadedCfg && snapshot.analogs.size() == 1
                   && snapshot.analogs.first().row.YCSIGNALID == 90001
                   && snapshot.digitals.size() == 1
                   && snapshot.controls.size() == 1
                   && snapshot.powers.size() == 1,
               label + QStringLiteral(" [导入] 导入点表可被 ConfigLoader 装入"), error);

    // 经组态工具真实 ICD 导入入口导入两份 61850 模板，核对 61850 表、ICDFILE BLOB 与版本记账。
    const QByteArray icdBytes1(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<SCL xmlns=\"http://www.iec.ch/61850/2003/SCL\">\n"
        "  <IED name=\"PRS7\" type=\"FLOW_ICD_MODEL_1\" manufacturer=\"合成厂家\" desc=\"合成保护装置一\">\n"
        "    <AccessPoint name=\"S1\"><Server>\n"
        "      <LDevice inst=\"PROT\" desc=\"保护\">\n"
        "        <LN0 lnClass=\"LLN0\" inst=\"\" lnType=\"T_LLN0\">\n"
        "          <DataSet name=\"dsTrip\">\n"
        "            <FCDA ldInst=\"PROT\" lnClass=\"PTOC\" lnInst=\"1\" doName=\"Op\" fc=\"ST\"/>\n"
        "          </DataSet>\n"
        "          <ReportControl name=\"brcbTrip\" datSet=\"dsTrip\" buffered=\"true\"/>\n"
        "          <SettingControl numOfSGs=\"4\" actSG=\"1\"/>\n"
        "        </LN0>\n"
        "        <LN prefix=\"I\" lnClass=\"PTOC\" inst=\"1\" lnType=\"T_PTOC\">\n"
        "          <DOI name=\"Op\"><DAI name=\"dU\"><Val>过流一段动作</Val></DAI></DOI>\n"
        "        </LN>\n"
        "      </LDevice>\n"
        "    </Server></AccessPoint>\n"
        "  </IED>\n"
        "  <DataTypeTemplates>\n"
        "    <LNodeType id=\"T_LLN0\" lnClass=\"LLN0\"/>\n"
        "    <LNodeType id=\"T_PTOC\" lnClass=\"PTOC\"><DO name=\"Op\" type=\"D_ACT\"/></LNodeType>\n"
        "    <DOType id=\"D_ACT\" cdc=\"ACT\"><DA name=\"general\" fc=\"ST\" bType=\"BOOLEAN\"/></DOType>\n"
        "  </DataTypeTemplates>\n"
        "</SCL>\n");
    const QByteArray icdBytes2 =
        QByteArray(icdBytes1).replace("FLOW_ICD_MODEL_1", "FLOW_ICD_MODEL_2").replace("PRS7", "PRS8");

    const QString icdPath1 = QDir(dirPath).filePath(QStringLiteral("flow_device_1.icd"));
    const QString icdPath2 = QDir(dirPath).filePath(QStringLiteral("flow_device_2.icd"));
    {
        QFile f1(icdPath1);
        expect(f1.open(QIODevice::WriteOnly | QIODevice::Truncate) && f1.write(icdBytes1) > 0,
               label + QStringLiteral(" [导入] 创建临时 ICD 一"));
        f1.close();
        QFile f2(icdPath2);
        expect(f2.open(QIODevice::WriteOnly | QIODevice::Truncate) && f2.write(icdBytes2) > 0,
               label + QStringLiteral(" [导入] 创建临时 ICD 二"));
        f2.close();
    }

    arp::studio::StudioStore store;
    arp::studio::MessageLog log;
    error.clear();
    expectStep(store.attach(db, &error), label + QStringLiteral(" [导入] StudioStore 附着数据库"), error);
    store.setOperatorName(QStringLiteral("合成维护"));
    arp::studio::StudioContext context(&store, &log);
    arp::ui::Session session;
    session.begin(QStringLiteral("合成维护"), arp::ui::Role::Maintenance);
    context.setSession(session, arp::studio::SessionOrigin::Local);

    const qint64 versionsBefore =
        queryInt(db, QStringLiteral("SELECT COUNT(*) FROM \"CFGMODIFYINDEXLOG\""));
    QString modelId1;
    error.clear();
    expectStep(arp::studio::importUnitModel(&context, icdPath1, &modelId1, &error)
                   && modelId1 == QLatin1String("1"),
               label + QStringLiteral(" [导入] 导入第一份 ICD 模板"), error);
    QString dupErr;
    expect(!arp::studio::importUnitModel(&context, icdPath1, nullptr, &dupErr),
           label + QStringLiteral(" [导入] 同名 ICD 模板重复导入被拒"));
    QString modelId2;
    error.clear();
    expectStep(arp::studio::importUnitModel(&context, icdPath2, &modelId2, &error)
                   && modelId2 == QLatin1String("2"),
               label + QStringLiteral(" [导入] 导入第二份 ICD 模板（主键递增）"), error);

    expect(queryInt(db, QStringLiteral("SELECT COUNT(*) FROM \"CFGUNITMODEL\"")) == 2
               && queryInt(db, QStringLiteral("SELECT COUNT(*) FROM \"LDTABLE61850\"")) == 2
               && queryInt(db, QStringLiteral("SELECT COUNT(*) FROM \"RCBTABLE61850\"")) == 2
               && queryInt(db, QStringLiteral("SELECT COUNT(*) FROM \"SGCBTABLE61850\"")) == 2,
           label + QStringLiteral(" [导入] 两份 ICD 模板与 61850 表均落库"));
    expect(queryInt(db, QStringLiteral("SELECT COUNT(*) FROM \"CFGMODIFYINDEXLOG\""))
               == versionsBefore + 2,
           label + QStringLiteral(" [导入] 每次 ICD 导入记一个在线修改版本"));

    QByteArray loadedIcd;
    error.clear();
    expectStep(store.loadModelIcd(modelId1, &loadedIcd, &error) && loadedIcd == icdBytes1,
               label + QStringLiteral(" [导入] ICDFILE BLOB 原样读回"), error);
}

/* 流程 4：SCADA 事件入库（COS/SOE/越限开与恢复/遥控操作/确认/HTLOCALID 推进）。 */
void checkScadaEventFlow(arp::db::Database *db, const QString &label) {
    QString error;
    expect(db->exec(QStringLiteral("INSERT INTO \"HTLOCALID\" (\"FAULTCURVEID\", \"VQCID\", "
                                   "\"COSID\", \"SOEID\", \"OVERLIMITID\", \"OPERATIONID\") "
                                   "VALUES (0, 0, 0, 0, 0, 0)"),
                    &error),
           label + QStringLiteral(" [SCADA] 初始化 HTLOCALID：") + error);

    // 选一个毫秒 >= 500 的时刻（650 ms），验证 MySQL DATETIME(0) 不向下一秒进位。
    const QDateTime baseSec(QDate(2026, 1, 11), QTime(8, 30, 10));
    const qint64 cosMs = baseSec.toMSecsSinceEpoch() + 650;
    const qint64 soeMs = baseSec.addSecs(1).toMSecsSinceEpoch() + 750;
    const qint64 limitStartMs = baseSec.addSecs(2).toMSecsSinceEpoch();
    const qint64 limitEndMs = baseSec.addSecs(62).toMSecsSinceEpoch();
    const qint64 operMs = baseSec.addSecs(5).toMSecsSinceEpoch();

    arp::scada::ScadaEventStore store;

    arp::scada::HtCosLog cos;
    cos.LOCALID = 1;
    cos.REMOTEID = 0;
    cos.YXID = 90101;
    cos.YXNAME = QStringLiteral("测试位置");
    cos.OLDVALUE = 0;
    cos.NEWVALUE = 1;
    cos.STARTTIME = cosMs;
    cos.MSEC = 650;
    cos.SITEID = 1;
    cos.BAYID = 1;
    cos.EQUIPID = 1;
    cos.FLAGACK = 0;
    store.addCos(cos);

    arp::scada::HtSoeLog soe;
    soe.LOCALID = 1;
    soe.REMOTEID = 0;
    soe.YXID = 90101;
    soe.YXNAME = QStringLiteral("测试位置");
    soe.VALUETYPE = 1;
    soe.EVENTNAME = QStringLiteral("动作");
    soe.STARTTIME = soeMs;
    soe.STARTMS = 750;
    soe.FLAGACK = 0;
    soe.SITEID = 1;
    soe.BAYID = 1;
    soe.EQUIPID = 1;
    store.addSoe(soe);

    arp::scada::HtBreakLimitLog openLimit;
    openLimit.LOCALID = 1;
    openLimit.REMOTEID = 0;
    openLimit.SIGTYPE = 1;
    openLimit.SIGNALID = 90001;
    openLimit.SIGNALNAME = QStringLiteral("测试电流");
    openLimit.BREAKLIMITTYPE = 1;
    openLimit.STARTTIME = limitStartMs;
    openLimit.ENDTIME = 0;
    openLimit.LIMITVALUE = 600.0;
    openLimit.BREAKVALUE = 615.5;
    openLimit.RECOVERD = 0;
    openLimit.FLAGACK = 0;
    openLimit.SITEID = 1;
    openLimit.BAYID = 1;
    openLimit.EQUIPID = 1;
    openLimit.RECOVERVALUE = 0.0;
    store.addLimit(openLimit);

    arp::scada::HtBreakLimitLog closedLimit = openLimit;
    closedLimit.LOCALID = 2;
    closedLimit.RECOVERD = 1;
    closedLimit.ENDTIME = limitEndMs;
    closedLimit.RECOVERVALUE = 590.0;
    store.addLimit(closedLimit);

    arp::scada::HtOperationLog oper;
    oper.LOCALID = 1;
    oper.REMOTEID = 0;
    oper.CTRLSIGID = 90201;
    oper.CTRLSIGNAME = QStringLiteral("测试遥控");
    oper.ORIGSTATION = QStringLiteral("本站人机");
    oper.CTRLTYPE = 0;
    oper.OPERTYPE = 1;
    oper.OPERVALUE = 1.0;
    oper.STARTTIME = operMs;
    oper.OPERATORNAME = QStringLiteral("操作员甲");
    oper.SUPERVISORNAME = QStringLiteral("监护人乙");
    oper.OPERATIONMSG = QStringLiteral("遥控合闸");
    oper.OPERATIONRESULT = QStringLiteral("执行成功");
    oper.FLAGACK = 0;
    store.addOperation(oper);

    store.addAck(90101, QStringLiteral("测试值班员"));
    store.addSequences(1, 1, 2, 1);

    expect(store.flush(db, &error) && store.pending() == 0,
           label + QStringLiteral(" [SCADA] 事件批提交：") + error);

    QList<arp::DbRow> cosRows;
    expect(db->queryRows(QStringLiteral("SELECT \"LOCALID\", \"STARTTIME\", \"MSEC\", \"FLAGACK\", "
                                        "\"ACKPERSON\" FROM \"HTCOSLOG\" WHERE \"YXID\" = 90101"),
                         QList<arp::DbParam>(), &cosRows, &error)
               && cosRows.size() == 1,
           label + QStringLiteral(" [SCADA] 读回 HTCOSLOG：") + error);
    if (!cosRows.isEmpty()) {
        const arp::DbRow &r = cosRows.first();
        const QDateTime gotTime = arp::db::SqlDialect::dateOf(r.at(1));
        expect(r.at(0).toInteger() == 1 && gotTime == baseSec && r.at(2).toInteger() == 650
                   && r.at(3).toInteger() == 1 && r.at(4).text() == QStringLiteral("测试值班员"),
               label + QStringLiteral(" [SCADA] HTCOSLOG 时标/毫秒/确认人一致（实际时间=%1）")
                           .arg(r.at(1).text()));
    }

    expect(queryInt(db, QStringLiteral("SELECT COUNT(*) FROM \"HTSOELOG\" WHERE \"STARTMS\" = 750")) == 1
               && queryInt(db, QStringLiteral("SELECT COUNT(*) FROM \"HTBREAKLIMITLOG\" WHERE \"ENDTIME\" IS NULL"))
                      == 1
               && queryInt(db, QStringLiteral("SELECT COUNT(*) FROM \"HTBREAKLIMITLOG\" WHERE \"ENDTIME\" IS NOT NULL"))
                      == 1
               && queryText(db, QStringLiteral("SELECT \"OPERATIONRESULT\" FROM \"HTOPERATIONLOG\" WHERE \"LOCALID\" = 1"))
                      == QStringLiteral("执行成功"),
           label + QStringLiteral(" [SCADA] SOE/越限（含 NULL ENDTIME）/操作日志落库"));

    expect(queryInt(db, QStringLiteral("SELECT \"COSID\" FROM \"HTLOCALID\"")) == 1
               && queryInt(db, QStringLiteral("SELECT \"SOEID\" FROM \"HTLOCALID\"")) == 1
               && queryInt(db, QStringLiteral("SELECT \"OVERLIMITID\" FROM \"HTLOCALID\"")) == 2
               && queryInt(db, QStringLiteral("SELECT \"OPERATIONID\" FROM \"HTLOCALID\"")) == 1,
           label + QStringLiteral(" [SCADA] HTLOCALID 四个序号推进"));
}

class CountSegmentSink : public arp::hisstore::SegmentSink {
public:
    CountSegmentSink() : count(0) {}
    bool onSegment(const arp::hisstore::Segment &segment) override {
        ++count;
        linkIds.append(segment.linkId);
        return true;
    }
    int count;
    QList<qint64> linkIds;
};

/* 流程 5：报表全流程（HTDAYSTORE_DATA 读写与流式读 + 报表定义存取 + 运行计算 + WEBREPORT 归档）。 */
void checkReportFlow(arp::db::Database *db, const QString &label) {
    QString error;
    expect(db->exec(QStringLiteral(
                        "INSERT INTO \"HTDAYSTORE\" (\"ID\", \"SIGTYPE\", \"SIGID\", \"SIGNAME\", "
                        "\"STOREMODE\", \"STOREPERIOD\", \"SITENAME\", \"BAYNAME\", \"EQUIPNAME\") "
                        "VALUES (1, 1, 90001, '测试电流', 1, 60, '测试站一', '测试间隔一', '测试开关一')"),
                    &error),
           label + QStringLiteral(" [报表] 登记 HTDAYSTORE：") + error);

    const QDate day(2026, 1, 11);
    const qint64 dayStartMs = QDateTime(day, QTime(0, 0)).toMSecsSinceEpoch();
    arp::hisstore::RelationalBackend backend(db);
    arp::hisstore::Segment seg;
    seg.linkId = 1;
    seg.storeMode = arp::hisstore::kStoreMinute;
    seg.startMs = dayStartMs;
    seg.periodMs = 3600000;
    for (int hour = 0; hour < 24; ++hour) {
        seg.points.append(arp::hisstore::HistoryPoint(dayStartMs + hour * 3600000LL, 100.0 + hour, 0));
    }
    expect(backend.writeSegment(seg, &error),
           label + QStringLiteral(" [报表] 首次写入历史段：") + error);
    // 再次写同一 (LINKID, YMD)，验证 UPDATE 路径（affectedRows > 0）。
    seg.points[0].value = 120.0;
    expect(backend.writeSegment(seg, &error),
           label + QStringLiteral(" [报表] 覆盖更新历史段：") + error);

    QList<arp::hisstore::Segment> loadedSegs;
    expect(backend.readSegments(1, arp::hisstore::kStoreMinute, dayStartMs, dayStartMs + 86400000LL,
                                &loadedSegs, &error)
               && loadedSegs.size() == 1 && loadedSegs.first().points.size() == 24,
           label + QStringLiteral(" [报表] 读回历史段：") + error);

    // streamSegments 在 MySQL 上从 DECIMAL(38,10) 读 LINKID。
    CountSegmentSink sink;
    expect(backend.streamSegments(QList<qint64>() << 1, arp::hisstore::kStoreMinute, dayStartMs,
                                  dayStartMs + 86400000LL, &sink, &error)
               && sink.count == 1 && sink.linkIds.first() == 1,
           label + QStringLiteral(" [报表] 流式读历史段：") + error);

    arp::report::ReportDocument doc;
    doc.meta().REPORTNAME = QStringLiteral("测试运行日报");
    doc.meta().REPORTTYPE = arp::report::kReportTypeDaily;
    doc.setTimeAxisOrientation(arp::report::kTimeAxisVertical);
    doc.resize(5, 4);
    doc.cellAt(0, 0).text = QStringLiteral("时间");
    doc.cellAt(0, 1).text = QStringLiteral("电流");
    doc.cellAt(0, 2).text = QStringLiteral("两倍");
    for (int h = 0; h < 2; ++h) {
        arp::report::ReportCell &t = doc.cellAt(1 + h, 0);
        t.cellType = arp::report::kCellTypeTimeLabel;
        t.offsetTime = h;
        arp::report::ReportCell &s = doc.cellAt(1 + h, 1);
        s.cellType = arp::report::kCellTypeSignal;
        s.linkId = 1;
        s.signalId = 90001;
        s.sigType = arp::report::kSigTypeAnalog;
        s.valueType = arp::report::kValueTypeRealtime;
        s.decimalPlaces = 1;
        arp::report::ReportCell &f = doc.cellAt(1 + h, 2);
        f.cellType = arp::report::kCellTypeFormula;
        f.formula = QStringLiteral("=B%1*2").arg(2 + h);
        f.decimalPlaces = 1;
    }

    arp::report::ReportRepository repo(db);
    expect(repo.saveReport(&doc, &error) && doc.meta().REPORTID == 1,
           label + QStringLiteral(" [报表] 保存报表定义：") + error);

    arp::report::ReportDocument loaded;
    QStringList warnings;
    expect(repo.loadReport(1, &loaded, &error, &warnings) && warnings.isEmpty()
               && loaded.meta().REPORTNAME == QStringLiteral("测试运行日报"),
           label + QStringLiteral(" [报表] 读回报表定义：") + error);

    loaded.cellAt(0, 1).text = QStringLiteral("有功电流");
    expect(repo.saveReport(&loaded, &error),
           label + QStringLiteral(" [报表] 修改并重存报表定义：") + error);

    arp::report::ReportRunEngine engine(&loaded, db);
    engine.setNow(QDateTime(QDate(2026, 1, 12), QTime(0, 0)).toMSecsSinceEpoch());
    expect(engine.run(day, &error), label + QStringLiteral(" [报表] 运行计算日报：") + error);
    expect(loaded.cellAt(1, 1).runDisplay() == QLatin1String("120.0")
               && loaded.cellAt(1, 2).runDisplay() == QLatin1String("240.0")
               && loaded.cellAt(2, 1).runDisplay() == QLatin1String("101.0")
               && loaded.cellAt(2, 2).runDisplay() == QLatin1String("202.0"),
           label + QStringLiteral(" [报表] 运行结果（B2=%1, C2=%2, B3=%3, C3=%4）")
                       .arg(loaded.cellAt(1, 1).runDisplay(), loaded.cellAt(1, 2).runDisplay(),
                            loaded.cellAt(2, 1).runDisplay(), loaded.cellAt(2, 2).runDisplay()));

    arp::report::ReportArchive archive(db);
    const arp::report::ReportPeriod period(arp::report::kReportTypeDaily, day);
    const QDateTime operTime(QDate(2026, 1, 12), QTime(1, 2, 3));
    qint64 archiveId = 0;
    expect(archive.archiveRun(loaded, period, &archiveId, &error, operTime) && archiveId == 1,
           label + QStringLiteral(" [报表] 归档到 WEBREPORT：") + error);

    QList<arp::report::WEBREPORT> list;
    expect(archive.listArchives(1, &list, &error) && list.size() == 1 && list.first().ID == 1,
           label + QStringLiteral(" [报表] 列出归档：") + error);

    arp::report::WEBREPORT item;
    expect(archive.loadArchive(archiveId, &item, &error) && item.DATE_OPER == operTime
               && QString::fromUtf8(item.WEBFILE).contains(QStringLiteral("测试运行日报"))
               && QString::fromUtf8(item.WEBFILE).contains(QStringLiteral("240.0")),
           label + QStringLiteral(" [报表] 读回归档 WEBFILE 与时间：") + error);
}

void runAllFlows(arp::db::Database *db, const QString &dirPath, const QString &label) {
    checkStudioFlow(db, label);
    checkPictureFlow(db, label);
    checkImportFlow(db, dirPath, label);
    checkScadaEventFlow(db, label);
    checkReportFlow(db, label);
}

struct TempMysqlDbGuard {
    arp::db::Database *admin;
    QString quotedName;
    bool created;
    TempMysqlDbGuard(arp::db::Database *adminDb, const QString &name)
        : admin(adminDb), quotedName(arp::db::SqlDialect::quote(name)), created(false) {}
    ~TempMysqlDbGuard() {
        if (created && admin != nullptr && admin->isOpen()) {
            QString ignored;
            admin->exec(QStringLiteral("DROP DATABASE IF EXISTS ") + quotedName, &ignored);
        }
    }
};

}  // namespace

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    if (args.contains(QStringLiteral("--help"))) {
        std::printf(
            "用法: %s <arp_db_sqlite 路径> <arp_db_mysql 路径> <sqlite/01_schema.sql> <mysql/01_schema.sql>\n"
            "      %s --help | --version\n"
            "核对组态保存、画面保存、导入、SCADA 事件入库与报表五条主流程。\n"
            "SQLite 总是跑；设了 ARP_MYSQL_HOST 时在临时 MySQL 库上再跑一遍。\n",
            kProgram, kProgram);
        return 0;
    }
    if (args.contains(QStringLiteral("--version")) || args.contains(QStringLiteral("-v"))) {
        std::printf("%s\n", kVersionText);
        return 0;
    }
    if (args.size() != 5) {
        std::fprintf(stderr, "%s: 参数个数不对，用 --help 查看用法\n", kProgram);
        return 2;
    }

    const QString sqliteDriver = args.at(1);
    const QString mysqlDriver = args.at(2);
    const QString sqliteSchema = args.at(3);
    const QString mysqlSchema = args.at(4);

    QTemporaryDir dir;
    if (!dir.isValid()) {
        std::fprintf(stderr, "%s: 无法创建临时目录\n", kProgram);
        return 1;
    }

    // 一、SQLite 跑全套五条流程。
    {
        QString error;
        arp::db::DatabaseConfig config;
        config.driver = QStringLiteral("sqlite");
        config.library = sqliteDriver;
        config.database = QDir(dir.path()).filePath(QStringLiteral("flow.sqlite"));
        arp::db::Database db;
        const bool opened = db.loadFromConfig(config, QString(), &error) && db.open(&error);
        expect(opened, QStringLiteral("SQLite：连上临时库：") + error);
        if (opened) {
            const bool built = applySchemaScript(&db, sqliteSchema, false, &error);
            expect(built, QStringLiteral("SQLite：建表：") + error);
            if (built) {
                runAllFlows(&db, dir.path(), QStringLiteral("SQLite"));
            }
        }
    }

    // 先离线校验 mysql/01_schema.sql 可切分且已过滤 CREATE DATABASE / USE。
    {
        QStringList mysqlStmts;
        QString parseError;
        const bool parsed = splitSqlStatements(mysqlSchema, true, &mysqlStmts, &parseError);
        expectStep(parsed && mysqlStmts.size() > 150, QStringLiteral("MySQL 建表脚本可切分"), parseError);
    }

    // 二、设了 ARP_MYSQL_HOST 时，在隔离的临时 MySQL 库上再跑全套五条流程。
    const QString mysqlHost = qEnvironmentVariable("ARP_MYSQL_HOST");
    if (!mysqlHost.isEmpty()) {
        const QString portText = qEnvironmentVariable("ARP_MYSQL_PORT");
        bool portOk = false;
        const int port = portText.toInt(&portOk);
        arp::db::DatabaseConfig adminCfg;
        adminCfg.driver = QStringLiteral("mysql");
        adminCfg.library = mysqlDriver;
        adminCfg.host = mysqlHost;
        adminCfg.port = portOk && port > 0 ? port : 3306;
        adminCfg.database = qEnvironmentVariable("ARP_MYSQL_DATABASE");
        adminCfg.user = qEnvironmentVariable("ARP_MYSQL_USER");
        adminCfg.passwordEnv.clear();

        QString error;
        arp::db::Database admin;
        const bool adminOpen = admin.loadFromConfig(adminCfg, QString(), &error) && admin.open(&error);
        expect(adminOpen, QStringLiteral("MySQL：连上管理库：") + error);
        if (adminOpen) {
            const QString tempDbName =
                QStringLiteral("ARP_FLOW_%1_%2")
                    .arg(QCoreApplication::applicationPid())
                    .arg(QRandomGenerator::global()->generate(), 8, 16, QLatin1Char('0'))
                    .toUpper();
            TempMysqlDbGuard guard(&admin, tempDbName);
            const bool created =
                admin.exec(QStringLiteral("CREATE DATABASE %1 DEFAULT CHARACTER SET utf8mb4 "
                                          "COLLATE utf8mb4_0900_ai_ci")
                               .arg(guard.quotedName),
                           &error);
            expect(created, QStringLiteral("MySQL：建临时库：") + error);
            if (created) {
                guard.created = true;
                arp::db::DatabaseConfig flowCfg = adminCfg;
                flowCfg.database = tempDbName;
                arp::db::Database flowDb;
                const bool flowOpen =
                    flowDb.loadFromConfig(flowCfg, QString(), &error) && flowDb.open(&error);
                expect(flowOpen, QStringLiteral("MySQL：连上临时库：") + error);
                if (flowOpen) {
                    const bool built = applySchemaScript(&flowDb, mysqlSchema, true, &error);
                    expect(built, QStringLiteral("MySQL：套用 01_schema.sql：") + error);
                    if (built) {
                        runAllFlows(&flowDb, dir.path(), QStringLiteral("MySQL"));
                    }
                    flowDb.close();
                }
            }
        }
    }

    if (g_failed == 0) {
        std::printf("%s: 通过 %d 项%s\n", kProgram, g_passed,
                    mysqlHost.isEmpty() ? "（仅 SQLite，未设 ARP_MYSQL_HOST）" : "（SQLite + MySQL）");
        return 0;
    }
    std::fprintf(stderr, "%s: 失败 %d 项（通过 %d 项）\n", kProgram, g_failed, g_passed);
    return 1;
}
