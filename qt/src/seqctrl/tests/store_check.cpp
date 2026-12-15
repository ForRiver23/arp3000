// arp_seqctrl_store_check：顺控配置库装载、静态校验与历史落盘自检：
//   1. 基于全量 140 张既有表建 SQLite 测试库（零新表、零新列）；
//   2. 写入 CFGSITE/CFGBAY/CFGUNITMODEL/RTUNITINFO/RTDIGITAL/RTCONTROL/ARPSET/
//      SGCBTABLE61850/RTSCRIPTEXPRESSINFO/SEQDEVSTATUSGROUP/SEQDEVSTATUS/
//      SEQCTRLTICKET/SEQCTRLTICKETITEM，验证 SeqStore::loadCatalog 正确做 SERVERNAME61850->IEDNAME
//      替换、反查 LINKCTRLID 关联遥信与票项按序号排序；
//   3. 验证 SeqStore::validateCatalog 放行合法配置并拦截 Lua
//   语法错、缺失脚本、越界定值区与缺失点号；
//   4. 预置 HTLOCALID 全部序号列哨兵值，验证 appendRelaySettingLog 仅单列推进 RELAYSETTINGID、
//      appendAuditLogs 仅单列推进 VQCID，严禁动及 COSID/SOEID/OVERLIMITID/OPERATIONID。

#include "arp/core/cli.h"
#include "arp/core/text.h"
#include "arp/db/database.h"
#include "arp/operate/online_modify.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/records.h"
#include "arp/seqctrl/seq_runtime.h"
#include "arp/seqctrl/seq_store.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtCore/QThread>

#include <cstdio>
#include <string>
#include <thread>
#include <vector>

namespace {

const char kProgramName[] = "arp_seqctrl_store_check";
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

bool execSql(arp::db::Database *db, const QString &sql) {
    QString err;
    if (!db->exec(sql, &err)) {
        std::fprintf(stderr, "%s: SQL ERROR: %s\n  SQL: %s\n", kProgramName,
                     err.toUtf8().constData(), sql.toUtf8().constData());
        return false;
    }
    return true;
}

qint64 scalar(arp::db::Database *db, const QString &sql) {
    QList<arp::DbRow> rows;
    QString err;
    if (!db->queryRows(sql, QList<arp::DbParam>(), &rows, &err) || rows.isEmpty() ||
        rows.first().isEmpty() || rows.first().first().isNull()) {
        return -1;
    }
    return rows.first().first().toInteger(-1);
}

}  // namespace

