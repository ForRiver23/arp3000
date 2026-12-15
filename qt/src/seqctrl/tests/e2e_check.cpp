// arp_seqctrl_e2e_check：多进程端到端顺控与 IEC 61850 定值区切换集成自检：
//   1. arp_service --module arp_mod_seqctrl 的离线 --validate 与 --list-tickets 均通过；
//   2. 真实三进程（arp_mod_rtdbmng + arp_mod_scada + arp_mod_seqctrl）协同运行：
//      - 本机 JSON RPC 预演拦截违序带负荷拉刀闸票（一体化
//      CFGWFRULE），放行先分开关后分刀闸+切定值区票；
//      - start_state 按设备态自动匹配并启动顺控票，经真实 arp_scada 通道完成：
//          第 1 步：断路器 SBO 分闸 + 双确认（开关分位 + 电流归零）；
//          第 2 步：刀闸 SBO 分闸（现场一体化五防实时重算通过）；
//          第 3 步：IEC 61850 保护定值区切换至 2 区 —— 由真实 arp::protocol::Iec61850ClientSession
//                  执行 MMS Read($NumOfSG=8) -> Write($ActSG=2) -> Read($ActSG=2) 读回返校！
//      - 核对 SQLite：HTRLYSETTINGLOG 写入 DEFGROUP=2，HTOPERATIONLOG 与 HTVQCLOG 均真实落盘；
//   3. 实时异常中止：执行中故障遥信置 1（触发 ERROREXPID），arp_mod_seqctrl
//   立即中止并不发后续步骤；
//   4. 虚装置队列共存：同时入队无关 AGVC 虚点(8001)与顺控触发虚点(9001)，seqctrl 仅消费 9001 并保留
//   8001；
//   5. 双机 --redundant 备机安全闭锁：未获主机租约的备机拒绝 JSON RPC start 与 switch_sg。

#include "arp/core/cli.h"
#include "arp/core/process_stop.h"
#include "arp/core/service_launch.h"
#include "arp/core/text.h"
#include "arp/db/database.h"
#include "arp/protocol/iec61850_session.h"
#include "arp/protocol/mms_pdu.h"
#include "arp/protocol/osi_tpkt.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/records.h"
#include "arp/seqctrl/seq_runtime.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QProcess>
#include <QtCore/QRandomGenerator>
#include <QtCore/QTemporaryDir>
#include <QtCore/QThread>

#include <cstdio>
#include <string>
#include <vector>

namespace {

const char kProgramName[] = "arp_seqctrl_e2e_check";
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
        std::fprintf(stderr, "%s: SQL ERROR: %s\n", kProgramName, err.toUtf8().constData());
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

bool waitForOutputToken(QProcess *proc, const QByteArray &token, int timeoutMs, QByteArray *buf) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        if (proc->waitForReadyRead(100)) {
            buf->append(proc->readAll());
        }
        if (buf->contains(token)) {
            return true;
        }
        if (proc->state() == QProcess::NotRunning) {
            buf->append(proc->readAll());
            return buf->contains(token);
        }
    }
    return false;
}

void stopProc(QProcess *proc) {
    if (proc == nullptr || proc->state() == QProcess::NotRunning) {
        return;
    }
    if (!arp::core::requestGracefulStop(proc) || !proc->waitForFinished(5000)) {
        proc->kill();
        proc->waitForFinished(5000);
    }
}

// 用真实 arp::protocol::Iec61850ClientSession 建立与模拟 IED 的关联态（用于驱动真实 SGCB MMS
// 报文）。
void establishReal61850Session(arp::protocol::Iec61850ClientSession *session) {
    using namespace arp::protocol;
    CommPortLink link;
    link.IFOPENED = 1;
    link.PORTTYPE = CommPortTypeNetwork;
    link.net.PARANETPORT = 102;
    session->setCommPort(link);

    Iec61850SessionConfig cfg;
    cfg.iedName = QStringLiteral("IED1");
    cfg.keepaliveIntervalMs = 30000;
    cfg.requestTimeoutMs = 3000;
    session->setConfig(cfg);

    const OsiAddressParams osi;
    session->notePathUp(NetSideA, 100);
    session->feed(encodeTpkt(encodeCotpCc(osi, 1, 2)), 110, NetSideA);
    QVector<QByteArray> out;
    QVector<int> sides;
    session->takeOutgoing(&out, &sides);
    const QByteArray aare = encodeOsiAssociateResponse(osi, encodeMmsInitiateResponse(), true);
    session->feed(encodeTpkt(encodeCotpDt(aare, true)), 120, NetSideA);
    session->takeOutgoing(&out, &sides);
}

