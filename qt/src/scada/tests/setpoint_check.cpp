// arp_scada_setpoint_check：B1.4 端到端自检。
// 覆盖：
//   1. ScadaRuntime 进程内：RTCONTROL 与 ARPSET 同号会话隔离、ARPSET 设点范围与 CTRLTYPE=200+type、
//      CommandSourceAuto 旁路站级远方/就地但严格受挂牌硬闭锁与五防约束、虚装置判定（CFGUNITMODEL.VIRTUALFLAG）。
//   2. arp_mod_rtdbmng + arp_mod_scada 多进程端到端：
//      - 物理 ARPSET:7001 与 RTCONTROL:7001 同号共存，下发至 kQueueControlDown，HTOPERATIONLOG.CTRLTYPE=206；
//      - 虚装置（VIRTUALFLAG=1）ARPSET:8001 路由至 kQueueVirtualDown（不进 kQueueControlDown），
//        虚装置回执 ACTCON+（成功）与 ACTCON-（拒绝）均经 scada 正确回传并审计；
//      - 调度 60s 同值直控设点去重：连续 5 次 60.0 MW 均下发虚装置并回执成功，但 HTOPERATIONLOG 仅落 2 行，
//        改值 65.0 MW 后立即继续审计；
//      - CommandSourceAuto 在远方/就地闭锁下仍放行并写「自动控制（AGVC）」，挂牌后硬闭锁并推进 signGeneration 门铃。

#include "scada_config_source.h"

#include "arp/core/process_stop.h"
#include "arp/core/service_launch.h"
#include "arp/db/database.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/records.h"
#include "arp/scada/runtime.h"

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QList>
#include <QProcess>
#include <QRandomGenerator>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QThread>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>

namespace {

using arp::db::Database;
using arp::rtdb::CommandValue;
using arp::rtdb::ControlResult;
using arp::rtdb::DigitalValue;
using arp::rtdb::QueueCursor;
using arp::rtdb::RtdbMng;
using arp::rtdb::WriteStatus;
using arp::rtdb::kOk;

const char kProgramName[] = "arp_scada_setpoint_check";
const char kProgramVersion[] = "2.01beta";
const int kStartTimeoutMs = 20000;
const int kWaitMs = 12000;

int g_checks = 0;
int g_failed = 0;

void expectTrue(bool cond, const char *name)
{
    g_checks += 1;
    if (!cond) {
        std::fprintf(stderr, "%s: FAIL %s\n", kProgramName, name);
        g_failed += 1;
    }
}

void expectEq(long long actual, long long expected, const char *name)
{
    g_checks += 1;
    if (actual != expected) {
        std::fprintf(stderr, "%s: FAIL %s actual=%lld expected=%lld\n", kProgramName, name,
                     actual, expected);
        g_failed += 1;
    }
}

QString zh(const char *utf8)
{
    return QString::fromUtf8(utf8);
}

void stopScada(QProcess *proc)
{
    if (!arp::core::requestGracefulStop(proc) || !proc->waitForFinished(5000)) {
        proc->kill();
        proc->waitForFinished(5000);
    }
}

void stopHost(QProcess *host)
{
#ifndef _WIN32
    host->terminate();
    if (host->waitForFinished(5000)) {
        return;
    }
#endif
    host->kill();
    host->waitForFinished(5000);
}

bool waitForToken(QProcess *proc, const QByteArray &token, QByteArray *accum, int timeoutMs)
{
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < timeoutMs) {
        if (proc->state() == QProcess::NotRunning) {
            *accum += proc->readAll();
            return accum->contains(token);
        }
        proc->waitForReadyRead(50);
        *accum += proc->readAll();
        if (accum->contains(token)) {
            return true;
        }
    }
    return accum->contains(token);
}

bool waitUntil(const std::function<bool()> &pred, int timeoutMs)
{
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < timeoutMs) {
        if (pred()) {
            return true;
        }
        QThread::msleep(20);
    }
    return pred();
}

void writeIni(const QString &iniPath, const QString &driverPath, const QString &dbPath)
{
    QFile file(iniPath);
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        QByteArray out;
        out += "driver=sqlite\n";
        out += "library=" + driverPath.toUtf8() + "\n";
        out += "host=\nport=0\n";
        out += "database=" + dbPath.toUtf8() + "\n";
        out += "user=\n";
        file.write(out);
    }
}

struct RowSet {
    QList<QStringList> rows;
};

int onRow(void *user, int columns, const char *const *names, const char *const *values)
{
    (void)names;
    RowSet *set = static_cast<RowSet *>(user);
    QStringList row;
    for (int i = 0; i < columns; ++i) {
        row.append(values[i] != nullptr ? QString::fromUtf8(values[i]) : QString());
    }
    set->rows.append(row);
    return 0;
}

bool runQuery(Database *db, const QString &sql, QList<QStringList> *rows)
{
    RowSet set;
    QString err;
    if (!db->query(sql, onRow, &set, &err)) {
        return false;
    }
    *rows = set.rows;
    return true;
}

int countOf(Database *db, const QString &table, const QString &where)
{
    QList<QStringList> rows;
    const QString sql = QStringLiteral("SELECT COUNT(*) FROM \"%1\" WHERE %2").arg(table, where);
    if (!runQuery(db, sql, &rows) || rows.isEmpty() || rows.first().isEmpty()) {
        return -1;
    }
    return rows.first().first().toInt();
}

CommandValue makeCommand(qint64 targetKind, qint64 id, qint64 ctrlType, qint64 operType,
                         double settingValue, qint64 step, qint64 source)
{
    CommandValue cmd = CommandValue::empty();
    cmd.CTRLSIGNALID = id;
    cmd.targetKind = targetKind;
    cmd.CONTROLTYPE = ctrlType;
    cmd.OPERTYPE = operType;
    cmd.SETTINGVALUE = settingValue;
    cmd.controlStep = step;
    cmd.source = source;
    if (source == arp::rtdb::CommandSourceLocalHmi || source == arp::rtdb::CommandSourceTicket) {
        arp::rtdb::copyUtf8Field("操作员甲", cmd.operatorName, sizeof(cmd.operatorName));
        arp::rtdb::copyUtf8Field("监护人乙", cmd.supervisorName, sizeof(cmd.supervisorName));
    }
    cmd.requestId = arp::rtdb::newRequestId();
    cmd.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    return cmd;
}

bool nextOutcome(RtdbMng &db, QueueCursor *cursor, qint64 reqId, ControlResult *out)
{
    return waitUntil(
        [&]() {
            std::vector<ControlResult> batch;
            std::uint64_t lost = 0;
            db.readControlResultSince(cursor, &batch, 64, &lost);
            for (std::size_t i = 0; i < batch.size(); ++i) {
                if (batch[i].source == arp::rtdb::ControlResultSourceScada
                    && batch[i].requestId == reqId) {
                    *out = batch[i];
                    return true;
                }
            }
            return false;
        },
        kWaitMs);
}

QString reasonOf(const ControlResult &res)
{
    return QString::fromUtf8(arp::rtdb::utf8Field(res.reason, sizeof(res.reason)).c_str());
}