int main(int argc, char *argv[]) {
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);

    arp::core::Cli cli(kProgramName,
                       "用法：arp_seqctrl_store_check <arp_db_sqlite> <01_schema.sql>");
    int exitCode = arp::core::kExitOk;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }

    const std::vector<std::string> &pos = cli.positional();
    if (pos.size() < 2) {
        std::fprintf(stderr, "%s: need 2 positional arguments\n", kProgramName);
        return arp::core::kExitUsage;
    }

    QTemporaryDir tempDir;
    check(tempDir.isValid(), "QTemporaryDir valid");

    const QString driverPath = QString::fromStdString(pos[0]);
    const QString schemaPath = QString::fromStdString(pos[1]);
    const QString iniPath = QDir(tempDir.path()).filePath(QStringLiteral("seq_store.ini"));
    {
        QFile f(iniPath);
        check(f.open(QIODevice::WriteOnly | QIODevice::Text), "create sqlite ini");
        QByteArray content;
        content += "driver=sqlite\nlibrary=" + driverPath.toUtf8() + "\nhost=\nport=0\n";
        content +=
            "database=" + QDir(tempDir.path()).filePath(QStringLiteral("seq_store.db")).toUtf8() +
            "\nuser=\n";
        f.write(content);
    }

    arp::db::Database db;
    QString err;
    int stmts = 0;
    check(db.loadFromIni(iniPath, &err) && db.open(&err) && db.execScript(schemaPath, &stmts, &err),
          "initialize SQLite 140-table schema");

    // 1. 写入既有表测试数据（含 SERVERNAME61850='TEMPLATE' -> IEDNAME='IED_LINE1' 替换）。
    check(execSql(&db, QStringLiteral("INSERT INTO CFGSITE(SITEID, SITENAME, SITETYPE) "
                                      "VALUES (1, '测试变电站', 1)")),
          "seed CFGSITE");
    check(
        execSql(&db, QStringLiteral("INSERT INTO CFGBAY(BAYID, BAYNAME, SITEID, ABNORMALFLASHFLAG) "
                                    "VALUES (11, '110kV线路间隔', 1, 0)")),
        "seed CFGBAY");
    check(execSql(&db,
                  QStringLiteral(
                      "INSERT INTO CFGUNITMODEL(UNITMODELID, UNITMODELNAME, BHEVENTTERMINALSTART, "
                      "BHSELFTERMINALSTART, UNITTYPE, SUPPORTOPERPROP, VIRTUALFLAG, COMPANYNAME, "
                      "SERVERNAME61850) "
                      "VALUES (1, 'PCS-931', 0, 0, 1, 0, 0, 'NR', 'TEMPLATE')")),
          "seed CFGUNITMODEL");
    check(execSql(&db, QStringLiteral(
                           "INSERT INTO RTUNITINFO(UNITID, UNITNAME, SITEID, BAYID, UNITMODELID, "
                           "UNITOPERPROP, RETURNTYPE, IEDNAME) "
                           "VALUES (10, '1#线路保护', 1, 11, 1, 0, 0, 'IED_LINE1')")),
          "seed RTUNITINFO");
    check(
        execSql(&db, QStringLiteral(
                         "INSERT INTO RTDIGITAL(YXSIGNALID, YXSIGNALNAME, SITEID, BAYID, EQUIPID, "
                         "PROPERTY, TYPE, NODEALIAID, UNITID, UNITMODELID, POINTTYPE, POINTID, "
                         "ALARMFLAGOPEN, ALARMFLAGCLOSE, CALCID, ALWAYSONOFF, OPENALWAYSONOFF, "
                         "CLOSEALWAYSONOFF, LINKCTRLID) "
                         "VALUES (1001, '101断路器位置', 1, 11, 101, 0, 0, 1, 10, 1, 0, 1, "
                         "0, 0, 0, 0, 0, 0, 501)")),
        "seed RTDIGITAL");
    check(execSql(&db,
                  QStringLiteral(
                      "INSERT INTO RTCONTROL(CTRLSIGNALID, CTRLSIGNALNAME, SITEID, BAYID, EQUIPID, "
                      "NODEALIAID, UNITID, UNITMODELID, CLOSEPOINTID, TRIPPOINTID, STOPPOINTID, "
                      "CONTROLTYPE, CONDITIONEXPID, CLOSESEQINNODE, TRIPSEQINNODE, NEEDCHECKSTATE, "
                      "NEEDWFCHECK, YKALLOWSTOP, MMSVARNAME) "
                      "VALUES (501, '101断路器遥控', 1, 11, 101, 1, 10, 1, 1, 1, 0, "
                      "1, 0, 1, 1, 0, 1, 0, 'TEMPLATEPROT/CSWI1$CO$Pos')")),
          "seed RTCONTROL");
    check(execSql(&db, QStringLiteral(
                           "INSERT INTO ARPSET(YSSIGNALID, YSSIGNALNAME, SITEID, BAYID, EQUIPID, "
                           "CHANNELTYPE, NODEALIAID, UNITLOGICID, UNITID, UNITMODELID, CPUADR, "
                           "SEQINNODE, POINTID, MMSVARNAME) "
                           "VALUES (601, '1#保护定值区', 1, 11, 101, 0, 1, 1, 10, 1, 0, 1, 1, "
                           "'TEMPLATEPROT/LLN0$SP$SGCB$ActSG')")),
          "seed ARPSET");
    check(execSql(&db, QStringLiteral(
                           "INSERT INTO SGCBTABLE61850(ID, DEVICEID, LDNAME, SGCBNAME, MODELID) "
                           "VALUES (1, 10, 'TEMPLATEPROT', 'LLN0$SP$SGCB', 1)")),
          "seed SGCBTABLE61850");
    check(
        execSql(&db, QStringLiteral(
                         "INSERT INTO RTSCRIPTEXPRESSINFO(SCRIPTID, SCRIPTTYPE, SCRIPTEXP) VALUES "
                         "(1, 1, 'EQ(yx(1001), 1)'), "
                         "(2, 1, 'EQ(yx(1001), 0)'), "
                         "(9, 1, 'EQ(yx(1099), 1)')")),
        "seed RTSCRIPTEXPRESSINFO");
    check(execSql(&db, QStringLiteral(
                           "INSERT INTO SEQDEVSTATUSGROUP(DEVSTATUSGROUPID, DEVSTATUSGROUPNAME, "
                           "LINKUNITID, SITEID, BAYID, LINKVIRTUALSEQYSID) "
                           "VALUES (1, '线路状态组', 10, 1, 11, 8801)")),
          "seed SEQDEVSTATUSGROUP");
    check(execSql(&db,
                  QStringLiteral("INSERT INTO SEQDEVSTATUS(DEVSTATUSID, DEVSTATUSNAME, "
                                 "DEVSTATUSGROUPID, DEVSTATUSINGROUPNO, DEVSTATUSFORMULAID) VALUES "
                                 "(101, '运行', 1, 1, 1), (102, '冷备用', 1, 2, 2)")),
          "seed SEQDEVSTATUS");
    check(execSql(
              &db,
              QStringLiteral(
                  "INSERT INTO SEQCTRLTICKET(SEQCTRLTICKETID, SEQCTRLTICKETNAME, DEVSTATUSGROUPID, "
                  "SOURCEDEVSTATEID, TARGETDEVSTATEID, ERROREXPID, TICKETTYPE, OVERTIME, "
                  "SITEID, BAYID, LINKSEQYKID) "
                  "VALUES (10, '运行转冷备用', 1, 101, 102, 9, 0, 120, 1, 11, 9001)")),
          "seed SEQCTRLTICKET");
    // 故意乱序插入项号 2 再插项号 1，验证加载时按 SEQCTRLTICKETITEMNO 升序排序。
    check(
        execSql(&db, QStringLiteral("INSERT INTO SEQCTRLTICKETITEM(SEQCTRLTICKETITEMID, "
                                    "SEQCTRLTICKETITEMDESC, SEQCTRLTICKETID, SEQCTRLTICKETITEMNO, "
                                    "DEVICEID, OPERTYPE, ADDITIONALINFO, ADDITIONALTYPE) "
                                    "VALUES (1002, '切保护定值区2区', 10, 2, 601, 2, 'sg=2', 4)")),
        "seed SEQCTRLTICKETITEM #2");
    check(execSql(&db, QStringLiteral(
                           "INSERT INTO SEQCTRLTICKETITEM(SEQCTRLTICKETITEMID, "
                           "SEQCTRLTICKETITEMDESC, SEQCTRLTICKETID, SEQCTRLTICKETITEMNO, "
                           "CONFIRMCONDITIONID, DEVICEID, OPERTYPE, ADDITIONALTYPE, AFFIRMTIME) "
                           "VALUES (1001, '分101断路器', 10, 1, 2, 501, 0, 0, 15)")),
          "seed SEQCTRLTICKETITEM #1");

    // 2. 验证 loadCatalog。
    arp::seqctrl::SeqCatalog cat;
    check(arp::seqctrl::SeqStore::loadCatalog(&db, &cat, &err), "SeqStore::loadCatalog succeeds");
    check(cat.groups.size() == 1 && cat.statuses.size() == 2 && cat.tickets.size() == 1,
          "loaded expected group/status/ticket counts");
    check(cat.controls.value(501).mmsVarName == QStringLiteral("IED_LINE1PROT/CSWI1$CO$Pos") &&
              cat.controls.value(501).linkedYxId == 1001,
          "RTCONTROL MMSVARNAME applies SERVERNAME61850->IEDNAME and resolves linkedYxId");
    check(cat.setpoints.value(601).mmsVarName == QStringLiteral("IED_LINE1PROT/LLN0$SP$SGCB$ActSG"),
          "ARPSET MMSVARNAME applies SERVERNAME61850->IEDNAME");
    check(cat.sgcbsByUnit.value(10).ldName == QStringLiteral("IED_LINE1PROT") &&
              cat.sgcbsByUnit.value(10).sgcbName == QStringLiteral("LLN0$SP$SGCB"),
          "SGCBTABLE61850 LDNAME applies SERVERNAME61850->IEDNAME");
    const arp::seqctrl::SeqTicket loadedTicket = cat.tickets.value(10);
    check(loadedTicket.items.size() == 2 && loadedTicket.items.at(0).SEQCTRLTICKETITEMNO == 1 &&
              loadedTicket.items.at(1).SEQCTRLTICKETITEMNO == 2,
          "ticket items sorted ascending by SEQCTRLTICKETITEMNO");

    // 3. 验证 validateCatalog。
    QVector<arp::seqctrl::SeqValidationIssue> issues;
    check(arp::seqctrl::SeqStore::validateCatalog(cat, &issues),
          "validateCatalog passes on valid catalog");

    if (cat.tickets.contains(10) && cat.tickets.value(10).items.size() >= 2) {
        arp::seqctrl::SeqCatalog badCat = cat;
        badCat.scripts.insert(9, QStringLiteral("EQ(yx(1099), "));              // Lua 语法错
        badCat.tickets[10].items[0].DEVICEID = 999999;                          // 缺失遥控点
        badCat.tickets[10].items[1].ADDITIONALINFO = QStringLiteral("sg=999");  // 越界定值区
        badCat.tickets[10].items[1].OPERTYPE = 0;
        badCat.statuses[101].DEVSTATUSFORMULAID = 0;  // SEQ-06：设备态缺失公式 ID
        issues.clear();
        check(!arp::seqctrl::SeqStore::validateCatalog(badCat, &issues) && issues.size() >= 4,
              "validateCatalog catches syntax error, missing target, invalid SG, and empty "
              "DEVSTATUSFORMULAID");
    }

    // 4. 预置 HTLOCALID 哨兵值，验证 HTRLYSETTINGLOG 与 HTVQCLOG 严格单列推进。
    check(execSql(&db,
                  QStringLiteral("INSERT INTO HTLOCALID(FAULTCURVEID, COSID, SOEID, OVERLIMITID, "
                                 "OPERATIONID, VQCID, RELAYSETTINGID) "
                                 "VALUES (0, 11, 22, 33, 44, 55, 66)")),
          "seed HTLOCALID sentinel row");

    arp::seqctrl::RelaySettingLogEntry sgEntry;
    sgEntry.siteName = QStringLiteral("测试变电站");
    sgEntry.bayId = 11;
    sgEntry.bayName = QStringLiteral("110kV线路间隔");
    sgEntry.unitId = 10;
    sgEntry.unitName = QStringLiteral("1#线路保护");
    sgEntry.modelId = 1;
    sgEntry.modelName = QStringLiteral("PCS-931");
    sgEntry.defGroup = 2;
    sgEntry.defDetailName = QStringLiteral("IED_LINE1PROT/LLN0$SP$SGCB$ActSG");
    sgEntry.settingDefValue = QStringLiteral("2");
    sgEntry.oldDefValue = QStringLiteral("1");
    sgEntry.operatorName = QStringLiteral("值班员A");
    sgEntry.supervisorName = QStringLiteral("监护人B");
    sgEntry.utcMs = 1700000100000LL;

    check(arp::seqctrl::SeqStore::appendRelaySettingLog(&db, sgEntry, &err),
          "appendRelaySettingLog #1 succeeds");
    sgEntry.defGroup = 3;
    sgEntry.settingDefValue = QStringLiteral("3");
    sgEntry.oldDefValue = QStringLiteral("2");
    check(arp::seqctrl::SeqStore::appendRelaySettingLog(&db, sgEntry, &err),
          "appendRelaySettingLog #2 succeeds");

    check(scalar(&db, QStringLiteral("SELECT COUNT(*) FROM HTRLYSETTINGLOG")) == 2,
          "2 rows written into HTRLYSETTINGLOG");
    check(scalar(&db, QStringLiteral("SELECT MAX(ID) FROM HTRLYSETTINGLOG")) == 68,
          "HTRLYSETTINGLOG IDs allocated sequentially from HTLOCALID.RELAYSETTINGID");
    check(scalar(&db, QStringLiteral("SELECT RELAYSETTINGID FROM HTLOCALID")) == 68 &&
              scalar(&db, QStringLiteral("SELECT COSID FROM HTLOCALID")) == 11 &&
              scalar(&db, QStringLiteral("SELECT SOEID FROM HTLOCALID")) == 22 &&
              scalar(&db, QStringLiteral("SELECT OVERLIMITID FROM HTLOCALID")) == 33 &&
              scalar(&db, QStringLiteral("SELECT OPERATIONID FROM HTLOCALID")) == 44 &&
              scalar(&db, QStringLiteral("SELECT VQCID FROM HTLOCALID")) == 55,
          "appendRelaySettingLog advances ONLY HTLOCALID.RELAYSETTINGID");

    QVector<arp::seqctrl::SeqAuditLogEntry> audits;
    arp::seqctrl::SeqAuditLogEntry a1;
    a1.siteId = 1;
    a1.siteName = QStringLiteral("测试变电站");
    a1.deviceId = 10;
    a1.deviceName = QStringLiteral("运行转冷备用");
    a1.tfUnitName = QStringLiteral("顺控");
    a1.recType = 3;
    a1.actTactic = 8;
    a1.actResult = QStringLiteral("顺控完成");
    a1.actSet = QStringLiteral("票=10");
    a1.origStation = QStringLiteral("顺控服务");
    a1.operatorName = QStringLiteral("值班员A");
    a1.utcMs = 1700000200000LL;
    audits.append(a1);
    audits.append(a1);
    check(arp::seqctrl::SeqStore::appendAuditLogs(&db, audits, &err), "appendAuditLogs succeeds");
    check(scalar(&db, QStringLiteral("SELECT COUNT(*) FROM HTVQCLOG")) == 2 &&
              scalar(&db, QStringLiteral("SELECT MAX(LOCALID) FROM HTVQCLOG")) == 57,
          "2 rows written into HTVQCLOG from HTLOCALID.VQCID");
    check(scalar(&db, QStringLiteral("SELECT VQCID FROM HTLOCALID")) == 57 &&
              scalar(&db, QStringLiteral("SELECT RELAYSETTINGID FROM HTLOCALID")) == 68 &&
              scalar(&db, QStringLiteral("SELECT COSID FROM HTLOCALID")) == 11 &&
              scalar(&db, QStringLiteral("SELECT OPERATIONID FROM HTLOCALID")) == 44,
          "appendAuditLogs advances ONLY HTLOCALID.VQCID");

    // 5. SEQ-04 & SEQ-05 回归：SeqRuntime 进程内验证虚拟启动命令透传调度来源/通道/端点，
    //    以及 WFTYPE=2（独立五防）无外部驱动时返回 WfResultUnavailable 严禁硬绑一体化五防放行。
    {
        check(execSql(&db, QStringLiteral(
                               "INSERT INTO SYSINFOTABLE(ID, SERVERMODE, CONTROLSTATE, ISWFEXIST, "
                               "WFTYPE, WFLOCK, OPERTIMEOUT) VALUES (1, 0, 0, 1, 1, 1, 30)")),
              "SEQ-04/05: seed SYSINFOTABLE with WFTYPE=1");
        check(execSql(&db, QStringLiteral(
                               "INSERT INTO CFGEQUIP(EQUIPID, EQUIPNAME, BAYID, WFEQUIPSN, "
                               "STATEYXID) VALUES (101, '101断路器', 11, '101', 1001)")),
              "SEQ-04/05: seed CFGEQUIP 101");

        arp::rtdb::RtdbMng &rtdb = arp::rtdb::RtdbMng::instance();
        arp::rtdb::Capacity cap;
        cap.analogPoints = 16;
        cap.digitalPoints = 16;
        cap.commandQueue = 16;
        cap.controlResultQueue = 16;
        cap.controlDownQueue = 16;
        cap.virtualDownQueue = 16;
        check(rtdb.open(cap) == arp::rtdb::kOk, "SEQ-04/05: open in-memory rtdb");

        arp::rtdb::DigitalValue dv1 = arp::rtdb::DigitalValue::empty();
        dv1.YXSIGNALID = 1001;
        dv1.REALVALUE = 1.0;
        rtdb.updateYxImage(dv1);
        arp::rtdb::DigitalValue dvErr = arp::rtdb::DigitalValue::empty();
        dvErr.YXSIGNALID = 1099;
        dvErr.REALVALUE = 0.0;
        rtdb.updateYxImage(dvErr);

        arp::seqctrl::SeqRuntimeConfig cfg;
        cfg.enableLocalServer = false;
        cfg.externalRtdb = &rtdb;
        cfg.externalDb = &db;

        arp::seqctrl::SeqRuntime runtime;
        check(runtime.start(cfg, &err), "SEQ-04: SeqRuntime starts in-process (WFTYPE=1)");

        arp::rtdb::CommandValue virtStart = arp::rtdb::CommandValue::empty();
        virtStart.CTRLSIGNALID = 9001;
        virtStart.targetKind = arp::rtdb::SetpointTargetControl;
        virtStart.OPERTYPE = arp::scada::oper_type::Close;
        virtStart.controlStep = arp::scada::control_phase::Idle;
        virtStart.source = arp::rtdb::CommandSourceDispatch;
        virtStart.sourceChannel = 3;
        arp::rtdb::copyUtf8Field("省调通道", virtStart.sourceName, sizeof(virtStart.sourceName));
        arp::rtdb::copyUtf8Field("192.0.2.10:2404 OA=5", virtStart.peerEndpoint,
                                 sizeof(virtStart.peerEndpoint));
        check(rtdb.writeVirtualDown(virtStart) == arp::rtdb::kOk,
              "SEQ-04: enqueue virtual dispatch start command");

        const qint64 nowUtc = 1700006000000LL;
        const qint64 nowMono = 70000LL;
        runtime.tick(nowUtc, nowMono);
        runtime.tick(nowUtc + 50, nowMono + 50);

        arp::rtdb::CommandValue dispatched = arp::rtdb::CommandValue::empty();
        check(rtdb.popCommand(&dispatched), "SEQ-04: SeqRuntime dispatched step 1 command");
        const QString dispPeer = QString::fromUtf8(
            arp::rtdb::utf8Field(dispatched.peerEndpoint, sizeof(dispatched.peerEndpoint)).c_str());
        check(dispatched.CTRLSIGNALID == 501 &&
                  dispatched.source == arp::rtdb::CommandSourceDispatch &&
                  dispatched.sourceChannel == 3 &&
                  dispPeer == QStringLiteral("192.0.2.10:2404 OA=5"),
              "SEQ-04: SeqRuntime preserves dispatch source, channel and peerEndpoint (not "
              "hardcoded Ticket)");
        runtime.stop();

        // 切换为 WFTYPE=2（独立五防装置），无外部五防机驱动时必须按 WfResultUnavailable 拒绝！
        check(execSql(&db, QStringLiteral("UPDATE SYSINFOTABLE SET WFTYPE = 2")),
              "SEQ-05: switch SYSINFOTABLE.WFTYPE=2 (independent WF device)");
        check(runtime.start(cfg, &err), "SEQ-05: SeqRuntime restarts with WFTYPE=2");
        QJsonObject rehReq;
        rehReq.insert(QStringLiteral("cmd"), QStringLiteral("rehearse"));
        rehReq.insert(QStringLiteral("ticketId"), 10);
        const QJsonObject rehResp = runtime.handleLocalJson(rehReq, nowUtc + 200, nowMono + 200);
        const QString summary = rehResp.value(QStringLiteral("summary")).toString();
        check(rehResp.value(QStringLiteral("ok")).toBool(false) &&
                  !rehResp.value(QStringLiteral("passed")).toBool(true) &&
                  summary.contains(QStringLiteral("不可用")),
              "SEQ-05: WFTYPE=2 without external WF device returns WfResultUnavailable instead "
              "of falling back to m_wfIntegrated");
        runtime.stop();
        rtdb.close();
    }

    // 6. SEAM-02 / SEAM-03 / SEQ-07 回归：
    //    - UTF-8 多字节字节边界截断（严禁超出列字节上限或切出半个多字节乱码）；
    //    - 双连接并发写 HTVQCLOG / HTLOCALID.VQCID 无主键冲突、零丢行；
    //    - SEAM-02 虚装置回写 ControlResult 透传 cmd.requestId；
    //    - SEAM-03 ConfigWatch 忽略无关表 OnlineModifyLog，仅在顺控/五防相关表变更时热重载；
    //    - SEQ-07 控制结果队列 lost 溢出时对在途控制触发故障安全中止并撤选；
    //    - SEQ-07 本机 RPC 备机拒绝运行控制命令，主机拒绝 skipSourceCheck=true / useSbo=false / 越界参数。
    {
        check(execSql(&db, QStringLiteral("UPDATE SYSINFOTABLE SET WFTYPE = 1")),
              "restore SYSINFOTABLE.WFTYPE=1 for SEAM/SEQ-07 checks");

        // 6a. UTF-8 字节边界安全截断校验（50 字节上限：17 个汉字=51 字节，应精确截为 16 个汉字=48 字节）。
        arp::seqctrl::RelaySettingLogEntry utf8Sg;
        utf8Sg.siteName = QStringLiteral("一二三四五六七八九十甲乙丙丁戊己庚");  // 17*3 = 51 bytes
        utf8Sg.bayId = 11;
        utf8Sg.unitId = 10;
        utf8Sg.modelId = 1;
        utf8Sg.defGroup = 4;
        utf8Sg.settingDefValue = QStringLiteral("4");
        utf8Sg.utcMs = 1700009000000LL;
        check(arp::seqctrl::SeqStore::appendRelaySettingLog(&db, utf8Sg, &err),
              "SEQ-07: appendRelaySettingLog with 51-byte UTF-8 siteName succeeds");
        QList<arp::DbRow> utf8Rows;
        check(db.queryRows(QStringLiteral("SELECT SITENAME FROM HTRLYSETTINGLOG WHERE DEFGROUP=4"),
                           QList<arp::DbParam>(), &utf8Rows, &err) &&
                  !utf8Rows.isEmpty(),
              "SEQ-07: query truncated UTF-8 SITENAME");
        const QString savedSite = utf8Rows.isEmpty() ? QString() : utf8Rows.first().first().text();
        const QByteArray savedUtf8 = savedSite.toUtf8();
        check(savedUtf8.size() == 48 &&
                  savedSite == QStringLiteral("一二三四五六七八九十甲乙丙丁戊己") &&
                  !savedSite.contains(QChar::ReplacementCharacter),
              "SEQ-07: truncateUtf8Bytes cuts cleanly on 48-byte UTF-8 boundary (<= 50 bytes)");

        // 6b. 双线程独立数据库连接并发调用 appendAuditLogs（模拟 seqctrl 与并发写端争抢 HTLOCALID.VQCID）。
        const qint64 beforeCount = scalar(&db, QStringLiteral("SELECT COUNT(*) FROM HTVQCLOG"));
        const qint64 beforeVqc = scalar(&db, QStringLiteral("SELECT VQCID FROM HTLOCALID"));
        bool workerAOk = true;
        bool workerBOk = true;
        auto concurrentWriter = [&](int tag, bool *okOut) {
            arp::db::Database workerDb;
            QString wErr;
            if (!workerDb.loadFromIni(iniPath, &wErr) || !workerDb.open(&wErr)) {
                *okOut = false;
                return;
            }
            for (int r = 0; r < 6; ++r) {
                QVector<arp::seqctrl::SeqAuditLogEntry> batch;
                arp::seqctrl::SeqAuditLogEntry e;
                e.siteId = 1;
                e.siteName = QStringLiteral("并发站");
                e.deviceId = 10;
                e.deviceName = QStringLiteral("并发票_%1_%2").arg(tag).arg(r);
                e.recType = 3;
                e.actTactic = 8;
                e.actResult = QStringLiteral("成功");
                e.utcMs = 1700009100000LL + r * 1000LL;
                batch.append(e);
                if (!arp::seqctrl::SeqStore::appendAuditLogs(&workerDb, batch, &wErr)) {
                    *okOut = false;
                    break;
                }
            }
            workerDb.close();
        };
        std::thread tA(concurrentWriter, 1, &workerAOk);
        std::thread tB(concurrentWriter, 2, &workerBOk);
        tA.join();
        tB.join();
        check(workerAOk && workerBOk &&
                  scalar(&db, QStringLiteral("SELECT COUNT(*) FROM HTVQCLOG")) ==
                      beforeCount + 12 &&
                  scalar(&db, QStringLiteral("SELECT VQCID FROM HTLOCALID")) == beforeVqc + 12,
              "SEQ-07: concurrent HTVQCLOG writers allocate 12 unique LOCALIDs without PK "
              "collision");

        // 6c. 启动 SeqRuntime（控制结果队列容量设为 4 以便构造环形覆盖 lost > 0）。
        arp::rtdb::RtdbMng &rtdb = arp::rtdb::RtdbMng::instance();
        arp::rtdb::Capacity cap;
        cap.analogPoints = 16;
        cap.digitalPoints = 16;
        cap.commandQueue = 16;
        cap.controlResultQueue = 4;
        cap.controlDownQueue = 16;
        cap.virtualDownQueue = 16;
        check(rtdb.open(cap) == arp::rtdb::kOk, "open RTDB with small controlResultQueue=4");

        arp::rtdb::DigitalValue dv1 = arp::rtdb::DigitalValue::empty();
        dv1.YXSIGNALID = 1001;
        dv1.REALVALUE = 1.0;
        rtdb.updateYxImage(dv1);
        arp::rtdb::DigitalValue dvErr = arp::rtdb::DigitalValue::empty();
        dvErr.YXSIGNALID = 1099;
        dvErr.REALVALUE = 0.0;
        rtdb.updateYxImage(dvErr);

        arp::seqctrl::SeqRuntimeConfig cfg;
        cfg.enableLocalServer = false;
        cfg.externalRtdb = &rtdb;
        cfg.externalDb = &db;

        arp::seqctrl::SeqRuntime runtime;
        check(runtime.start(cfg, &err), "SeqRuntime starts for SEAM-02/03 & SEQ-07 checks");
        const qint64 baseUtc = 1700010000000LL;
        const qint64 baseMono = 100000LL;

        // SEAM-02：虚装置选择命令带 requestId=987654，回写的 ControlResult.requestId 必须一致。
        arp::rtdb::CommandValue vCmd = arp::rtdb::CommandValue::empty();
        vCmd.CTRLSIGNALID = 9001;
        vCmd.targetKind = arp::rtdb::SetpointTargetControl;
        vCmd.OPERTYPE = arp::scada::oper_type::Close;
        vCmd.controlStep = arp::scada::control_phase::Selected;
        vCmd.requestId = 987654LL;
        check(rtdb.writeVirtualDown(vCmd) == arp::rtdb::kOk,
              "SEAM-02: enqueue virtual select with requestId=987654");
        runtime.tick(baseUtc, baseMono);
        arp::rtdb::ControlResult vRes = arp::rtdb::ControlResult::empty();
        check(rtdb.popControlResult(&vRes) && vRes.requestId == 987654LL &&
                  vRes.resultCode == arp::scada::control_result::Success,
              "SEAM-02: SeqRuntime virtual ControlResult echoes cmd.requestId=987654");

        // SEAM-03：无关表（CFGSYSUSER）经 OnlineModifyLog 提交并发布版本 -> configReloads 保持 0；
        //          相关表（SEQCTRLTICKET）经 OnlineModifyLog 新增顺控票 -> configReloads 递增为 1。
        {
            arp::operate::OnlineModifyLog modLog(&db);
            arp::operate::OnlineModifyRequest unReq;
            unReq.summary = QStringLiteral("修改无关用户表");
            unReq.modifyUser = QStringLiteral("tester");
            unReq.saveUser = QStringLiteral("tester");
            unReq.changes.append(
                arp::operate::OnlineModifyChange::update(QStringLiteral("CFGSYSUSER"), 1));
            qint64 ver1 = 0;
            check(modLog.commit(unReq, &ver1, &err) && ver1 > 0,
                  "SEAM-03: commit OnlineModifyLog for unrelated CFGSYSUSER");
            rtdb.publishConfigVersion(ver1);
            runtime.tick(baseUtc + 100, baseMono + 100);
            check(runtime.stats().configReloads == 0,
                  "SEAM-03: unrelated table modification does NOT trigger SeqRuntime DB reload");

            arp::operate::OnlineModifyRequest seqReq;
            seqReq.summary = QStringLiteral("新增顺控票12");
            seqReq.modifyUser = QStringLiteral("tester");
            seqReq.saveUser = QStringLiteral("tester");
            seqReq.changes.append(
                arp::operate::OnlineModifyChange::insert(QStringLiteral("SEQCTRLTICKET"), 12));
            seqReq.changes.append(
                arp::operate::OnlineModifyChange::insert(QStringLiteral("SEQCTRLTICKETITEM"), 1201));
            qint64 ver2 = 0;
            check(
                modLog.commit(
                    seqReq,
                    [&](QString *applyErr) {
                        return db.exec(
                                   QStringLiteral("INSERT INTO SEQCTRLTICKET(SEQCTRLTICKETID, "
                                                  "SEQCTRLTICKETNAME, DEVSTATUSGROUPID, "
                                                  "SOURCEDEVSTATEID, TARGETDEVSTATEID, TICKETTYPE, "
                                                  "MULTISRCTICKETPROPERTY, SITEID, BAYID) "
                                                  "VALUES (12, '动态热加载票', 1, 101, 102, 0, 1, 1, 11)"),
                                   applyErr) &&
                               db.exec(
                                   QStringLiteral("INSERT INTO SEQCTRLTICKETITEM("
                                                  "SEQCTRLTICKETITEMID, SEQCTRLTICKETITEMDESC, "
                                                  "SEQCTRLTICKETID, SEQCTRLTICKETITEMNO, "
                                                  "DEVICEID, OPERTYPE, ADDITIONALTYPE) "
                                                  "VALUES (1201, '分101开关', 12, 1, 501, 0, 0)"),
                                   applyErr);
                    },
                    &ver2, &err) &&
                    ver2 > ver1,
                "SEAM-03: commit OnlineModifyLog for SEQCTRLTICKET");
            rtdb.publishConfigVersion(ver2);
            runtime.tick(baseUtc + 200, baseMono + 200);
            check(runtime.stats().configReloads == 1 && runtime.ticketCount() == 2,
                  "SEAM-03: SEQCTRLTICKET modification triggers ConfigWatch reload and loads "
                  "ticket 12");
        }

        // SEQ-07（RPC 参数校验与主备角色门禁）：主机拒绝 skipSourceCheck=true / useSbo=false / 越界参数。
        {
            QJsonObject badSkip;
            badSkip.insert(QStringLiteral("cmd"), QStringLiteral("start"));
            badSkip.insert(QStringLiteral("ticketId"), 10);
            badSkip.insert(QStringLiteral("skipSourceCheck"), true);
            check(!runtime.handleLocalJson(badSkip, baseUtc + 300, baseMono + 300)
                       .value(QStringLiteral("ok"))
                       .toBool(true),
                  "SEQ-07: local RPC rejects skipSourceCheck=true");

            QJsonObject badSbo;
            badSbo.insert(QStringLiteral("cmd"), QStringLiteral("start"));
            badSbo.insert(QStringLiteral("ticketId"), 10);
            badSbo.insert(QStringLiteral("useSbo"), false);
            check(!runtime.handleLocalJson(badSbo, baseUtc + 310, baseMono + 310)
                       .value(QStringLiteral("ok"))
                       .toBool(true),
                  "SEQ-07: local RPC rejects useSbo=false");

            QJsonObject badSg;
            badSg.insert(QStringLiteral("cmd"), QStringLiteral("switch_sg"));
            badSg.insert(QStringLiteral("signalId"), 601);
            badSg.insert(QStringLiteral("targetGroup"), 300);
            check(!runtime.handleLocalJson(badSg, baseUtc + 320, baseMono + 320)
                       .value(QStringLiteral("ok"))
                       .toBool(true),
                  "SEQ-07: local RPC rejects out-of-range targetGroup=300");

            // 切至备机角色后，proceed/confirm/pause/resume/abort 均必须拒绝。
            rtdb.setNodeRole(arp::rtdb::NodeRoleStandby);
            const char *ctrlCmds[] = {"proceed", "confirm", "pause", "resume", "abort"};
            bool allStandbyRejected = true;
            for (int c = 0; c < 5; ++c) {
                QJsonObject cReq;
                cReq.insert(QStringLiteral("cmd"), QString::fromLatin1(ctrlCmds[c]));
                if (runtime.handleLocalJson(cReq, baseUtc + 330 + c, baseMono + 330 + c)
                        .value(QStringLiteral("ok"))
                        .toBool(true)) {
                    allStandbyRejected = false;
                }
            }
            check(allStandbyRejected,
                  "SEQ-07: standby role rejects proceed/confirm/pause/resume/abort on local RPC");
            rtdb.setNodeRole(arp::rtdb::NodeRoleMaster);
        }

        // SEQ-07（控制结果队列溢出 lost > 0 故障安全中止）：
        // 启动票 12 下发第 1 步 Select 后，连续写入 >4 条无关 ControlResult 撑爆容量为 4 的环形队列，
        // tick() 检测到 lost > 0 且在途控制仍未结案时必须自动 abort 并补发 Cancel 撤选！
        {
            QJsonObject startReq;
            startReq.insert(QStringLiteral("cmd"), QStringLiteral("start"));
            startReq.insert(QStringLiteral("ticketId"), 12);
            startReq.insert(QStringLiteral("operator"), QStringLiteral("操作员甲"));
            startReq.insert(QStringLiteral("supervisor"), QStringLiteral("监护员乙"));
            check(runtime.handleLocalJson(startReq, baseUtc + 400, baseMono + 400)
                      .value(QStringLiteral("ok"))
                      .toBool(false),
                  "SEQ-07: start ticket 12 for controlResultQueue overflow test");
            runtime.tick(baseUtc + 450, baseMono + 450);
            arp::rtdb::CommandValue selCmd = arp::rtdb::CommandValue::empty();
            check(rtdb.popCommand(&selCmd) &&
                      selCmd.controlStep == arp::scada::control_phase::Selected,
                  "SEQ-07: ticket 12 dispatched Select command");

            for (int k = 0; k < 4; ++k) {
                arp::rtdb::ControlResult noise = arp::rtdb::ControlResult::empty();
                noise.CTRLSIGNALID = 9999;
                noise.requestId = 800000 + k;
                noise.source = arp::rtdb::ControlResultSourceScada;
                noise.resultCode = arp::scada::control_result::Success;
                rtdb.writeControlResult(noise);
            }
            arp::rtdb::ControlResult popped = arp::rtdb::ControlResult::empty();
            while (rtdb.popControlResult(&popped)) {
            }
            for (int k = 4; k < 8; ++k) {
                arp::rtdb::ControlResult noise = arp::rtdb::ControlResult::empty();
                noise.CTRLSIGNALID = 9999;
                noise.requestId = 800000 + k;
                noise.source = arp::rtdb::ControlResultSourceScada;
                noise.resultCode = arp::scada::control_result::Success;
                rtdb.writeControlResult(noise);
            }
            runtime.tick(baseUtc + 500, baseMono + 500);
            QJsonObject stQuery;
            stQuery.insert(QStringLiteral("cmd"), QStringLiteral("status"));
            const QJsonObject stResp =
                runtime.handleLocalJson(stQuery, baseUtc + 510, baseMono + 510);
            arp::rtdb::CommandValue cancelCmd = arp::rtdb::CommandValue::empty();
            const bool sentCancel = rtdb.popCommand(&cancelCmd) &&
                                    cancelCmd.controlStep == arp::scada::control_phase::Cancel;
            check(runtime.stats().controlResultsLost > 0 &&
                      stResp.value(QStringLiteral("state")).toString() ==
                          QStringLiteral("aborted") &&
                      sentCancel,
                  "SEQ-07: controlResultQueue overflow (lost>0) fail-safe aborts pending control "
                  "and dispatches Cancel");
        }

        runtime.stop();
        rtdb.close();
    }

    db.close();
    std::printf("%s: passed=%d failed=%d\n", kProgramName, g_passed, g_failed);
    return g_failed == 0 ? arp::core::kExitOk : arp::core::kExitFailure;
}