// 在真实 Iec61850ClientSession 上以模拟 IED 响应 SGCB Select(NumOfSG=8) / Execute(Write ActSG +
// Read ActSG 返校)。
bool driveRealSgcbTransaction(arp::protocol::Iec61850ClientSession *session, qint64 sigId,
                              qint64 controlStep, double targetSgValue, quint32 *simulatedActSg,
                              qint64 *simTimeMs) {
    using namespace arp::protocol;
    const QString sgRef = QStringLiteral("IED1PROT/LLN0$SP$SGCB$ActSG");
    *simTimeMs += 100;
    if (!session->requestControl(sigId, sgRef, static_cast<int>(controlStep), true, 1,
                                 targetSgValue, 0, *simTimeMs)) {
        return false;
    }

    QVector<QByteArray> out;
    QVector<int> sides;
    session->takeOutgoing(&out, &sides);

    for (int step = 0; step < 4; ++step) {
        for (int i = 0; i < out.size(); ++i) {
            CotpPdu cotp;
            QByteArray mms;
            MmsConfirmedReqInfo req;
            if (!decodeCotp(out.at(i).mid(4), &cotp) || !decodeOsiData(cotp.payload, &mms) ||
                !decodeMmsConfirmedRequest(mms, &req)) {
                continue;
            }
            *simTimeMs += 20;
            if (req.serviceTag == MmsServiceRead &&
                req.itemId == QStringLiteral("LLN0$SP$SGCB$NumOfSG")) {
                QVector<QByteArray> vals;
                vals.append(encodeMmsUnsigned(8));
                session->feed(encodeTpkt(encodeCotpDt(
                                  encodeOsiData(encodeMmsReadResponse(req.invokeId, vals)), true)),
                              *simTimeMs, NetSideA);
            } else if (req.serviceTag == MmsServiceWrite &&
                       req.itemId == QStringLiteral("LLN0$SP$SGCB$ActSG")) {
                quint64 sgVal = 0;
                const bool ok = req.writeData.asUint64(&sgVal) && sgVal >= 1u && sgVal <= 8u;
                if (ok) {
                    *simulatedActSg = static_cast<quint32>(sgVal);
                }
                session->feed(encodeTpkt(encodeCotpDt(
                                  encodeOsiData(encodeMmsWriteResponse(req.invokeId, ok)), true)),
                              *simTimeMs, NetSideA);
            } else if (req.serviceTag == MmsServiceRead &&
                       req.itemId == QStringLiteral("LLN0$SP$SGCB$ActSG")) {
                QVector<QByteArray> vals;
                vals.append(encodeMmsUnsigned(*simulatedActSg));
                session->feed(encodeTpkt(encodeCotpDt(
                                  encodeOsiData(encodeMmsReadResponse(req.invokeId, vals)), true)),
                              *simTimeMs, NetSideA);
            }
        }
        Iec61850ControlEvent cev;
        if (session->takeControlEvent(&cev)) {
            Iec61850SgEvent sgEv;
            while (session->takeSgEvent(&sgEv)) {
            }
            return cev.success;
        }
        session->takeOutgoing(&out, &sides);
        if (out.isEmpty()) {
            break;
        }
    }
    return false;
}