void testInProcessRuntime()
{
    using namespace arp::scada;
    ScadaRuntime rt;
    SysInfo sys;
    sys.OPERTIMEOUT = 15;
    sys.REMOTELOCALLOCK = 1;
    sys.REMOTELOCALYXID = 10;
    sys.ISWFEXIST = 1;
    sys.WFLOCK = 1;
    sys.YKOPERCHECK = 0;
    sys.YKMON = 0;
    sys.YTYKOPERPERSONCHECK = 0;
    sys.YTYKMONPERSONCHECK = 0;
    rt.setSysInfo(sys);
    rt.setNowMs(10000);

    RtDigital posYx;
    posYx.YXSIGNALID = 10;
    posYx.REALVALUE = yx_value::Open;  // 就地位置
    posYx.CURRENTTIMETAG = 9000;
    rt.setDigital(posYx);

    CfgUnitModel physModel;
    physModel.UNITMODELID = 1;
    physModel.VIRTUALFLAG = 0;
    CfgUnitModel virtModel;
    virtModel.UNITMODELID = 2;
    virtModel.VIRTUALFLAG = 1;
    rt.setUnitModels(QVector<CfgUnitModel>() << physModel << virtModel);

    RtUnit u1;
    u1.UNITID = 101;
    u1.UNITMODELID = 1;
    RtUnit u2;
    u2.UNITID = 102;
    u2.UNITMODELID = 2;
    rt.setUnits(QVector<RtUnit>() << u1 << u2);

    // 同号 7001：RTCONTROL 与 ARPSET 并存。
    RtControl ctrl;
    ctrl.CTRLSIGNALID = 7001;
    ctrl.CTRLSIGNALNAME = zh("物理开关7001");
    ctrl.SITEID = 1;
    ctrl.BAYID = 1;
    ctrl.EQUIPID = 1;
    ctrl.UNITID = 101;
    ctrl.UNITMODELID = 1;
    ctrl.CONTROLTYPE = control_type::SinglePoint;
    ctrl.NEEDWFCHECK = 1;
    rt.setControl(ctrl);

    ArpSet physSp;
    physSp.YSSIGNALID = 7001;
    physSp.YSSIGNALNAME = zh("物理遥设7001");
    physSp.SITEID = 1;
    physSp.BAYID = 1;
    physSp.EQUIPID = 1;
    physSp.UNITID = 101;
    physSp.UNITMODELID = 1;
    rt.setSetpoint(physSp);

    ArpSet virtSp;
    virtSp.YSSIGNALID = 8001;
    virtSp.YSSIGNALNAME = zh("虚装置AGC目标");
    virtSp.SITEID = 1;
    virtSp.BAYID = 1;
    virtSp.EQUIPID = 2;
    virtSp.UNITID = 102;
    virtSp.UNITMODELID = 0;  // 经 UNITID -> unitToModel 间接识别虚装置
    rt.setSetpoint(virtSp);

    expectTrue(!rt.isVirtualTarget(control_target::Control, 7001), "runtime: physical RTCONTROL is not virtual");
    expectTrue(!rt.isVirtualTarget(control_target::ArpSet, 7001), "runtime: physical ARPSET is not virtual");
    expectTrue(rt.isVirtualTarget(control_target::ArpSet, 8001), "runtime: virtual ARPSET detected via unit->model");

    // 1. 同号会话隔离：同时选择 RTCONTROL:7001 与 ARPSET:7001 互不干扰。
    ControlCommand c1;
    c1.CTRLSIGNALID = 7001;
    c1.targetKind = control_target::Control;
    c1.CONTROLTYPE = control_type::SinglePoint;
    c1.OPERTYPE = oper_type::Close;
    c1.wfResult = wf_result::Passed;
    c1.source = command_source::LocalHmi;
    const HtOperationLog selCtrl = rt.select(c1);
    expectTrue(selCtrl.ok, "runtime: RTCONTROL:7001 select ok");
    expectEq(selCtrl.CTRLTYPE, control_type::SinglePoint, "runtime: RTCONTROL CTRLTYPE=0");

    ControlCommand s1;
    s1.CTRLSIGNALID = 7001;
    s1.targetKind = control_target::ArpSet;
    s1.CONTROLTYPE = control_type::SetpointFloat;
    s1.OPERTYPE = oper_type::Close;
    s1.hasOperValue = true;
    s1.OPERVALUE = 42.5;
    s1.source = command_source::LocalHmi;
    const HtOperationLog selSp = rt.select(s1);
    expectTrue(selSp.ok, "runtime: ARPSET:7001 select ok while RTCONTROL:7001 is selected");
    expectEq(selSp.CTRLTYPE, arpset_log::CtrlTypeBase + control_type::SetpointFloat,
             "runtime: ARPSET CTRLTYPE == 206");
    expectEq(rt.controlPhase(control_target::Control, 7001), control_phase::Selected,
             "runtime: RTCONTROL:7001 phase untouched");
    expectEq(rt.controlPhase(control_target::ArpSet, 7001), control_phase::Selected,
             "runtime: ARPSET:7001 phase Selected");

    // ARPSET 执行时换值拒绝，同值执行并确认，不影响 RTCONTROL:7001。
    ControlCommand s1BadVal = s1;
    s1BadVal.OPERVALUE = 99.0;
    expectTrue(!rt.execute(s1BadVal).ok, "runtime: ARPSET value mismatch rejected");
    expectTrue(rt.execute(s1).ok, "runtime: ARPSET execute ok");
    const HtOperationLog doneSp = rt.confirm(control_target::ArpSet, 7001, true);
    expectTrue(doneSp.ok, "runtime: ARPSET confirm ok");
    expectEq(doneSp.CTRLTYPE, 206, "runtime: ARPSET confirm CTRLTYPE == 206");
    expectEq(doneSp.targetKind, control_target::ArpSet, "runtime: ARPSET confirm targetKind == 1");
    expectEq(rt.controlPhase(control_target::Control, 7001), control_phase::Selected,
             "runtime: RTCONTROL:7001 still Selected after ARPSET confirmed");
    expectTrue(rt.cancel(c1).ok, "runtime: RTCONTROL:7001 cancel ok");

    // 2. ARPSET 拒绝非设点控制类型与越界值。
    ControlCommand badType = s1;
    badType.CONTROLTYPE = control_type::SinglePoint;
    expectTrue(rt.directExecute(badType).OPERATIONRESULT == zh("控制类型不一致"),
               "runtime: ARPSET rejects SinglePoint control type");
    ControlCommand badRange = s1;
    badRange.CONTROLTYPE = control_type::SetpointNormalized;
    badRange.OPERVALUE = 1.5;
    expectTrue(rt.directExecute(badRange).OPERATIONRESULT == zh("设定值超出范围"),
               "runtime: ARPSET rejects out-of-range normalized value");

    // 3. CommandSourceAuto：远方/就地投入且位置为远方/就地/不明时均放行；但挂牌与五防仍强制生效。
    posYx.REALVALUE = yx_value::Close;  // 远方位置：本站人机将被拒，但 Auto 必须放行
    rt.setDigital(posYx);
    expectTrue(!rt.directExecute(c1).ok, "runtime: LocalHmi blocked in Remote position");

    ControlCommand autoCmd = c1;
    autoCmd.source = command_source::Auto;
    autoCmd.sourceName = zh("AVC");
    autoCmd.wfResult = wf_result::Rejected;
    autoCmd.wfRuleId = 7;
    const HtOperationLog wfBlock = rt.directExecute(autoCmd);
    expectTrue(!wfBlock.ok && wfBlock.OPERATIONRESULT == zh("五防不通过"),
               "runtime: CommandSourceAuto still blocked by five-prevention");

    autoCmd.wfResult = wf_result::Passed;
    const HtOperationLog autoOk = rt.directExecute(autoCmd);
    expectTrue(autoOk.ok, "runtime: CommandSourceAuto bypasses Remote/Local when WF passed");
    expectTrue(autoOk.ORIGSTATION == zh("自动控制（AVC）"),
               "runtime: CommandSourceAuto ORIGSTATION formatted");
    expectTrue(rt.confirm(control_target::Control, 7001, true).ok,
               "runtime: CommandSourceAuto confirm ok");

    CfgSignModel m;
    m.SIGNID = 1;
    m.SIGNNAME = zh("禁止合闸");
    m.BANOBJECT = sign_ban_object::Equip;
    m.BANTYPE = sign_ban_type::Close;
    ActiveSign sig;
    sig.ID = 1;
    sig.MODELID = 1;
    sig.EQUIPID = 1;
    sig.SIGNONLINE = 1;
    rt.setSignModels(QVector<CfgSignModel>() << m);
    rt.setActiveSigns(QVector<ActiveSign>() << sig);
    const HtOperationLog signBlock = rt.directExecute(autoCmd);
    expectTrue(!signBlock.ok && signBlock.OPERATIONRESULT == zh("挂牌硬闭锁"),
               "runtime: CommandSourceAuto still hard-blocked by safety sign");
}

}  // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QString::fromLatin1(kProgramName));
    QCoreApplication::setApplicationVersion(QString::fromLatin1(kProgramVersion));

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QCoreApplication::translate("main", "arp_scada B1.4 遥设、虚装置路由与自动来源端到端自检"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addOption(QCommandLineOption(QStringLiteral("host"), QStringLiteral("arp_mod_rtdbmng"),
                                        QStringLiteral("path")));
    parser.addOption(QCommandLineOption(QStringLiteral("scada"), QStringLiteral("arp_mod_scada"),
                                        QStringLiteral("path")));
    parser.addOption(QCommandLineOption(QStringLiteral("driver"), QStringLiteral("arp_db_sqlite"),
                                        QStringLiteral("path")));
    parser.addOption(QCommandLineOption(QStringLiteral("schema"), QStringLiteral("01_schema.sql"),
                                        QStringLiteral("path")));
    parser.addOption(QCommandLineOption(QStringLiteral("fixture"), QStringLiteral("fixture.sql"),
                                        QStringLiteral("path")));
    if (!parser.parse(QCoreApplication::arguments())) {
        std::fprintf(stderr, "%s: %s\n", kProgramName, parser.errorText().toUtf8().constData());
        return 2;
    }
    if (parser.isSet(QStringLiteral("help"))) {
        const QByteArray text = parser.helpText().toUtf8();
        std::fwrite(text.constData(), 1, static_cast<std::size_t>(text.size()), stdout);
        return 0;
    }
    if (parser.isSet(QStringLiteral("version"))) {
        parser.showVersion();
    }

    // 阶段 1：进程内 ScadaRuntime 校验（不依赖子进程）。
    testInProcessRuntime();

    const QString hostPath = parser.value(QStringLiteral("host"));
    const QString scadaPath = parser.value(QStringLiteral("scada"));
    const QString driverPath = parser.value(QStringLiteral("driver"));
    const QString schemaPath = parser.value(QStringLiteral("schema"));
    const QString fixturePath = parser.value(QStringLiteral("fixture"));
    if (hostPath.isEmpty() || scadaPath.isEmpty() || driverPath.isEmpty() || schemaPath.isEmpty()
        || fixturePath.isEmpty()) {
        std::fprintf(stderr, "%s: all paths are required\n", kProgramName);
        return 2;
    }

    // 阶段 2：临时 SQLite + arp_mod_rtdbmng + arp_mod_scada 端到端校验。
    QTemporaryDir tempDir;
    expectTrue(tempDir.isValid(), "e2e: temp dir valid");
    const QString dbPath = QDir(tempDir.path()).filePath(QStringLiteral("setpoint_check.db"));
    const QString iniPath = QDir(tempDir.path()).filePath(QStringLiteral("db.ini"));
    writeIni(iniPath, driverPath, dbPath);

    Database db;
    QString err;
    if (!db.loadFromIni(iniPath, &err) || !db.open(&err)) {
        std::fprintf(stderr, "%s: cannot open db: %s\n", kProgramName, err.toUtf8().constData());
        return 1;
    }
    int stmts = 0;
    expectTrue(db.execScript(schemaPath, &stmts, &err), "e2e: schema applied");
    expectTrue(db.execScript(fixturePath, &stmts, &err), "e2e: fixture applied");

    // 插入物理装置模板（VIRTUALFLAG=0）与虚装置模板（VIRTUALFLAG=1）、虚装置 2、同号 RTCONTROL:7001 / ARPSET:7001、
    // 虚装置 ARPSET:8001，并开启远方/就地闭锁（位置遥信 1）。
    const QStringList seedSqls = QStringList()
        << QStringLiteral(
               "INSERT INTO \"CFGUNITMODEL\" (\"UNITMODELID\", \"UNITMODELNAME\", "
               "\"BHEVENTTERMINALSTART\", \"BHSELFTERMINALSTART\", \"UNITTYPE\", "
               "\"SUPPORTOPERPROP\", \"VIRTUALFLAG\", \"COMPANYNAME\") VALUES "
               "(1, '物理测控', 0, 0, 1, 0, 0, 'TEST')")
        << QStringLiteral(
               "INSERT INTO \"CFGUNITMODEL\" (\"UNITMODELID\", \"UNITMODELNAME\", "
               "\"BHEVENTTERMINALSTART\", \"BHSELFTERMINALSTART\", \"UNITTYPE\", "
               "\"SUPPORTOPERPROP\", \"VIRTUALFLAG\", \"COMPANYNAME\") VALUES "
               "(2, '后台AGVC', 0, 0, 1, 0, 1, 'TEST')")
        << QStringLiteral(
               "INSERT INTO \"RTUNITINFO\" (\"UNITID\", \"UNITNAME\", \"SITEID\", \"UNITMODELID\", "
               "\"UNITOPERPROP\", \"RETURNTYPE\") VALUES (2, '虚拟AGVC装置', 1, 2, 0, 0)")
        << QStringLiteral(
               "INSERT INTO \"RTCONTROL\" (\"CTRLSIGNALID\", \"CTRLSIGNALNAME\", \"SITEID\", "
               "\"BAYID\", \"EQUIPID\", \"NODEALIAID\", \"UNITID\", \"UNITMODELID\", "
               "\"CLOSEPOINTID\", \"TRIPPOINTID\", \"STOPPOINTID\", \"CONTROLTYPE\", "
               "\"CONDITIONEXPID\", \"CLOSESEQINNODE\", \"TRIPSEQINNODE\", \"NEEDCHECKSTATE\", "
               "\"NEEDWFCHECK\", \"YKALLOWSTOP\") VALUES "
               "(7001, '物理开关7001', 1, 1, 1, 1, 1, 1, 10, 11, 0, 0, 0, 0, 0, 0, 0, 0)")
        << QStringLiteral(
               "INSERT INTO \"ARPSET\" (\"YSSIGNALID\", \"YSSIGNALNAME\", \"SITEID\", \"BAYID\", "
               "\"EQUIPID\", \"CHANNELTYPE\", \"NODEALIAID\", \"UNITLOGICID\", \"UNITID\", "
               "\"UNITMODELID\", \"CPUADR\", \"SEQINNODE\", \"POINTID\", \"NEEDCHECKVALUE\") "
               "VALUES (7001, '物理逆变器遥设7001', 1, 1, 1, 0, 1, 0, 1, 1, 0, 1, 2001, 1)")
        << QStringLiteral(
               "INSERT INTO \"ARPSET\" (\"YSSIGNALID\", \"YSSIGNALNAME\", \"SITEID\", \"BAYID\", "
               "\"EQUIPID\", \"CHANNELTYPE\", \"NODEALIAID\", \"UNITLOGICID\", \"UNITID\", "
               "\"UNITMODELID\", \"CPUADR\", \"SEQINNODE\", \"POINTID\", \"NEEDCHECKVALUE\") "
               "VALUES (8001, 'AGVC全站有功目标', 1, 1, 2, 0, 1, 0, 2, 2, 0, 1, 3001, 0)")
        << QStringLiteral(
               "INSERT INTO \"SYSINFOTABLE\" (\"SERVERMODE\", \"CONTROLSTATE\", \"OPERTIMEOUT\", "
               "\"REMOTELOCALLOCK\", \"REMOTELOCALYXID\", \"ISWFEXIST\", \"WFLOCK\") "
               "VALUES (0, 0, 15, 1, 1, 0, 0)");
    for (int i = 0; i < seedSqls.size(); ++i) {
        if (!db.exec(seedSqls.at(i), &err)) {
            std::fprintf(stderr, "%s: seed sql %d failed: %s\n", kProgramName, i,
                         err.toUtf8().constData());
            return 1;
        }
    }

    const QString instance = QStringLiteral("scada_sp_%1_%2")
        .arg(QCoreApplication::applicationPid())
        .arg(QRandomGenerator::global()->generate(), 8, 16, QLatin1Char('0'));

    QProcess host;
    host.setProcessChannelMode(QProcess::MergedChannels);
    QString hostProg;
    QStringList hostArgs;
    arp::core::resolveServiceLaunch(
        hostPath,
        QStringList() << QStringLiteral("--instance") << instance << QStringLiteral("--analog")
                      << QStringLiteral("64") << QStringLiteral("--digital") << QStringLiteral("64")
                      << QStringLiteral("--yc-queue") << QStringLiteral("64")
                      << QStringLiteral("--yx-queue") << QStringLiteral("64")
                      << QStringLiteral("--soe-queue") << QStringLiteral("64")
                      << QStringLiteral("--command-queue") << QStringLiteral("64")
                      << QStringLiteral("--control-result-queue") << QStringLiteral("64")
                      << QStringLiteral("--control-down-queue") << QStringLiteral("64")
                      << QStringLiteral("--virtual-down-queue") << QStringLiteral("64")
                      << QStringLiteral("--auto-setpoint-slots") << QStringLiteral("64")
                      << QStringLiteral("--power") << QStringLiteral("16")
                      << QStringLiteral("--db-config") << iniPath
                      << QStringLiteral("--config-poll-ms") << QStringLiteral("100"),
        &hostProg, &hostArgs);
    host.start(hostProg, hostArgs);
    QByteArray hostOut;
    if (!host.waitForStarted(kStartTimeoutMs)
        || !waitForToken(&host, "ARP_READY", &hostOut, kStartTimeoutMs)) {
        std::fprintf(stderr, "%s: host failed to start: %s\n", kProgramName, hostOut.constData());
        stopHost(&host);
        return 1;
    }

    QProcess scada;
    scada.setProcessChannelMode(QProcess::MergedChannels);
    arp::core::prepareGracefulStop(&scada);
    QString scadaProg;
    QStringList scadaArgs;
    arp::core::resolveServiceLaunch(scadaPath,
                                    QStringList() << QStringLiteral("--instance") << instance
                                                  << QStringLiteral("--db-config") << iniPath,
                                    &scadaProg, &scadaArgs);
    scada.start(scadaProg, scadaArgs);
    QByteArray scadaOut;
    if (!scada.waitForStarted(kStartTimeoutMs)
        || !waitForToken(&scada, "ARP_READY", &scadaOut, kStartTimeoutMs)) {
        std::fprintf(stderr, "%s: scada failed to start: %s\n", kProgramName, scadaOut.constData());
        stopScada(&scada);
        stopHost(&host);
        return 1;
    }

    RtdbMng &rt = RtdbMng::instance();
    expectEq(rt.attachShared(instance.toStdString()), kOk, "e2e: attach rtdb ok");

    // 把远方/就地位置遥信 1 置为就地（0）用于测试物理本地与 CommandSourceAuto；随后再切远方（1）测调度虚装置。
    expectEq(rt.writeYx(DigitalValue{1, 0.0, 0, QDateTime::currentMSecsSinceEpoch(), 0}), kOk,
             "e2e: set remote/local yx=0 (Local)");
    expectTrue(waitUntil([&]() { return rt.yxCount() == 0; }, kWaitMs), "e2e: scada drained yx");
    QThread::msleep(60);

    QueueCursor resCursor = rt.cursorAtEnd(arp::rtdb::kQueueControlResult);

    // 场景 A：物理 ARPSET:7001 走 SBO 下发到 kQueueControlDown，HTOPERATIONLOG.CTRLTYPE == 206。
    {
        CommandValue sel = makeCommand(arp::rtdb::SetpointTargetArpSet, 7001,
                                       arp::scada::control_type::SetpointFloat,
                                       arp::scada::oper_type::Close, 42.5,
                                       arp::scada::control_phase::Selected,
                                       arp::rtdb::CommandSourceLocalHmi);
        expectEq(rt.writeCommand(sel), kOk, "e2e: physical ARPSET select queued");
        CommandValue down = CommandValue::empty();
        expectTrue(waitUntil([&]() { return rt.popControlDown(&down); }, kWaitMs),
                   "e2e: physical ARPSET select routed to kQueueControlDown");
        expectEq(down.targetKind, arp::rtdb::SetpointTargetArpSet, "e2e: down targetKind == ArpSet");
        expectEq(down.CTRLSIGNALID, 7001, "e2e: down id == 7001");
        expectEq(rt.virtualDownCount(), 0, "e2e: physical ARPSET NOT in kQueueVirtualDown");

        ControlResult frontSel = ControlResult::empty();
        frontSel.CTRLSIGNALID = 7001;
        frontSel.targetKind = arp::rtdb::SetpointTargetArpSet;
        frontSel.controlStep = arp::scada::control_phase::Selected;
        frontSel.resultCode = arp::scada::control_result::Success;
        frontSel.source = arp::rtdb::ControlResultSourceFront;
        frontSel.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
        expectEq(rt.writeControlResult(frontSel), kOk, "e2e: front sel ack written");
        ControlResult out = ControlResult::empty();
        expectTrue(nextOutcome(rt, &resCursor, sel.requestId, &out)
                       && out.resultCode == arp::scada::control_result::Success
                       && out.targetKind == arp::rtdb::SetpointTargetArpSet,
                   "e2e: scada published ARPSET select Success with targetKind=ArpSet");

        CommandValue exe = makeCommand(arp::rtdb::SetpointTargetArpSet, 7001,
                                       arp::scada::control_type::SetpointFloat,
                                       arp::scada::oper_type::Close, 42.5,
                                       arp::scada::control_phase::Executing,
                                       arp::rtdb::CommandSourceLocalHmi);
        expectEq(rt.writeCommand(exe), kOk, "e2e: physical ARPSET execute queued");
        expectTrue(waitUntil([&]() { return rt.popControlDown(&down); }, kWaitMs),
                   "e2e: physical ARPSET execute routed to kQueueControlDown");

        ControlResult frontExe = frontSel;
        frontExe.controlStep = arp::scada::control_phase::Executing;
        frontExe.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
        expectEq(rt.writeControlResult(frontExe), kOk, "e2e: front exe ack written");
        expectTrue(nextOutcome(rt, &resCursor, exe.requestId, &out)
                       && out.resultCode == arp::scada::control_result::Success
                       && out.targetKind == arp::rtdb::SetpointTargetArpSet,
                   "e2e: scada published ARPSET execute Success");

        expectTrue(waitUntil(
                       [&]() {
                           return countOf(&db, QStringLiteral("HTOPERATIONLOG"),
                                          QStringLiteral("CTRLSIGID = 7001 AND CTRLTYPE = 206 "
                                                         "AND OPERATIONRESULT = '执行成功'"))
                                  >= 1;
                       },
                       kWaitMs),
                   "e2e: HTOPERATIONLOG records ARPSET with CTRLTYPE=206");
    }

    // 切到远方（1）以测试调度发往虚装置 ARPSET:8001（kQueueVirtualDown）与 60s 同值去重。
    expectEq(rt.writeYx(DigitalValue{1, 1.0, 0, QDateTime::currentMSecsSinceEpoch(), 0}), kOk,
             "e2e: set remote/local yx=1 (Remote)");
    expectTrue(waitUntil([&]() { return rt.yxCount() == 0; }, kWaitMs), "e2e: scada drained yx=1");
    QThread::msleep(60);

    // 场景 B：虚装置 ARPSET:8001 路由至 kQueueVirtualDown，ACTCON+ 与 ACTCON- 均闭环。
    {
        CommandValue vOk = makeCommand(arp::rtdb::SetpointTargetArpSet, 8001,
                                       arp::scada::control_type::SetpointFloat,
                                       arp::scada::oper_type::Close, 50.0,
                                       arp::scada::control_phase::Idle,
                                       arp::rtdb::CommandSourceDispatch);
        vOk.sourceChannel = 1;
        arp::rtdb::copyUtf8Field("省调通道", vOk.sourceName, sizeof(vOk.sourceName));
        expectEq(rt.writeCommand(vOk), kOk, "e2e: virtual ARPSET 50MW queued");

        CommandValue vDown = CommandValue::empty();
        expectTrue(waitUntil([&]() { return rt.popVirtualDown(&vDown); }, kWaitMs),
                   "e2e: virtual ARPSET routed to kQueueVirtualDown");
        expectEq(rt.controlDownCount(), 0, "e2e: virtual ARPSET NOT in kQueueControlDown");
        expectEq(vDown.targetKind, arp::rtdb::SetpointTargetArpSet, "e2e: vDown targetKind == ArpSet");
        expectEq(vDown.CTRLSIGNALID, 8001, "e2e: vDown id == 8001");

        // 虚装置回执 ACTCON+ (Success)。
        ControlResult vAck = ControlResult::empty();
        vAck.CTRLSIGNALID = 8001;
        vAck.targetKind = arp::rtdb::SetpointTargetArpSet;
        vAck.controlStep = arp::scada::control_phase::Idle;
        vAck.resultCode = arp::scada::control_result::Success;
        vAck.source = arp::rtdb::ControlResultSourceFront;
        vAck.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
        expectEq(rt.writeControlResult(vAck), kOk, "e2e: virtual stub wrote ACTCON+");
        ControlResult out = ControlResult::empty();
        expectTrue(nextOutcome(rt, &resCursor, vOk.requestId, &out)
                       && out.resultCode == arp::scada::control_result::Success,
                   "e2e: scada published virtual ACTCON+");

        // 虚装置拒收 ACTCON- (Rejected)。
        CommandValue vRej = makeCommand(arp::rtdb::SetpointTargetArpSet, 8001,
                                        arp::scada::control_type::SetpointFloat,
                                        arp::scada::oper_type::Close, 999.0,
                                        arp::scada::control_phase::Idle,
                                        arp::rtdb::CommandSourceDispatch);
        vRej.sourceChannel = 1;
        arp::rtdb::copyUtf8Field("省调通道", vRej.sourceName, sizeof(vRej.sourceName));
        expectEq(rt.writeCommand(vRej), kOk, "e2e: virtual ARPSET 999MW queued");
        expectTrue(waitUntil([&]() { return rt.popVirtualDown(&vDown); }, kWaitMs),
                   "e2e: virtual ARPSET 999MW landed in kQueueVirtualDown");
        vAck.resultCode = arp::scada::control_result::Rejected;
        vAck.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
        expectEq(rt.writeControlResult(vAck), kOk, "e2e: virtual stub wrote ACTCON-");
        expectTrue(nextOutcome(rt, &resCursor, vRej.requestId, &out)
                       && out.resultCode == arp::scada::control_result::Rejected,
                   "e2e: scada published virtual ACTCON-");
    }

    // 场景 C：调度 60 秒内重复发送 5 次同值 60.0 MW，均转发并回执成功，HTOPERATIONLOG 仅落 2 行（首条下发+确认）。
    {
        for (int i = 0; i < 5; ++i) {
            CommandValue dup = makeCommand(arp::rtdb::SetpointTargetArpSet, 8001,
                                           arp::scada::control_type::SetpointFloat,
                                           arp::scada::oper_type::Close, 60.0,
                                           arp::scada::control_phase::Idle,
                                           arp::rtdb::CommandSourceDispatch);
            dup.sourceChannel = 1;
            arp::rtdb::copyUtf8Field("省调通道", dup.sourceName, sizeof(dup.sourceName));
            expectEq(rt.writeCommand(dup), kOk, "e2e: dedup dispatch cmd queued");
            CommandValue vDown = CommandValue::empty();
            expectTrue(waitUntil([&]() { return rt.popVirtualDown(&vDown); }, kWaitMs),
                       "e2e: dedup dispatch cmd still forwarded to kQueueVirtualDown");
            ControlResult vAck = ControlResult::empty();
            vAck.CTRLSIGNALID = 8001;
            vAck.targetKind = arp::rtdb::SetpointTargetArpSet;
            vAck.controlStep = arp::scada::control_phase::Idle;
            vAck.resultCode = arp::scada::control_result::Success;
            vAck.source = arp::rtdb::ControlResultSourceFront;
            vAck.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
            expectEq(rt.writeControlResult(vAck), kOk, "e2e: dedup virtual ack written");
            ControlResult out = ControlResult::empty();
            expectTrue(nextOutcome(rt, &resCursor, dup.requestId, &out)
                           && out.resultCode == arp::scada::control_result::Success,
                       "e2e: dedup dispatch cmd still received ACTCON+");
        }
        // 再发一次变值 65.0 MW，等待其落库后检查 60.0 MW 的总行数仍严格为 2 行！
        CommandValue changed = makeCommand(arp::rtdb::SetpointTargetArpSet, 8001,
                                           arp::scada::control_type::SetpointFloat,
                                           arp::scada::oper_type::Close, 65.0,
                                           arp::scada::control_phase::Idle,
                                           arp::rtdb::CommandSourceDispatch);
        changed.sourceChannel = 1;
        arp::rtdb::copyUtf8Field("省调通道", changed.sourceName, sizeof(changed.sourceName));
        expectEq(rt.writeCommand(changed), kOk, "e2e: changed dispatch 65MW queued");
        CommandValue vDown = CommandValue::empty();
        expectTrue(waitUntil([&]() { return rt.popVirtualDown(&vDown); }, kWaitMs),
                   "e2e: changed dispatch 65MW forwarded");
        ControlResult vAck = ControlResult::empty();
        vAck.CTRLSIGNALID = 8001;
        vAck.targetKind = arp::rtdb::SetpointTargetArpSet;
        vAck.controlStep = arp::scada::control_phase::Idle;
        vAck.resultCode = arp::scada::control_result::Success;
        vAck.source = arp::rtdb::ControlResultSourceFront;
        vAck.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
        rt.writeControlResult(vAck);
        ControlResult out = ControlResult::empty();
        expectTrue(nextOutcome(rt, &resCursor, changed.requestId, &out)
                       && out.resultCode == arp::scada::control_result::Success,
                   "e2e: changed dispatch 65MW confirmed");

        expectTrue(waitUntil(
                       [&]() {
                           return countOf(&db, QStringLiteral("HTOPERATIONLOG"),
                                          QStringLiteral("CTRLSIGID = 8001 AND OPERVALUE = 65"))
                                  >= 2;
                       },
                       kWaitMs),
                   "e2e: changed 65MW audited in HTOPERATIONLOG");
        const int dupRows = countOf(&db, QStringLiteral("HTOPERATIONLOG"),
                                    QStringLiteral("CTRLSIGID = 8001 AND OPERVALUE = 60"));
        expectEq(dupRows, 2, "e2e: 5 identical 60MW dispatch setpoints deduplicated to 2 audit rows");
    }

    // 场景 D：CommandSourceAuto 在远方位置仍可操控物理开关 7001，挂牌后硬闭锁且推进 signGeneration 门铃。
    {
        CommandValue autoCmd = makeCommand(arp::rtdb::SetpointTargetControl, 7001,
                                           arp::scada::control_type::SinglePoint,
                                           arp::scada::oper_type::Close, 0.0,
                                           arp::scada::control_phase::Idle,
                                           arp::rtdb::CommandSourceAuto);
        arp::rtdb::copyUtf8Field("AGVC", autoCmd.sourceName, sizeof(autoCmd.sourceName));
        expectEq(rt.writeCommand(autoCmd), kOk, "e2e: CommandSourceAuto queued in Remote position");
        CommandValue down = CommandValue::empty();
        expectTrue(waitUntil([&]() { return rt.popControlDown(&down); }, kWaitMs),
                   "e2e: CommandSourceAuto bypassed Remote/Local and entered kQueueControlDown");
        ControlResult ack = ControlResult::empty();
        ack.CTRLSIGNALID = 7001;
        ack.targetKind = arp::rtdb::SetpointTargetControl;
        ack.controlStep = arp::scada::control_phase::Idle;
        ack.resultCode = arp::scada::control_result::Success;
        ack.source = arp::rtdb::ControlResultSourceFront;
        ack.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
        rt.writeControlResult(ack);
        ControlResult out = ControlResult::empty();
        expectTrue(nextOutcome(rt, &resCursor, autoCmd.requestId, &out)
                       && out.resultCode == arp::scada::control_result::Success,
                   "e2e: CommandSourceAuto confirmed Success");
        expectTrue(waitUntil(
                       [&]() {
                           return countOf(&db, QStringLiteral("HTOPERATIONLOG"),
                                          QStringLiteral("CTRLSIGID = 7001 AND "
                                                         "ORIGSTATION = '自动控制（AGVC）'"))
                                  >= 2;
                       },
                       kWaitMs),
                   "e2e: CommandSourceAuto ORIGSTATION audited");

        // 挂牌并检查 signGeneration 门铃递增 + 硬闭锁。
        const std::uint32_t genBefore = rt.signGeneration();
        expectTrue(db.exec(QStringLiteral(
                               "INSERT INTO \"CFGSIGNMODEL\" (\"SIGNID\", \"SIGNNAME\", "
                               "\"BANOBJECT\", \"BANTYPE\", \"ORGSIZEX\", \"ORGSIZEY\", "
                               "\"SHOWTYPE\") VALUES (701, '禁止合闸', 0, 1, 64, 32, 1)"),
                           &err)
                       && db.exec(QStringLiteral(
                                      "INSERT INTO \"HISSIGNDATA\" (\"ID\", \"MODELID\", "
                                      "\"EQUIPID\", \"POINTX\", \"POINTY\", \"SIZEX\", \"SIZEY\", "
                                      "\"CREATEPERSON\", \"CREATETIME\", \"SIGNONLINE\") VALUES "
                                      "(701, 701, 1, 0, 0, 64, 32, '检修甲', "
                                      "'2026-12-02 10:00:00', 1)"),
                                  &err),
                   "e2e: insert active safety sign");

        CommandValue autoBlocked = makeCommand(arp::rtdb::SetpointTargetControl, 7001,
                                               arp::scada::control_type::SinglePoint,
                                               arp::scada::oper_type::Close, 0.0,
                                               arp::scada::control_phase::Idle,
                                               arp::rtdb::CommandSourceAuto);
        arp::rtdb::copyUtf8Field("AGVC", autoBlocked.sourceName, sizeof(autoBlocked.sourceName));
        expectEq(rt.writeCommand(autoBlocked), kOk, "e2e: auto cmd after sign queued");
        expectTrue(nextOutcome(rt, &resCursor, autoBlocked.requestId, &out)
                       && out.resultCode == arp::scada::control_result::Rejected
                       && reasonOf(out) == zh("挂牌硬闭锁"),
                   "e2e: CommandSourceAuto hard-blocked by safety sign");
        expectTrue(rt.signGeneration() > genBefore,
                   "e2e: signGeneration doorbell bumped when safety sign changed");
    }

    // 场景 E（SEAM-01 端到端回归）：
    //   1. 启用一体化五防（ISWFEXIST=1, WFTYPE=1, WFLOCK=1）并配置 CFGWFRULE 规则 77（要求遥信 1 == 9，必不满足）
    //      绑定到 RTCONTROL:7001 的 CLOSERULEID；先摘掉场景 D 的挂牌并重启 arp_scada。
    //   2. 向实时库直接注入伪造 wfResult=Passed 的 RTCONTROL:7001 合闸命令，arp_scada 服务端独立复算规则 77 必须拦截！
    //   3. 配置 CFGBAY(1).BAYWFLOCKYXID=1（当前遥信 1 为 1），对 ARPSET:7001 下发设点必须以「间隔五防闭锁」拒绝！
    {
        stopScada(&scada);
        const QStringList seamSqls = QStringList()
            << QStringLiteral("UPDATE \"HISSIGNDATA\" SET \"SIGNONLINE\" = 0 WHERE \"ID\" = 701")
            << QStringLiteral("UPDATE \"SYSINFOTABLE\" SET \"ISWFEXIST\" = 1, \"WFTYPE\" = 1, "
                              "\"WFLOCK\" = 1, \"REMOTELOCALLOCK\" = 0")
            << QStringLiteral("UPDATE \"CFGBAY\" SET \"BAYWFLOCKYXID\" = 1 WHERE \"BAYID\" = 1")
            << QStringLiteral("UPDATE \"RTCONTROL\" SET \"NEEDWFCHECK\" = 1, \"CLOSERULEID\" = 77 "
                              "WHERE \"CTRLSIGNALID\" = 7001")
            << QStringLiteral("INSERT INTO \"CFGWFRULE\" (\"ID\", \"RULEID\", \"SITEID\", "
                              "\"WFEQUIPSN\", \"RULETYPE\", \"WFEXP\", \"VALID\") "
                              "VALUES (77, 77, 1, 'WF7001', 1, 'NEED(EQ(yx(1), 9), 5)', 1)")
            << QStringLiteral("INSERT INTO \"CFGWFRULEWARNINGTYPE\" (\"ID\", \"WARNINGTYPEID\", "
                              "\"WARNINGCODE\", \"WARNINGINFO\") "
                              "VALUES (77, 1, 5, '接地刀闸未拉开')");
        for (int i = 0; i < seamSqls.size(); ++i) {
            expectTrue(db.exec(seamSqls.at(i), &err), "e2e SEAM-01: seed sql ok");
        }

        scadaOut.clear();
        scada.start(scadaProg, scadaArgs);
        expectTrue(scada.waitForStarted(kStartTimeoutMs)
                       && waitForToken(&scada, "ARP_READY", &scadaOut, kStartTimeoutMs),
                   "e2e SEAM-01: scada restarted with WFTYPE=1 and BAYWFLOCKYXID=1");

        // 1) 间隔五防闭锁遥信 1 当前为 1 -> ARPSET:7001 遥设必须被「间隔五防闭锁」拦截！
        CommandValue spLocked = makeCommand(arp::rtdb::SetpointTargetArpSet, 7001,
                                            arp::scada::control_type::SetpointFloat,
                                            arp::scada::oper_type::Close, 25.0,
                                            arp::scada::control_phase::Selected,
                                            arp::rtdb::CommandSourceLocalHmi);
        expectEq(rt.writeCommand(spLocked), kOk, "e2e SEAM-01: ARPSET queued while bay locked");
        ControlResult out = ControlResult::empty();
        expectTrue(nextOutcome(rt, &resCursor, spLocked.requestId, &out)
                       && out.resultCode == arp::scada::control_result::Rejected
                       && reasonOf(out) == zh("间隔五防闭锁"),
                   "e2e SEAM-01: ARPSET blocked by CFGBAY.BAYWFLOCKYXID");
        expectEq(rt.controlDownCount(), 0, "e2e SEAM-01: bay-locked ARPSET not dispatched");

        // 2) 解除间隔闭锁（遥信 1 -> 0），然后注入伪造 wfResult=Passed 的 RTCONTROL:7001 合闸命令，
        //    因规则 77 要求 yx(1)==9，arp_scada 服务端独立复算必须以「五防不通过」拦截！
        expectEq(rt.writeYx(DigitalValue{1, 0.0, 0, QDateTime::currentMSecsSinceEpoch(), 0}), kOk,
                 "e2e SEAM-01: clear bay lock yx=0");
        expectTrue(waitUntil([&]() { return rt.yxCount() == 0; }, kWaitMs),
                   "e2e SEAM-01: scada drained yx=0");
        QThread::msleep(60);

        CommandValue forged = makeCommand(arp::rtdb::SetpointTargetControl, 7001,
                                          arp::scada::control_type::SinglePoint,
                                          arp::scada::oper_type::Close, 0.0,
                                          arp::scada::control_phase::Selected,
                                          arp::rtdb::CommandSourceLocalHmi);
        forged.wfResult = arp::rtdb::WfResultPassed;  // 客户端恶意/缺陷伪造 Passed
        expectEq(rt.writeCommand(forged), kOk, "e2e SEAM-01: forged wfResult=Passed cmd queued");
        expectTrue(nextOutcome(rt, &resCursor, forged.requestId, &out)
                       && out.resultCode == arp::scada::control_result::Rejected
                       && reasonOf(out) == zh("五防不通过"),
                   "e2e SEAM-01: arp_scada independently re-evaluates CFGWFRULE and rejects "
                   "forged wfResult=Passed");
        expectEq(rt.controlDownCount(), 0,
                 "e2e SEAM-01: forged wfResult=Passed never enters controlDownQueue");
        expectTrue(waitUntil(
                       [&]() {
                           return countOf(&db, QStringLiteral("HTOPERATIONLOG"),
                                          QStringLiteral("CTRLSIGID = 7001 AND "
                                                         "OPERATIONRESULT = '五防不通过' AND "
                                                         "OPERATIONMSG LIKE '%违反五防规则 77：接地刀闸未拉开%'"))
                                  >= 1;
                       },
                       kWaitMs),
                   "e2e SEAM-01: server-side WF rejection audited with rule 77 and warning info");
    }

    // 4) 端到端 SCADA-02 全 12 列配置装载核对（显式非空值 + NULL 缺省安全兜底）。
    {
        QTemporaryDir cfgDir;
        expectTrue(cfgDir.isValid(), "scada02: temp dir ok");
        const QString cfgDbPath = QDir(cfgDir.path()).filePath(QStringLiteral("scada02.sqlite"));
        const QString cfgIniPath = QDir(cfgDir.path()).filePath(QStringLiteral("scada02.ini"));
        writeIni(cfgIniPath, driverPath, cfgDbPath);
        Database cfgDb;
        expectTrue(cfgDb.loadFromIni(cfgIniPath, &err) && cfgDb.open(&err),
                   "scada02: open temp sqlite ok");
        int schemaStmts = 0;
        expectTrue(cfgDb.execScript(schemaPath, &schemaStmts, &err), "scada02: apply schema ok");
        const QStringList seedExplicit = QStringList()
            << QStringLiteral("INSERT INTO \"CFGSITE\" (\"SITEID\", \"SITENAME\", \"SITETYPE\") "
                              "VALUES (1, '测试站', 1)")
            << QStringLiteral("INSERT INTO \"CFGBAY\" (\"BAYID\", \"BAYNAME\", \"SITEID\", "
                              "\"ABNORMALFLASHFLAG\") VALUES (1, '间隔1', 1, 0)")
            << QStringLiteral("INSERT INTO \"RTUNITINFO\" (\"UNITID\", \"UNITNAME\", \"SITEID\", "
                              "\"UNITMODELID\", \"UNITOPERPROP\", \"RETURNTYPE\") "
                              "VALUES (1, '装置1', 1, 1, 0, 0)")
            << QStringLiteral("INSERT INTO \"RTANALOG\" (\"YCSIGNALID\", \"YCSIGNALNAME\", "
                              "\"SITEID\", \"BAYID\", \"PROPERTY\", \"SIGNALGRADE\", \"TYPE\", "
                              "\"NODEALIAID\", \"UNITID\", \"UNITMODELID\", \"POINTID\", "
                              "\"ALARMAVAILBLE\", \"ALARMTOP\", \"ALARMTOPDEATH\", "
                              "\"ALARMBOTTOM\", \"ALARMBOTTOMDEATH\", \"ALARMGRADE\", "
                              "\"ALARMHITOP\", \"ALARMHITOPDEATH\", \"ALARMLOWBOTTOM\", "
                              "\"ALARMLOWBOTTOMDEATH\", \"ALARMCHANGEVALUE\", \"PTORCT\", "
                              "\"TIMESPARA\", \"ADDPARA\", \"SIGUNITNAMEID\", \"SENSITY\", "
                              "\"CALCID\", \"STOREMODE\", \"LINKCTRLID\", \"SCALE\", \"SCOPE\", "
                              "\"YCMAXVALUE\") VALUES (101, '满量程遥测', 1, 1, 0, 0, 0, 1, 1, 1, "
                              "1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, "
                              "240.5)")
            << QStringLiteral("INSERT INTO \"RTDIGITAL\" (\"YXSIGNALID\", \"YXSIGNALNAME\", "
                              "\"SITEID\", \"BAYID\", \"EQUIPID\", \"PROPERTY\", \"TYPE\", "
                              "\"NODEALIAID\", \"UNITID\", \"UNITMODELID\", \"POINTTYPE\", "
                              "\"POINTID\", \"ALARMFLAGOPEN\", \"ALARMFLAGCLOSE\", \"LINKCTRLID\", "
                              "\"CALCID\", \"ALWAYSONOFF\", \"OPENALWAYSONOFF\", "
                              "\"CLOSEALWAYSONOFF\", \"KEEPFROMCLOSETOOTHER\", "
                              "\"KEEPFROMOPENTOOTHER\") VALUES (201, '联动遥信', 1, 1, 1, 0, 0, "
                              "1, 1, 1, 0, 1, 0, 0, 301, 0, 0, 0, 0, 4, 7)")
            << QStringLiteral("INSERT INTO \"RTCONTROL\" (\"CTRLSIGNALID\", \"CTRLSIGNALNAME\", "
                              "\"SITEID\", \"BAYID\", \"EQUIPID\", \"NODEALIAID\", \"UNITID\", "
                              "\"UNITMODELID\", \"CLOSEPOINTID\", \"TRIPPOINTID\", \"STOPPOINTID\", "
                              "\"CONTROLTYPE\", \"CONDITIONEXPID\", \"SETTINGVALUE\", "
                              "\"CLOSESEQINNODE\", \"TRIPSEQINNODE\", \"NEEDCHECKSTATE\", "
                              "\"NEEDWFCHECK\", \"YKALLOWSTOP\") VALUES (301, '参数遥控', 1, 1, "
                              "1, 1, 1, 1, 1, 2, 0, 6, 88, 36.25, 0, 0, 1, 0, 0)")
            << QStringLiteral("INSERT INTO \"SYSINFOTABLE\" (\"SERVERMODE\", \"CONTROLSTATE\", "
                              "\"OPERTIMEOUT\", \"YKOPERCHECK\", \"YKMON\", "
                              "\"YTYKOPERPERSONCHECK\", \"YTYKMONPERSONCHECK\", "
                              "\"FORCEOPENORCLOSECHECK\") VALUES (0, 0, 27, 1, 1, 0, 0, 0)");
        for (int i = 0; i < seedExplicit.size(); ++i) {
            expectTrue(cfgDb.exec(seedExplicit.at(i), &err), "scada02: seed explicit row ok");
        }
        arp::scada::ScadaRuntime loaded;
        expectTrue(arp::scada::ScadaConfigSource::load(&cfgDb, &loaded, &err),
                   "scada02: ScadaConfigSource::load explicit values ok");
        expectTrue(std::fabs(loaded.analog(101).YCMAXVALUE - 240.5) < 1e-6,
                   "scada02: RTANALOG.YCMAXVALUE loaded");
        expectEq(loaded.digital(201).KEEPFROMCLOSETOOTHER, 4,
                 "scada02: RTDIGITAL.KEEPFROMCLOSETOOTHER loaded");
        expectEq(loaded.digital(201).KEEPFROMOPENTOOTHER, 7,
                 "scada02: RTDIGITAL.KEEPFROMOPENTOOTHER loaded");
        expectEq(loaded.digital(201).LINKCTRLID, 301,
                 "scada02: RTDIGITAL.LINKCTRLID loaded");
        expectEq(loaded.linkedDigitalId(301), 201,
                 "scada02: linkedDigitalId reverse index populated on load");
        expectTrue(std::fabs(loaded.control(301).SETTINGVALUE - 36.25) < 1e-6,
                   "scada02: RTCONTROL.SETTINGVALUE loaded");
        expectEq(loaded.control(301).CONDITIONEXPID, 88,
                 "scada02: RTCONTROL.CONDITIONEXPID loaded");
        const arp::scada::SysInfo sysLoaded = loaded.sysInfo();
        expectEq(sysLoaded.OPERTIMEOUT, 27, "scada02: SYSINFOTABLE.OPERTIMEOUT loaded");
        expectEq(sysLoaded.YKOPERCHECK, 1, "scada02: SYSINFOTABLE.YKOPERCHECK loaded");
        expectEq(sysLoaded.YKMON, 1, "scada02: SYSINFOTABLE.YKMON loaded");
        expectEq(sysLoaded.YTYKOPERPERSONCHECK, 0,
                 "scada02: SYSINFOTABLE.YTYKOPERPERSONCHECK loaded");
        expectEq(sysLoaded.YTYKMONPERSONCHECK, 0,
                 "scada02: SYSINFOTABLE.YTYKMONPERSONCHECK loaded");
        expectEq(sysLoaded.FORCEOPENORCLOSECHECK, 0,
                 "scada02: SYSINFOTABLE.FORCEOPENORCLOSECHECK loaded");

        // NULL 缺省安全兜底验证：SYSINFOTABLE 与可空列为 NULL 时保持安全默认值，不覆盖为 0/异常值。
        const QStringList seedNulls = QStringList()
            << QStringLiteral("UPDATE \"RTDIGITAL\" SET \"LINKCTRLID\" = NULL, "
                              "\"KEEPFROMCLOSETOOTHER\" = NULL, \"KEEPFROMOPENTOOTHER\" = NULL "
                              "WHERE \"YXSIGNALID\" = 201")
            << QStringLiteral("UPDATE \"RTCONTROL\" SET \"SETTINGVALUE\" = NULL "
                              "WHERE \"CTRLSIGNALID\" = 301")
            << QStringLiteral("UPDATE \"SYSINFOTABLE\" SET \"OPERTIMEOUT\" = NULL, "
                              "\"YKOPERCHECK\" = NULL, \"YKMON\" = NULL, "
                              "\"YTYKOPERPERSONCHECK\" = NULL, \"YTYKMONPERSONCHECK\" = NULL, "
                              "\"FORCEOPENORCLOSECHECK\" = NULL");
        for (int i = 0; i < seedNulls.size(); ++i) {
            expectTrue(cfgDb.exec(seedNulls.at(i), &err), "scada02: seed NULL fallback ok");
        }
        arp::scada::ScadaRuntime fallback;
        expectTrue(arp::scada::ScadaConfigSource::load(&cfgDb, &fallback, &err),
                   "scada02: ScadaConfigSource::load NULL fallbacks ok");
        expectEq(fallback.digital(201).LINKCTRLID, 0, "scada02: NULL LINKCTRLID -> 0");
        expectEq(fallback.digital(201).KEEPFROMCLOSETOOTHER, 0,
                 "scada02: NULL KEEPFROMCLOSETOOTHER -> 0");
        expectEq(fallback.digital(201).KEEPFROMOPENTOOTHER, 0,
                 "scada02: NULL KEEPFROMOPENTOOTHER -> 0");
        expectTrue(std::fabs(fallback.control(301).SETTINGVALUE) < 1e-9,
                   "scada02: NULL SETTINGVALUE -> 0.0");
        const arp::scada::SysInfo sysNull = fallback.sysInfo();
        expectEq(sysNull.OPERTIMEOUT, 15, "scada02: NULL OPERTIMEOUT keeps default 15");
        expectEq(sysNull.YKOPERCHECK, 0, "scada02: NULL YKOPERCHECK keeps default 0");
        expectEq(sysNull.YKMON, 0, "scada02: NULL YKMON keeps default 0");
        expectEq(sysNull.YTYKOPERPERSONCHECK, 1,
                 "scada02: NULL YTYKOPERPERSONCHECK keeps default 1");
        expectEq(sysNull.YTYKMONPERSONCHECK, 1,
                 "scada02: NULL YTYKMONPERSONCHECK keeps default 1");
        expectEq(sysNull.FORCEOPENORCLOSECHECK, 1,
                 "scada02: NULL FORCEOPENORCLOSECHECK keeps default 1");
        cfgDb.close();
    }

    // 5) SCADA-01 遥设操作人/监护人服务端核验：LocalHmi 缺监护人拒收，自动/调度豁免。
    {
        CommandValue missingSup = makeCommand(arp::rtdb::SetpointTargetArpSet, 7001,
                                              arp::scada::control_type::SetpointFloat,
                                              arp::scada::oper_type::Close, 30.0,
                                              arp::scada::control_phase::Selected,
                                              arp::rtdb::CommandSourceLocalHmi);
        missingSup.supervisorName[0] = '\0';
        expectEq(rt.writeCommand(missingSup), kOk, "e2e scada01: ARPSET without supervisor queued");
        ControlResult out = ControlResult::empty();
        expectTrue(nextOutcome(rt, &resCursor, missingSup.requestId, &out)
                       && out.resultCode == arp::scada::control_result::Rejected
                       && reasonOf(out) == zh("未经监护人确认"),
                   "e2e scada01: LocalHmi ARPSET without supervisor rejected by server");
        expectEq(rt.controlDownCount(), 0,
                 "e2e scada01: rejected ARPSET without supervisor not dispatched");
    }

    rt.close();
    db.close();
    stopScada(&scada);
    stopHost(&host);

    if (g_failed != 0) {
        std::fprintf(stderr, "%s: %d of %d checks failed\n", kProgramName, g_failed, g_checks);
        return 1;
    }
    std::printf("%s: all %d checks passed\n", kProgramName, g_checks);
    return 0;
}