void seedDatabase(arp::db::Database *db) {
    check(execSql(db, QStringLiteral(
                          "INSERT INTO SYSINFOTABLE(ID, SERVERMODE, CONTROLSTATE, ISWFEXIST, "
                          "WFTYPE, WFLOCK, OPERTIMEOUT, REMOTELOCALLOCK) "
                          "VALUES (1, 0, 0, 1, 1, 1, 30, 0)")),
          "seed SYSINFOTABLE");
    check(execSql(db, QStringLiteral("INSERT INTO CFGSITE(SITEID, SITENAME, SITETYPE) "
                                     "VALUES (1, '测试站', 1)")),
          "seed CFGSITE");
    check(
        execSql(db,
                QStringLiteral(
                    "INSERT INTO CFGBAY(BAYID, BAYNAME, SITEID, ABNORMALFLASHFLAG, BAYWFLOCKYXID) "
                    "VALUES (11, '110kV线路间隔', 1, 0, 0)")),
        "seed CFGBAY");
    check(execSql(db,
                  QStringLiteral(
                      "INSERT INTO CFGUNITMODEL(UNITMODELID, UNITMODELNAME, BHEVENTTERMINALSTART, "
                      "BHSELFTERMINALSTART, UNITTYPE, SUPPORTOPERPROP, VIRTUALFLAG, COMPANYNAME, "
                      "SERVERNAME61850) VALUES "
                      "(1, 'PCS-931', 0, 0, 1, 0, 0, 'NR', 'TEMPLATE'), "
                      "(2, '虚拟顺控装置', 0, 0, 1, 0, 1, 'NR', '')")),
          "seed CFGUNITMODEL");
    check(execSql(db, QStringLiteral(
                          "INSERT INTO RTUNITINFO(UNITID, UNITNAME, SITEID, BAYID, UNITMODELID, "
                          "UNITOPERPROP, RETURNTYPE, IEDNAME) VALUES "
                          "(10, '1#线路保护', 1, 11, 1, 0, 0, 'IED1'), "
                          "(90, '虚顺控单元', 1, 11, 2, 0, 0, '')")),
          "seed RTUNITINFO");
    check(
        execSql(db,
                QStringLiteral(
                    "INSERT INTO CFGEQUIP(EQUIPID, EQUIPNAME, BAYID, WFEQUIPSN, STATEYXID) VALUES "
                    "(101, '101断路器', 11, 101, 1001), "
                    "(102, '1011母线刀闸', 11, 102, 1002)")),
        "seed CFGEQUIP");
    check(
        execSql(
            db,
            QStringLiteral(
                "INSERT INTO RTDIGITAL(YXSIGNALID, YXSIGNALNAME, SITEID, BAYID, EQUIPID, "
                "PROPERTY, TYPE, NODEALIAID, UNITID, UNITMODELID, POINTTYPE, POINTID, "
                "ALARMFLAGOPEN, ALARMFLAGCLOSE, CALCID, ALWAYSONOFF, OPENALWAYSONOFF, "
                "CLOSEALWAYSONOFF, LINKCTRLID) VALUES "
                "(1001, '101断路器位置', 1, 11, 101, 0, 0, 1, 10, 1, 0, 1, 0, 0, 0, 0, 0, 0, 501), "
                "(1002, '1011刀闸位置', 1, 11, 102, 0, 0, 1, 10, 1, 0, 2, 0, 0, 0, 0, 0, 0, 502), "
                "(1099, '保护故障总信号', 1, 11, 101, 0, 0, 1, 10, 1, 0, 3, 0, 0, 0, 0, 0, 0, 0)")),
        "seed RTDIGITAL");
    check(
        execSql(db,
                QStringLiteral(
                    "INSERT INTO RTANALOG(YCSIGNALID, YCSIGNALNAME, SITEID, BAYID, EQUIPID, "
                    "PROPERTY, SIGNALGRADE, TYPE, NODEALIAID, UNITID, UNITMODELID, POINTID, "
                    "ALARMAVAILBLE, ALARMTOP, ALARMTOPDEATH, ALARMBOTTOM, ALARMBOTTOMDEATH, "
                    "ALARMGRADE, ALARMHITOP, ALARMHITOPDEATH, ALARMLOWBOTTOM, ALARMLOWBOTTOMDEATH, "
                    "ALARMCHANGEVALUE, PTORCT, TIMESPARA, ADDPARA, SIGUNITNAMEID, SENSITY, "
                    "CALCID, STOREMODE, LINKCTRLID, SCALE, SCOPE, YCMAXVALUE) VALUES "
                    "(2001, '线路电流', 1, 11, 101, 0, 0, 0, 1, 10, 1, 1, "
                    "0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1, 0, 1000)")),
        "seed RTANALOG");
    check(execSql(db,
                  QStringLiteral(
                      "INSERT INTO RTCONTROL(CTRLSIGNALID, CTRLSIGNALNAME, SITEID, BAYID, EQUIPID, "
                      "NODEALIAID, UNITID, UNITMODELID, CLOSEPOINTID, TRIPPOINTID, STOPPOINTID, "
                      "CONTROLTYPE, CONDITIONEXPID, CLOSESEQINNODE, TRIPSEQINNODE, NEEDCHECKSTATE, "
                      "NEEDWFCHECK, YKALLOWSTOP, TRIPRULEID, MMSVARNAME) VALUES "
                      "(501, '101断路器遥控', 1, 11, 101, 1, 10, 1, 1, 1, 0, 1, 0, 1, 1, 0, 1, 0, "
                      "0, 'TEMPLATEPROT/CSWI1$CO$Pos'), "
                      "(502, '1011刀闸遥控', 1, 11, 102, 1, 10, 1, 2, 2, 0, 1, 0, 2, 2, 0, 1, 0, "
                      "100, 'TEMPLATEPROT/CSWI2$CO$Pos'), "
                      "(9001, '虚顺控触发遥控', 1, 11, 101, 1, 90, 2, 1, 1, 0, 0, 0, 1, 1, 0, 0, "
                      "0, 0, '')")),
          "seed RTCONTROL");
    check(execSql(db, QStringLiteral(
                          "INSERT INTO ARPSET(YSSIGNALID, YSSIGNALNAME, SITEID, BAYID, EQUIPID, "
                          "CHANNELTYPE, NODEALIAID, UNITLOGICID, UNITID, UNITMODELID, CPUADR, "
                          "SEQINNODE, POINTID, MMSVARNAME) VALUES "
                          "(601, '1#保护定值区', 1, 11, 101, 0, 1, 1, 10, 1, 0, 1, 1, "
                          "'TEMPLATEPROT/LLN0$SP$SGCB$ActSG'), "
                          "(8001, 'AGVC虚目标', 1, 11, 101, 0, 1, 1, 90, 2, 0, 2, 2, '')")),
          "seed ARPSET");
    check(execSql(db, QStringLiteral(
                          "INSERT INTO SGCBTABLE61850(ID, DEVICEID, LDNAME, SGCBNAME, MODELID) "
                          "VALUES (1, 10, 'TEMPLATEPROT', 'LLN0$SP$SGCB', 1)")),
          "seed SGCBTABLE61850");
    check(
        execSql(db,
                QStringLiteral(
                    "INSERT INTO CFGWFRULE(ID, RULEID, SITEID, WFEQUIPSN, RULETYPE, WFEXP, VALID) "
                    "VALUES (1, 100, 1, 102, 0, 'NEED(EQ(yx(1001), 0), 21)', 1)")),
        "seed CFGWFRULE");
    check(
        execSql(db,
                QStringLiteral(
                    "INSERT INTO CFGWFRULEWARNINGTYPE(ID, WARNINGTYPEID, WARNINGCODE, WARNINGINFO) "
                    "VALUES (1, 21, 21, '禁止带负荷拉隔离开关')")),
        "seed CFGWFRULEWARNINGTYPE");
    check(execSql(db, QStringLiteral(
                          "INSERT INTO RTSCRIPTEXPRESSINFO(SCRIPTID, SCRIPTTYPE, SCRIPTEXP) VALUES "
                          "(1, 1, 'yx(1001) == 1 and yx(1002) == 1'), "
                          "(2, 1, 'yx(1001) == 0 and yx(1002) == 0'), "
                          "(3, 1, 'EQ(yx(1001), 0) and yc(2001) < 5.0'), "
                          "(4, 1, 'EQ(yx(1002), 0)'), "
                          "(9, 1, 'EQ(yx(1099), 1)')")),
          "seed RTSCRIPTEXPRESSINFO");
    check(execSql(db, QStringLiteral("INSERT INTO SEQDEVSTATUSGROUP(DEVSTATUSGROUPID, "
                                     "DEVSTATUSGROUPNAME, LINKUNITID, SITEID, BAYID) "
                                     "VALUES (1, '110kV线路状态组', 10, 1, 11)")),
          "seed SEQDEVSTATUSGROUP");
    check(execSql(db,
                  QStringLiteral("INSERT INTO SEQDEVSTATUS(DEVSTATUSID, DEVSTATUSNAME, "
                                 "DEVSTATUSGROUPID, DEVSTATUSINGROUPNO, DEVSTATUSFORMULAID) VALUES "
                                 "(101, '运行', 1, 1, 1), (102, '冷备用', 1, 2, 2)")),
          "seed SEQDEVSTATUS");
    // 票 10：运行 -> 冷备用（分开关 -> 分刀闸 -> 切保护定值区2区），同时绑定 LINKSEQYKID=9001。
    check(execSql(
              db,
              QStringLiteral(
                  "INSERT INTO SEQCTRLTICKET(SEQCTRLTICKETID, SEQCTRLTICKETNAME, DEVSTATUSGROUPID, "
                  "SOURCEDEVSTATEID, TARGETDEVSTATEID, ERROREXPID, TICKETTYPE, OVERTIME, "
                  "SITEID, BAYID, LINKSEQYKID) "
                  "VALUES (10, '运行转冷备用含定值区', 1, 101, 102, 9, 0, 60, 1, 11, 9001)")),
          "seed ticket 10");
    check(
        execSql(db, QStringLiteral(
                        "INSERT INTO SEQCTRLTICKETITEM(SEQCTRLTICKETITEMID, SEQCTRLTICKETITEMDESC, "
                        "SEQCTRLTICKETID, SEQCTRLTICKETITEMNO, CONFIRMCONDITIONID, DEVICEID, "
                        "OPERTYPE, ADDITIONALTYPE, AFFIRMTIME) VALUES "
                        "(1001, '分101断路器', 10, 1, 3, 501, 0, 0, 15), "
                        "(1002, '分1011刀闸', 10, 2, 4, 502, 0, 0, 15)")),
        "seed ticket 10 control items");
    check(execSql(db, QStringLiteral(
                          "INSERT INTO SEQCTRLTICKETITEM(SEQCTRLTICKETITEMID, "
                          "SEQCTRLTICKETITEMDESC, SEQCTRLTICKETID, SEQCTRLTICKETITEMNO, DEVICEID, "
                          "OPERTYPE, STATUSBEFOREOPER, ADDITIONALINFO, ADDITIONALTYPE) "
                          "VALUES (1003, '切1#保护至2区定值', 10, 3, 601, 2, 1, 'sg=2', 4)")),
          "seed ticket 10 sg item");

    // 票 20：违序票（先拉刀闸）。
    check(execSql(
              db,
              QStringLiteral(
                  "INSERT INTO SEQCTRLTICKET(SEQCTRLTICKETID, SEQCTRLTICKETNAME, DEVSTATUSGROUPID, "
                  "SOURCEDEVSTATEID, TARGETDEVSTATEID, ERROREXPID, TICKETTYPE, OVERTIME, "
                  "SITEID, BAYID) "
                  "VALUES (20, '违序拉刀闸票', 1, 101, 102, 9, 0, 60, 1, 11)")),
          "seed ticket 20");
    check(
        execSql(db, QStringLiteral(
                        "INSERT INTO SEQCTRLTICKETITEM(SEQCTRLTICKETITEMID, SEQCTRLTICKETITEMDESC, "
                        "SEQCTRLTICKETID, SEQCTRLTICKETITEMNO, DEVICEID, OPERTYPE, ADDITIONALTYPE) "
                        "VALUES (2001, '违序拉1011刀闸', 20, 1, 502, 0, 0)")),
        "seed ticket 20 item");

    // 票 11：含 5 秒延时用于异常中止验证（MULTISRCTICKETPROPERTY=1 允许任意起始态启动）。
    check(execSql(
              db,
              QStringLiteral(
                  "INSERT INTO SEQCTRLTICKET(SEQCTRLTICKETID, SEQCTRLTICKETNAME, DEVSTATUSGROUPID, "
                  "SOURCEDEVSTATEID, TARGETDEVSTATEID, ERROREXPID, TICKETTYPE, OVERTIME, "
                  "SITEID, BAYID, MULTISRCTICKETPROPERTY) "
                  "VALUES (11, '异常中止验证票', 1, 0, 0, 9, 0, 60, 1, 11, 1)")),
          "seed ticket 11");
    check(
        execSql(db, QStringLiteral(
                        "INSERT INTO SEQCTRLTICKETITEM(SEQCTRLTICKETITEMID, SEQCTRLTICKETITEMDESC, "
                        "SEQCTRLTICKETID, SEQCTRLTICKETITEMNO, DELAYTIME, ADDITIONALTYPE) "
                        "VALUES (1101, '延时5秒', 11, 1, 5, 2)")),
        "seed ticket 11 delay item");
    check(
        execSql(db, QStringLiteral(
                        "INSERT INTO SEQCTRLTICKETITEM(SEQCTRLTICKETITEMID, SEQCTRLTICKETITEMDESC, "
                        "SEQCTRLTICKETID, SEQCTRLTICKETITEMNO, DEVICEID, OPERTYPE, ADDITIONALTYPE) "
                        "VALUES (1102, '不应执行的遥控', 11, 2, 501, 0, 0)")),
        "seed ticket 11 control item");
}

void writeYx(arp::rtdb::RtdbMng *rtdb, qint64 id, double v) {
    arp::rtdb::DigitalValue dv = arp::rtdb::DigitalValue::empty();
    dv.YXSIGNALID = id;
    dv.REALVALUE = v;
    dv.STATUS = 0;
    dv.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    rtdb->updateYxImage(dv);
}

void writeYc(arp::rtdb::RtdbMng *rtdb, qint64 id, double v) {
    arp::rtdb::AnalogValue av = arp::rtdb::AnalogValue::empty();
    av.YCSIGNALID = id;
    av.REALVALUE = v;
    av.STATUS = 0;
    av.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    rtdb->updateYcImage(av);
}

}  // namespace

int main(int argc, char *argv[]) {
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);

    arp::core::Cli cli(kProgramName,
                       "用法：arp_seqctrl_e2e_check <arp_db_sqlite> <01_schema.sql> "
                       "<arp_mod_rtdbmng> <arp_mod_scada> <arp_mod_seqctrl>");
    int exitCode = arp::core::kExitOk;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }

    const std::vector<std::string> &pos = cli.positional();
    if (pos.size() < 5) {
        std::fprintf(stderr, "%s: need 5 positional arguments\n", kProgramName);
        return arp::core::kExitUsage;
    }

    QTemporaryDir tempDir;
    check(tempDir.isValid(), "QTemporaryDir valid");

    const QString driverPath = QString::fromStdString(pos[0]);
    const QString schemaPath = QString::fromStdString(pos[1]);
    const QString rtdbModule = QString::fromStdString(pos[2]);
    const QString scadaModule = QString::fromStdString(pos[3]);
    const QString seqModule = QString::fromStdString(pos[4]);

    const QString iniPath = QDir(tempDir.path()).filePath(QStringLiteral("seq_e2e.ini"));
    {
        QFile f(iniPath);
        check(f.open(QIODevice::WriteOnly | QIODevice::Text), "create sqlite ini");
        QByteArray content;
        content += "driver=sqlite\nlibrary=" + driverPath.toUtf8() + "\nhost=\nport=0\n";
        content +=
            "database=" + QDir(tempDir.path()).filePath(QStringLiteral("seq_e2e.db")).toUtf8() +
            "\nuser=\n";
        f.write(content);
    }

    {
        arp::db::Database db;
        QString err;
        int stmts = 0;
        check(db.loadFromIni(iniPath, &err) && db.open(&err) &&
                  db.execScript(schemaPath, &stmts, &err),
              "initialize SQLite 140-table schema");
        seedDatabase(&db);
        db.close();
    }

    // 1. 离线 CLI --validate 与 --list-tickets 自检。
    {
        QString prog;
        QStringList args;
        arp::core::resolveServiceLaunch(seqModule,
                                        QStringList() << QStringLiteral("--validate")
                                                      << QStringLiteral("--db-config") << iniPath,
                                        &prog, &args);
        QProcess proc;
        proc.setProcessChannelMode(QProcess::MergedChannels);
        proc.start(prog, args);
        check(proc.waitForFinished(15000) && proc.exitCode() == 0,
              "arp_mod_seqctrl --validate exits 0");
        const QByteArray out = proc.readAll();
        check(out.contains("OK groups=1") && out.contains("tickets=3") && out.contains("sgcbs=1"),
              "arp_mod_seqctrl --validate prints catalog summary");
    }
    {
        QString prog;
        QStringList args;
        arp::core::resolveServiceLaunch(seqModule,
                                        QStringList() << QStringLiteral("--list-tickets")
                                                      << QStringLiteral("--db-config") << iniPath,
                                        &prog, &args);
        QProcess proc;
        proc.setProcessChannelMode(QProcess::MergedChannels);
        proc.start(prog, args);
        check(proc.waitForFinished(15000) && proc.exitCode() == 0,
              "arp_mod_seqctrl --list-tickets exits 0");
        const QByteArray out = proc.readAll();
        check(out.contains("TICKET id=10") && out.contains("SGCB unit=10 ") &&
                  out.contains("ref=IED1PROT/LLN0$SP$SGCB"),
              "arp_mod_seqctrl --list-tickets prints tickets and resolved SGCB ref");
    }

    // 2. 启动真实三进程：arp_mod_rtdbmng + arp_mod_scada + arp_mod_seqctrl。
    const quint32 randTag = QRandomGenerator::global()->generate() & 0xFFFFu;
    const QString instance =
        QStringLiteral("seq_e2e_%1_%2").arg(QCoreApplication::applicationPid()).arg(randTag);
    const QString ctlSock = QStringLiteral("arp3000.%1.seqctrl").arg(instance);

    QProcess rtdbProc;
    rtdbProc.setProcessChannelMode(QProcess::MergedChannels);
    arp::core::prepareGracefulStop(&rtdbProc);
    {
        QString prog;
        QStringList args;
        arp::core::resolveServiceLaunch(rtdbModule,
                                        QStringList()
                                            << QStringLiteral("--instance") << instance
                                            << QStringLiteral("--analog") << QStringLiteral("64")
                                            << QStringLiteral("--digital") << QStringLiteral("64")
                                            << QStringLiteral("--power") << QStringLiteral("16"),
                                        &prog, &args);
        rtdbProc.start(prog, args);
        QByteArray out;
        check(rtdbProc.waitForStarted(10000) &&
                  waitForOutputToken(&rtdbProc, QByteArrayLiteral("ARP_READY"), 15000, &out),
              "arp_mod_rtdbmng started and printed ARP_READY");
    }

    QProcess scadaProc;
    scadaProc.setProcessChannelMode(QProcess::MergedChannels);
    arp::core::prepareGracefulStop(&scadaProc);
    {
        QString prog;
        QStringList args;
        arp::core::resolveServiceLaunch(scadaModule,
                                        QStringList() << QStringLiteral("--instance") << instance
                                                      << QStringLiteral("--db-config") << iniPath,
                                        &prog, &args);
        scadaProc.start(prog, args);
        QByteArray out;
        check(scadaProc.waitForStarted(10000) &&
                  waitForOutputToken(&scadaProc, QByteArrayLiteral("ARP_READY"), 15000, &out),
              "arp_mod_scada started and printed ARP_READY");
    }

    // 附着实时库并写入初始现场状态：运行态（101断路器=1、1011刀闸=1、线路电流=120A、故障=0）。
    arp::rtdb::RtdbMng &rtdb = arp::rtdb::RtdbMng::instance();
    check(rtdb.attachShared(instance.toStdString()) == arp::rtdb::kOk,
          "test harness attached shared RTDB");
    writeYx(&rtdb, 1001, 1.0);
    writeYx(&rtdb, 1002, 1.0);
    writeYx(&rtdb, 1099, 0.0);
    writeYc(&rtdb, 2001, 120.0);

    QProcess seqProc;
    seqProc.setProcessChannelMode(QProcess::MergedChannels);
    arp::core::prepareGracefulStop(&seqProc);
    {
        QString prog;
        QStringList args;
        arp::core::resolveServiceLaunch(seqModule,
                                        QStringList()
                                            << QStringLiteral("--instance") << instance
                                            << QStringLiteral("--db-config") << iniPath
                                            << QStringLiteral("--ctl-name") << ctlSock
                                            << QStringLiteral("--tick-ms") << QStringLiteral("50"),
                                        &prog, &args);
        seqProc.start(prog, args);
        QByteArray out;
        check(seqProc.waitForStarted(10000) &&
                  waitForOutputToken(&seqProc, QByteArrayLiteral("ARP_READY"), 15000, &out),
              "arp_mod_seqctrl started and printed ARP_READY");
    }

    // 3. JSON RPC 查态与模拟预演（违序票 20 拒绝，正确票 10 通过）。
    QJsonObject resp;
    QString err;
    {
        QJsonObject req;
        req.insert(QStringLiteral("cmd"), QStringLiteral("list"));
        check(arp::seqctrl::SeqRuntime::sendLocalCommand(ctlSock, req, &resp, &err) &&
                  resp.value(QStringLiteral("ok")).toBool(false),
              "JSON RPC list succeeds");
        const QJsonArray groups = resp.value(QStringLiteral("groups")).toArray();
        check(groups.size() == 1 &&
                  groups.at(0).toObject().value(QStringLiteral("currentStateNo")).toInt() == 1,
              "list reports group 1 in running state (no=1)");
    }
    {
        QString prog;
        QStringList args;
        arp::core::resolveServiceLaunch(seqModule,
                                        QStringList() << QStringLiteral("--ctl-name") << ctlSock
                                                      << QStringLiteral("--send-cmd")
                                                      << QStringLiteral("{\"cmd\":\"status\"}"),
                                        &prog, &args);
        QProcess cliProc;
        cliProc.setProcessChannelMode(QProcess::MergedChannels);
        cliProc.start(prog, args);
        check(cliProc.waitForFinished(10000) && cliProc.exitCode() == 0,
              "arp_mod_seqctrl --send-cmd status exits 0");
        const QByteArray out = cliProc.readAll();
        check(out.contains("\"ok\":true") && out.contains("\"state\":\"idle\""),
              "arp_mod_seqctrl --send-cmd returns live JSON status");
    }
    {
        QJsonObject req;
        req.insert(QStringLiteral("cmd"), QStringLiteral("rehearse"));
        req.insert(QStringLiteral("ticketId"), 20);
        check(arp::seqctrl::SeqRuntime::sendLocalCommand(ctlSock, req, &resp, &err) &&
                  resp.value(QStringLiteral("ok")).toBool(false) &&
                  !resp.value(QStringLiteral("passed")).toBool(true),
              "JSON RPC rehearse rejects out-of-order ticket 20 via integrated WF");
    }
    {
        QJsonObject req;
        req.insert(QStringLiteral("cmd"), QStringLiteral("rehearse"));
        req.insert(QStringLiteral("ticketId"), 10);
        check(arp::seqctrl::SeqRuntime::sendLocalCommand(ctlSock, req, &resp, &err) &&
                  resp.value(QStringLiteral("ok")).toBool(false) &&
                  resp.value(QStringLiteral("passed")).toBool(false),
              "JSON RPC rehearse passes valid ticket 10");
    }

    // 4. 启动 start_state（运行->冷备用），由测试前置桩 + 真实 Iec61850ClientSession 驱动 SGCB
    // 完成全票。
    arp::protocol::ProtocolName pname;
    pname.protocolId = 61850;
    pname.protocolName = QStringLiteral("IEC 61850");
    arp::protocol::Iec61850ClientSession iecSession(pname);
    establishReal61850Session(&iecSession);
    quint32 simulatedActSg = 1u;
    qint64 sim61850Ms = 1000;
    int sgcbStepsDriven = 0;

    {
        QJsonObject req;
        req.insert(QStringLiteral("cmd"), QStringLiteral("start_state"));
        req.insert(QStringLiteral("groupId"), 1);
        req.insert(QStringLiteral("targetStateNo"), 2);
        req.insert(QStringLiteral("operator"), QStringLiteral("值班长"));
        req.insert(QStringLiteral("supervisor"), QStringLiteral("监护员"));
        check(arp::seqctrl::SeqRuntime::sendLocalCommand(ctlSock, req, &resp, &err) &&
                  resp.value(QStringLiteral("ok")).toBool(false) &&
                  resp.value(QStringLiteral("ticketId")).toInt() == 10,
              "JSON RPC start_state matches and starts ticket 10");
    }

    bool ticketCompleted = false;
    QElapsedTimer runTimer;
    runTimer.start();
    while (runTimer.elapsed() < 15000) {
        arp::rtdb::CommandValue down = arp::rtdb::CommandValue::empty();
        while (rtdb.popControlDown(&down)) {
            bool stepOk = true;
            if (down.targetKind == arp::rtdb::SetpointTargetArpSet && down.CTRLSIGNALID == 601) {
                stepOk = driveRealSgcbTransaction(&iecSession, down.CTRLSIGNALID, down.controlStep,
                                                  down.SETTINGVALUE, &simulatedActSg, &sim61850Ms);
                if (stepOk) {
                    ++sgcbStepsDriven;
                }
            }
            arp::rtdb::ControlResult cr = arp::rtdb::ControlResult::empty();
            cr.CTRLSIGNALID = down.CTRLSIGNALID;
            cr.targetKind = down.targetKind;
            cr.controlStep = down.controlStep;
            cr.resultCode =
                stepOk ? arp::scada::control_result::Success : arp::scada::control_result::Rejected;
            cr.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
            cr.source = arp::rtdb::ControlResultSourceFront;
            rtdb.writeControlResult(cr);

            // 模拟一次设备动作后的真实位置与电流变化。
            if (stepOk && down.controlStep == arp::scada::control_phase::Executing &&
                down.targetKind == arp::rtdb::SetpointTargetControl) {
                if (down.CTRLSIGNALID == 501) {
                    writeYx(&rtdb, 1001, 0.0);
                    writeYc(&rtdb, 2001, 0.0);
                } else if (down.CTRLSIGNALID == 502) {
                    writeYx(&rtdb, 1002, 0.0);
                }
            }
        }

        QJsonObject stReq;
        stReq.insert(QStringLiteral("cmd"), QStringLiteral("status"));
        if (arp::seqctrl::SeqRuntime::sendLocalCommand(ctlSock, stReq, &resp, &err) &&
            resp.value(QStringLiteral("ok")).toBool(false)) {
            const QString st = resp.value(QStringLiteral("state")).toString();
            if (st == QStringLiteral("completed")) {
                ticketCompleted = true;
                break;
            }
            if (st == QStringLiteral("failed") || st == QStringLiteral("aborted")) {
                std::fprintf(stderr, "%s: ticket ended unexpectedly: %s (%s)\n", kProgramName,
                             st.toUtf8().constData(),
                             resp.value(QStringLiteral("message")).toString().toUtf8().constData());
                break;
            }
        }
        QThread::msleep(60);
    }

    check(ticketCompleted,
          "full 3-step sequence ticket completed end-to-end through real arp_scada");
    check(sgcbStepsDriven == 2 && simulatedActSg == 2u,
          "real Iec61850ClientSession drove SGCB Select(NumOfSG) + Execute(Write/Read ActSG=2)");

    // 等待 SCADA 与 seqctrl 异步落盘后核对 SQLite 三张历史审计表。
    QThread::msleep(400);
    {
        arp::db::Database db;
        check(db.loadFromIni(iniPath, &err) && db.open(&err), "reopen SQLite for audit verify");
        check(scalar(&db,
                     QStringLiteral("SELECT COUNT(*) FROM HTRLYSETTINGLOG WHERE DEFGROUP=2")) == 1,
              "HTRLYSETTINGLOG persisted DEFGROUP=2 for protection setting-group switch");
        check(scalar(&db, QStringLiteral("SELECT COUNT(*) FROM HTOPERATIONLOG")) >= 3,
              "arp_scada persisted HTOPERATIONLOG rows for ticket steps");
        check(scalar(&db, QStringLiteral("SELECT COUNT(*) FROM HTVQCLOG")) >= 2,
              "arp_mod_seqctrl persisted HTVQCLOG audit rows");
        db.close();
    }

    // 5. 本地 JSON-RPC 监护人核验 + 异常中止公式（ERROREXPID）实时守护验证。
    {
        QJsonObject noSupReq;
        noSupReq.insert(QStringLiteral("cmd"), QStringLiteral("start"));
        noSupReq.insert(QStringLiteral("ticketId"), 11);
        check(arp::seqctrl::SeqRuntime::sendLocalCommand(ctlSock, noSupReq, &resp, &err) &&
                  !resp.value(QStringLiteral("ok")).toBool(true) &&
                  resp.value(QStringLiteral("error")).toString().contains(QStringLiteral("监护人")),
              "local RPC start without supervisor is rejected upfront when YTYKMONPERSONCHECK=1");

        QJsonObject req;
        req.insert(QStringLiteral("cmd"), QStringLiteral("start"));
        req.insert(QStringLiteral("ticketId"), 11);
        req.insert(QStringLiteral("supervisor"), QStringLiteral("监护员"));
        check(arp::seqctrl::SeqRuntime::sendLocalCommand(ctlSock, req, &resp, &err) &&
                  resp.value(QStringLiteral("ok")).toBool(false),
              "start ticket 11 for live ERROREXPID abort test");
        QThread::msleep(150);
        writeYx(&rtdb, 1099, 1.0);  // 故障总信号置 1
        bool aborted = false;
        QElapsedTimer abortTimer;
        abortTimer.start();
        while (abortTimer.elapsed() < 5000) {
            QJsonObject stReq;
            stReq.insert(QStringLiteral("cmd"), QStringLiteral("status"));
            if (arp::seqctrl::SeqRuntime::sendLocalCommand(ctlSock, stReq, &resp, &err) &&
                resp.value(QStringLiteral("state")).toString() == QStringLiteral("aborted")) {
                aborted = true;
                break;
            }
            QThread::msleep(60);
        }
        check(aborted, "live ERROREXPID immediately aborted running ticket 11");
        arp::rtdb::CommandValue stray = arp::rtdb::CommandValue::empty();
        check(!rtdb.popControlDown(&stray),
              "aborted ticket 11 did not dispatch subsequent control step");
        writeYx(&rtdb, 1099, 0.0);
    }

    // 6. 虚装置队列共存：AGVC 目标(8001)与 seqctrl 目标(9001)同队入队，seqctrl 只弹出 9001。
    {
        writeYx(&rtdb, 1001, 1.0);
        writeYx(&rtdb, 1002, 1.0);
        writeYc(&rtdb, 2001, 50.0);

        arp::rtdb::CommandValue agvcCmd = arp::rtdb::CommandValue::empty();
        agvcCmd.CTRLSIGNALID = 8001;
        agvcCmd.targetKind = arp::rtdb::SetpointTargetArpSet;
        agvcCmd.SETTINGVALUE = 25.0;
        agvcCmd.controlStep = arp::scada::control_phase::Executing;
        check(rtdb.writeVirtualDown(agvcCmd) == arp::rtdb::kOk,
              "enqueue unrelated AGVC virtual target 8001");

        arp::rtdb::CommandValue seqCmd = arp::rtdb::CommandValue::empty();
        seqCmd.CTRLSIGNALID = 9001;
        seqCmd.targetKind = arp::rtdb::SetpointTargetControl;
        seqCmd.OPERTYPE = arp::scada::oper_type::Close;
        seqCmd.controlStep = arp::scada::control_phase::Selected;
        check(rtdb.writeVirtualDown(seqCmd) == arp::rtdb::kOk,
              "enqueue seqctrl LINKSEQYKID virtual target 9001");

        QThread::msleep(250);
        // AGVC 目标 8001 必须仍在虚装置队列中等待 AGVC 消费，绝不被 seqctrl 偷弹！
        arp::rtdb::ControlTargetKey agvcKey;
        agvcKey.targetKind = arp::rtdb::SetpointTargetArpSet;
        agvcKey.targetId = 8001;
        arp::rtdb::CommandValue poppedAgvc = arp::rtdb::CommandValue::empty();
        check(rtdb.popVirtualDownForTargets(&agvcKey, 1, &poppedAgvc) &&
                  poppedAgvc.CTRLSIGNALID == 8001,
              "seqctrl left unrelated AGVC virtual command 8001 untouched in queue");
        check(rtdb.virtualDownCount() == 0,
              "seqctrl consumed its own LINKSEQYKID 9001 from virtual queue");
    }

    // 7. 双机 --redundant 备机安全闭锁（独立启动备机模式实例，无主机租约时拒绝 start /
    // switch_sg）。
    {
        const QString standbySock = QStringLiteral("arp3000.%1.seqctrl.standby").arg(instance);
        QProcess standbyProc;
        standbyProc.setProcessChannelMode(QProcess::MergedChannels);
        arp::core::prepareGracefulStop(&standbyProc);
        QString prog;
        QStringList args;
        arp::core::resolveServiceLaunch(seqModule,
                                        QStringList()
                                            << QStringLiteral("--instance") << instance
                                            << QStringLiteral("--db-config") << iniPath
                                            << QStringLiteral("--ctl-name") << standbySock
                                            << QStringLiteral("--redundant")
                                            << QStringLiteral("--tick-ms") << QStringLiteral("50"),
                                        &prog, &args);
        standbyProc.start(prog, args);
        QByteArray out;
        check(standbyProc.waitForStarted(10000) &&
                  waitForOutputToken(&standbyProc, QByteArrayLiteral("ARP_READY"), 15000, &out),
              "redundant standby arp_mod_seqctrl started");

        QJsonObject startReq;
        startReq.insert(QStringLiteral("cmd"), QStringLiteral("start"));
        startReq.insert(QStringLiteral("ticketId"), 11);
        check(arp::seqctrl::SeqRuntime::sendLocalCommand(standbySock, startReq, &resp, &err) &&
                  !resp.value(QStringLiteral("ok")).toBool(true),
              "redundant standby refuses start ticket without master lease");

        QJsonObject sgReq;
        sgReq.insert(QStringLiteral("cmd"), QStringLiteral("switch_sg"));
        sgReq.insert(QStringLiteral("signalId"), 601);
        sgReq.insert(QStringLiteral("targetGroup"), 3);
        check(arp::seqctrl::SeqRuntime::sendLocalCommand(standbySock, sgReq, &resp, &err) &&
                  !resp.value(QStringLiteral("ok")).toBool(true),
              "redundant standby refuses switch_sg without master lease");

        stopProc(&standbyProc);
    }

    rtdb.close();
    stopProc(&seqProc);
    stopProc(&scadaProc);
    stopProc(&rtdbProc);

    std::printf("%s: passed=%d failed=%d\n", kProgramName, g_passed, g_failed);
    return g_failed == 0 ? arp::core::kExitOk : arp::core::kExitFailure;
}
