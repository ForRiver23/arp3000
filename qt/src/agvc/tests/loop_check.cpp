// arp_agvc_loop_check：AGVC 闭环仿真 + 实时库/配置库端到端自检：
//   1. AGVCON=0 低功耗空转零发令与虚装置拒收；
//   2. PlantSimulator + 实时库 + SQLite 阶跃闭环收敛（验证车道 A 写 0 行 HTOPERATIONLOG、落 HTVQCLOG）；
//   3. 挂牌门铃（signGeneration）单拍立即剔除挂牌逆变器、健康机组接管残差；
//   4. 虚装置 kQueueVirtualDown 真实裁决（ACTCON+/ACTCON-）与 AGVCISDEBUG=1 演练态零物理发令；
//   5. 策略发布经 configStamp 无扰热重载（保留当前目标与 PI 积分）；
//   6. 主备镜像跟踪、CRC32 一致平滑升主 vs CRC32 不一致升主联锁退开环；
//   7. arp_service --module arp_mod_agvc 离线校验与真实多进程共享段启动冒烟。

#include "arp/agvc/package.h"
#include "arp/agvc/runtime.h"
#include "arp/agvc/store.h"
#include "arp/agvc/plant_simulator.h"
#include "arp/core/cli.h"
#include "arp/core/process_stop.h"
#include "arp/core/service_launch.h"
#include "arp/core/text.h"
#include "arp/db/database.h"
#include "arp/operate/online_modify.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/quality.h"
#include "arp/scada/records.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QProcess>
#include <QtCore/QRandomGenerator>
#include <QtCore/QTemporaryDir>
#include <QtCore/QThread>

#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

namespace {

const char kProgramName[] = "arp_agvc_loop_check";
int g_passed = 0;
int g_failed = 0;

void check(bool cond, const char* msg)
{
    if (cond) {
        ++g_passed;
    } else {
        ++g_failed;
        std::fprintf(stderr, "%s: FAIL: %s\n", kProgramName, msg);
    }
}

qint64 scalar(arp::db::Database* db, const QString& sql)
{
    QList<arp::DbRow> rows;
    QString err;
    if (!db->queryRows(sql, QList<arp::DbParam>(), &rows, &err) || rows.isEmpty() ||
        rows.first().isEmpty() || rows.first().first().isNull()) {
        return -1;
    }
    return rows.first().first().toInteger(-1);
}

arp::agvc::ObjectPackage makeLoopPackage()
{
    using namespace arp::agvc;
    ObjectPackage pkg;
    pkg.objectId = 301;
    pkg.objectName = QStringLiteral("场站AGC闭环对象");
    pkg.objectType = AdjustObjRenewableAgvc;
    pkg.siteId = 1;
    pkg.siteName = QStringLiteral("测试场站");
    pkg.debugMode = false;
    pkg.remoteMode = true;

    pkg.gridPYcId = 1001;
    pkg.gridQYcId = 1002;
    pkg.gridVYcId = 1003;
    pkg.gridFreqYcId = 1004;
    pkg.gridBreakerYxId = 2001;
    pkg.emergencyStopYxId = 2002;
    pkg.dataBeatTimeoutMs = 3000;
    // 加速仿真时钟下推进 simMonoMs 快于系统单调时钟，关闭单点时钟差检查（新鲜度在 engine_check 专项校验）。
    pkg.sampleMaxAgeMs = 0;
    pkg.setpointTtlMs = 5000;

    pkg.agc.enabled = true;
    pkg.agc.targetSource = AgcTargetSource::Schedule;
    pkg.agc.allocPolicy = AgcAllocPolicy::EqualMargin;
    pkg.agc.scheduleTargetMw = 24.0;
    pkg.agc.pMinStationMw = 0.0;
    pkg.agc.pMaxStationMw = 30.0;
    pkg.agc.deadbandMw = 0.15;
    pkg.agc.rampMwPerMin = 180.0;  // 3 MW/s
    pkg.agc.kp = 0.25;
    pkg.agc.ki = 0.08;
    pkg.agc.integralLimitMw = 10.0;
    pkg.agc.periodMs = 1000;

    pkg.avc.enabled = true;
    pkg.avc.mode = AvcMode::Reactive;
    pkg.avc.targetReactiveMvar = 4.0;
    pkg.avc.qMinStationMvar = -20.0;
    pkg.avc.qMaxStationMvar = 20.0;
    pkg.avc.qDeadbandMvar = 0.15;
    pkg.avc.kp = 0.25;
    pkg.avc.ki = 0.08;
    pkg.avc.periodMs = 1000;

    pkg.pfr.mode = PfrMode::External;
    pkg.pfr.externalActiveYxId = 2003;

    pkg.virtualPoints.virtualUnitId = 900;
    pkg.virtualPoints.agcTargetKind = arp::rtdb::SetpointTargetArpSet;
    pkg.virtualPoints.agcTargetCmdId = 8001;
    pkg.virtualPoints.avcTargetKind = arp::rtdb::SetpointTargetArpSet;
    pkg.virtualPoints.avcTargetCmdId = 8002;
    pkg.virtualPoints.agcEnableCmdId = 8101;
    pkg.virtualPoints.avcEnableCmdId = 8102;
    pkg.virtualPoints.debugModeCmdId = 8103;
    pkg.virtualPoints.remoteModeCmdId = 8104;
    pkg.virtualPoints.activePTargetYcId = 9001;
    pkg.virtualPoints.activeQTargetYcId = 9002;
    pkg.virtualPoints.agcIntegralYcId = 9007;
    pkg.virtualPoints.avcIntegralYcId = 9008;
    pkg.virtualPoints.agcRampedYcId = 9009;
    pkg.virtualPoints.lockMaskYcId = 9010;
    pkg.virtualPoints.packageCrcYcId = 9011;
    pkg.virtualPoints.agcOnYxId = 9101;
    pkg.virtualPoints.avcOnYxId = 9102;
    pkg.virtualPoints.remoteYxId = 9103;
    pkg.virtualPoints.debugYxId = 9104;
    pkg.virtualPoints.lockedYxId = 9105;

    UnitConfig u1;
    u1.unitId = 1;
    u1.equipId = 101;
    u1.bayId = 11;
    u1.siteId = 1;
    u1.name = QStringLiteral("逆变器1");
    u1.kind = UnitKind::Inverter;
    u1.priority = 10;
    u1.pMeasYcId = 1101;
    u1.qMeasYcId = 1102;
    u1.onlineYxId = 2101;
    u1.pSetTargetKind = arp::rtdb::SetpointTargetArpSet;
    u1.pSetTargetId = 7101;
    u1.pSetControlType = arp::scada::control_type::SetpointFloat;
    u1.qSetTargetKind = arp::rtdb::SetpointTargetArpSet;
    u1.qSetTargetId = 7102;
    u1.qSetControlType = arp::scada::control_type::SetpointFloat;
    u1.pRated = 15.0;
    u1.pMin = 0.0;
    u1.pMax = 15.0;
    u1.qMin = -8.0;
    u1.qMax = 8.0;
    u1.sRated = 17.0;
    u1.pDeadband = 0.05;
    u1.qDeadband = 0.05;

    UnitConfig u2 = u1;
    u2.unitId = 2;
    u2.equipId = 102;
    u2.name = QStringLiteral("逆变器2");
    u2.priority = 20;
    u2.pMeasYcId = 1201;
    u2.qMeasYcId = 1202;
    u2.onlineYxId = 2201;
    u2.pSetTargetId = 7201;
    u2.qSetTargetId = 7202;

    UnitConfig svg;
    svg.unitId = 3;
    svg.equipId = 103;
    svg.bayId = 11;
    svg.siteId = 1;
    svg.name = QStringLiteral("SVG_1");
    svg.kind = UnitKind::Svg;
    svg.pMeasYcId = 0;
    svg.qMeasYcId = 1302;
    svg.onlineYxId = 2301;
    svg.pSetTargetId = 0;
    svg.qSetTargetKind = arp::rtdb::SetpointTargetArpSet;
    svg.qSetTargetId = 7302;
    svg.qSetControlType = arp::scada::control_type::SetpointFloat;
    svg.pRated = 0.0;
    svg.pMin = 0.0;
    svg.pMax = 0.0;
    svg.qMin = -10.0;
    svg.qMax = 10.0;
    svg.sRated = 10.0;
    svg.qDeadband = 0.05;

    pkg.units.append(u1);
    pkg.units.append(u2);
    pkg.units.append(svg);
    pkg.crc32 = PackageCodec::computePackageCrc32(pkg, &pkg.sha256);
    return pkg;
}

void pushPlantToRtdb(const arp::agvc::ObjectPackage& pkg, const arp::agvc::PlantSimulator& plant,
                     arp::rtdb::RtdbMng* rtdb, qint64 nowUtcMs)
{
    auto writeYc = [&](qint64 id, double val) {
        if (id > 0) {
            arp::rtdb::AnalogValue av = arp::rtdb::AnalogValue::empty();
            av.YCSIGNALID = id;
            av.REALVALUE = val;
            av.STATUS = 0;
            av.CURRENTTIMETAG = nowUtcMs;
            rtdb->writeYc(av);
        }
    };
    auto writeYx = [&](qint64 id, int val) {
        if (id > 0) {
            arp::rtdb::DigitalValue dv = arp::rtdb::DigitalValue::empty();
            dv.YXSIGNALID = id;
            dv.REALVALUE = static_cast<double>(val);
            dv.STATUS = 0;
            dv.CURRENTTIMETAG = nowUtcMs;
            rtdb->writeYx(dv);
        }
    };

    writeYc(pkg.gridPYcId, plant.gridPMw());
    writeYc(pkg.gridQYcId, plant.gridQMvar());
    writeYc(pkg.gridVYcId, plant.gridVKv());
    writeYc(pkg.gridFreqYcId, plant.gridFreqHz());
    writeYx(pkg.gridBreakerYxId, 1);
    writeYx(pkg.emergencyStopYxId, 0);
    writeYx(pkg.pfr.externalActiveYxId, 0);

    for (int i = 0; i < pkg.units.size(); ++i) {
        const arp::agvc::UnitConfig& u = pkg.units.at(i);
        writeYc(u.pMeasYcId, plant.unitPMw(i));
        writeYc(u.qMeasYcId, plant.unitQMvar(i));
        writeYx(u.onlineYxId, 1);
    }

    // 排空前置遥测/遥信队列防测试循环积满（不改断面）。
    arp::rtdb::AnalogValue tmpYc;
    while (rtdb->popYc(&tmpYc)) {
    }
    arp::rtdb::DigitalValue tmpYx;
    while (rtdb->popYx(&tmpYx)) {
    }
    rtdb->beatData(nowUtcMs);
}

QVector<arp::rtdb::AutoSetpointRequest> drainMailboxAndAck(arp::rtdb::RtdbMng* rtdb,
                                                           qint64 nowMonoMs)
{
    QVector<arp::rtdb::AutoSetpointRequest> executed;
    const int totalSlots = rtdb->autoSetpointSlotTableSize();
    for (int slot = 0; slot < totalSlots; ++slot) {
        arp::rtdb::AutoSetpointRequest req = arp::rtdb::AutoSetpointRequest::empty();
        arp::rtdb::AutoSetpointResponse resp = arp::rtdb::AutoSetpointResponse::empty();
        if (!rtdb->readAutoSetpointAt(slot, &req, &resp)) {
            continue;
        }
        if (req.reqSeq > resp.ackReqSeq) {
            executed.append(req);
            arp::rtdb::AutoSetpointResponse ack = arp::rtdb::AutoSetpointResponse::empty();
            ack.ackReqSeq = req.reqSeq;
            ack.state = arp::rtdb::AutoDone;
            ack.resultCode = arp::scada::control_result::Success;
            ack.lastSentValue = req.value;
            ack.ackMonoMs = nowMonoMs;
            rtdb->ackAutoSetpointAt(slot, ack);
        }
    }
    return executed;
}

bool waitForOutputToken(QProcess* proc, const QByteArray& token, int timeoutMs,
                        QByteArray* capturedOut)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        proc->waitForReadyRead(20);
        *capturedOut += proc->readAll();
        if (capturedOut->contains(token)) {
            return true;
        }
        if (proc->state() == QProcess::NotRunning) {
            return capturedOut->contains(token);
        }
        QCoreApplication::processEvents();
    }
    return capturedOut->contains(token);
}

void runInProcLoopSuite(arp::db::Database* db)
{
    using namespace arp::agvc;
    QString err;
    check(db->exec(QStringLiteral(
                       "INSERT INTO \"SYSINFOTABLE\" (\"ID\", \"SERVERMODE\", \"CONTROLSTATE\", "
                       "\"AGVCON\") VALUES (1, 0, 0, 0)"),
                   &err) &&
              db->exec(QStringLiteral(
                           "INSERT INTO \"CFGBAY\" (\"BAYID\", \"BAYNAME\", \"SITEID\", "
                           "\"ABNORMALFLASHFLAG\") VALUES (11, '并网间隔', 1, 0)"),
                       &err) &&
              db->exec(QStringLiteral(
                           "INSERT INTO \"CFGEQUIP\" (\"EQUIPID\", \"EQUIPNAME\", \"BAYID\") "
                           "VALUES (101, '逆变器1', 11), (102, '逆变器2', 11), (103, 'SVG1', 11)"),
                       &err) &&
              db->exec(QStringLiteral(
                           "INSERT INTO \"CFGSIGNMODEL\" (\"SIGNID\", \"SIGNNAME\", \"BANOBJECT\", "
                           "\"BANTYPE\", \"ORGSIZEX\", \"ORGSIZEY\", \"SHOWTYPE\") "
                           "VALUES (1, '检修禁操', 0, 3, 64, 32, 1)"),
                       &err),
          "seed SYSINFOTABLE(AGVCON=0) and equipment tables");

    ObjectPackage pkg = makeLoopPackage();
    qint64 ver1 = 0;
    check(Store::publishPackage(db, pkg, QStringLiteral("自检员"), &ver1, &err),
          "publish initial AGVC package to SQLite");

    arp::rtdb::RtdbMng& rtdb = arp::rtdb::RtdbMng::instance();
    arp::rtdb::Capacity cap;
    cap.analogPoints = 128;
    cap.digitalPoints = 128;
    cap.ycQueue = 256;
    cap.yxQueue = 256;
    cap.commandQueue = 64;
    cap.controlResultQueue = 64;
    cap.controlDownQueue = 64;
    cap.autoSetpointSlots = 64;
    cap.virtualDownQueue = 64;
    check(rtdb.open(cap) == arp::rtdb::kOk, "open in-proc RtdbMng Layout 19");
    rtdb.publishConfigVersion(ver1);

    Runtime runtime;
    RuntimeConfig cfg;
    cfg.externalRtdb = &rtdb;
    cfg.externalDb = db;
    cfg.requireFrontBeat = true;
    cfg.snapshotSavePeriodMs = 60000;
    check(runtime.start(cfg, &err), "Runtime starts cleanly against in-proc RtdbMng");
    check(!runtime.systemAgvcOn() && runtime.objectCount() == 1,
          "Runtime starts in low-power idle with AGVCON=0");

    PlantSimulator plant(pkg);
    plant.setInitialOutput(0, 5.0, 0.0);
    plant.setInitialOutput(1, 5.0, 0.0);
    plant.setInitialOutput(2, 0.0, 0.0);
    plant.setTimeConstantSec(1.5);

    qint64 simUtcMs = 1700001000000LL;
    qint64 simMonoMs = arp::rtdb::RtdbMng::monotonicNowMs();

    // 1. AGVCON=0 低功耗空转验证：0 下行命令，虚装置命令被拒绝。
    {
        arp::rtdb::CommandValue vCmd = arp::rtdb::CommandValue::empty();
        vCmd.CTRLSIGNALID = 8001;
        vCmd.targetKind = arp::rtdb::SetpointTargetArpSet;
        vCmd.SETTINGVALUE = 20.0;
        vCmd.controlStep = arp::scada::control_phase::Idle;
        vCmd.source = arp::rtdb::CommandSourceDispatch;
        vCmd.requestId = 765432LL;
        rtdb.writeVirtualDown(vCmd);

        for (int i = 0; i < 3; ++i) {
            simUtcMs += 1000;
            simMonoMs += 1000;
            pushPlantToRtdb(pkg, plant, &rtdb, simUtcMs);
            runtime.tick(simUtcMs, simMonoMs);
        }
        arp::rtdb::ControlResult res = arp::rtdb::ControlResult::empty();
        check(rtdb.popControlResult(&res) && res.source == arp::rtdb::ControlResultSourceFront &&
                  res.resultCode == arp::scada::control_result::Rejected &&
                  res.requestId == 765432LL,
              "AGVCON=0 rejects virtual command with ACTCON- and echoes cmd.requestId (SEAM-02)");
        check(runtime.stats().setpointsWritten == 0 && rtdb.controlBeatMs() == simUtcMs,
              "AGVCON=0 emits strictly zero setpoints while beating controlBeatMs");
    }

    // 2. 投入 AGVCON=1 并触发 configStamp -> 阶跃闭环收敛（10MW -> 24MW, Q 0 -> 4Mvar）。
    check(db->exec(QStringLiteral("UPDATE \"SYSINFOTABLE\" SET \"AGVCON\" = 1"), &err),
          "enable SYSINFOTABLE.AGVCON=1");
    rtdb.publishConfigVersion(ver1 + 1000);

    double maxGridP = 0.0;
    int settledAt = -1;
    for (int step = 0; step < 30; ++step) {
        simUtcMs += 1000;
        simMonoMs += 1000;
        pushPlantToRtdb(pkg, plant, &rtdb, simUtcMs);
        runtime.tick(simUtcMs, simMonoMs);
        const QVector<arp::rtdb::AutoSetpointRequest> reqs = drainMailboxAndAck(&rtdb, simMonoMs);
        plant.applySetpoints(reqs);
        plant.advance(1.0);
        if (plant.gridPMw() > maxGridP) {
            maxGridP = plant.gridPMw();
        }
        if (settledAt < 0 && std::fabs(plant.gridPMw() - 24.0) < 0.35 &&
            std::fabs(plant.gridQMvar() - 4.0) < 0.35) {
            settledAt = step + 1;
        }
    }
    check(settledAt > 0 && settledAt <= 25 && maxGridP < 25.2,
          "AGC+AVC closed-loop settles within 25s with bounded overshoot");
    check(scalar(db, QStringLiteral("SELECT COUNT(*) FROM \"HTOPERATIONLOG\"")) == 0,
          "Lane A automatic control writes strictly 0 rows to HTOPERATIONLOG");
    check(scalar(db, QStringLiteral("SELECT COUNT(*) FROM \"HTVQCLOG\"")) >= 1,
          "Edge events logged cleanly into HTVQCLOG");

    // 3. 挂牌门铃（signGeneration）实时触发：给 1 号逆变器挂牌，单拍内剔除 1 号并由 2 号接管。
    check(db->exec(QStringLiteral(
                       "INSERT INTO \"HISSIGNDATA\" (\"ID\", \"MODELID\", \"EQUIPID\", \"POINTX\", "
                       "\"POINTY\", \"SIZEX\", \"SIZEY\", \"SIGNONLINE\", \"OVERTIME\") "
                       "VALUES (501, 1, 101, 0, 0, 10, 10, 1, NULL)"),
                   &err),
          "place safety sign on inverter 1 (EQUIPID=101)");
    const quint64 signReloadsBefore = runtime.stats().signReloads;
    rtdb.bumpSignGeneration();

    // 通过虚装置命令下发新目标 26 MW（从当前 ~24 MW 升出力），1 号已挂牌不得再收到任何发令。
    arp::rtdb::CommandValue upCmd = arp::rtdb::CommandValue::empty();
    upCmd.CTRLSIGNALID = 8001;
    upCmd.targetKind = arp::rtdb::SetpointTargetArpSet;
    upCmd.SETTINGVALUE = 26.0;
    upCmd.controlStep = arp::scada::control_phase::Idle;
    upCmd.source = arp::rtdb::CommandSourceDispatch;
    rtdb.writeVirtualDown(upCmd);

    bool unit1CmdAfterSign = false;
    bool unit2CmdAfterSign = false;
    for (int step = 0; step < 5; ++step) {
        simUtcMs += 1000;
        simMonoMs += 1000;
        pushPlantToRtdb(pkg, plant, &rtdb, simUtcMs);
        runtime.tick(simUtcMs, simMonoMs);
        const QVector<arp::rtdb::AutoSetpointRequest> reqs = drainMailboxAndAck(&rtdb, simMonoMs);
        for (int k = 0; k < reqs.size(); ++k) {
            if (reqs.at(k).targetId == 7101 || reqs.at(k).targetId == 7102) {
                unit1CmdAfterSign = true;
            }
            if (reqs.at(k).targetId == 7201) {
                unit2CmdAfterSign = true;
            }
        }
        plant.applySetpoints(reqs);
        plant.advance(1.0);
    }
    check(runtime.stats().signReloads == signReloadsBefore + 1,
          "signGeneration doorbell triggered immediate single-tick sign reload");
    check(!unit1CmdAfterSign && unit2CmdAfterSign,
          "signed inverter 1 received 0 setpoints while healthy inverter 2 absorbed load");

    arp::rtdb::ControlResult vRes = arp::rtdb::ControlResult::empty();
    check(rtdb.popControlResult(&vRes) && vRes.source == arp::rtdb::ControlResultSourceFront &&
              vRes.resultCode == arp::scada::control_result::Success,
          "virtual dispatch AGC 26MW received ACTCON+");

    // 4. 虚装置拒收越界目标（ACTCON-）与 AGVCISDEBUG=1 调试演练态物理零发令。
    {
        arp::rtdb::CommandValue badCmd = arp::rtdb::CommandValue::empty();
        badCmd.CTRLSIGNALID = 8001;
        badCmd.targetKind = arp::rtdb::SetpointTargetArpSet;
        badCmd.SETTINGVALUE = 999.0;
        badCmd.controlStep = arp::scada::control_phase::Idle;
        badCmd.source = arp::rtdb::CommandSourceDispatch;
        rtdb.writeVirtualDown(badCmd);

        arp::rtdb::CommandValue dbgCmd = arp::rtdb::CommandValue::empty();
        dbgCmd.CTRLSIGNALID = 8103;
        dbgCmd.targetKind = arp::rtdb::SetpointTargetControl;
        dbgCmd.OPERTYPE = arp::scada::oper_type::Close;
        dbgCmd.controlStep = arp::scada::control_phase::Executing;
        rtdb.writeVirtualDown(dbgCmd);

        simUtcMs += 1000;
        simMonoMs += 1000;
        pushPlantToRtdb(pkg, plant, &rtdb, simUtcMs);
        const quint64 sentBeforeDbg = runtime.stats().setpointsWritten;
        runtime.tick(simUtcMs, simMonoMs);

        arp::rtdb::ControlResult r1 = arp::rtdb::ControlResult::empty();
        arp::rtdb::ControlResult r2 = arp::rtdb::ControlResult::empty();
        check(rtdb.popControlResult(&r1) && r1.resultCode == arp::scada::control_result::Rejected &&
                  rtdb.popControlResult(&r2) && r2.resultCode == arp::scada::control_result::Success,
              "virtual out-of-range rejected (ACTCON-) and debug switch accepted (ACTCON+)");
        check(scalar(db, QStringLiteral(
                             "SELECT \"AGVCISDEBUG\" FROM \"AGVCADJUSTOBJ\" "
                             "WHERE \"AGVCADJUSTOBJID\" = 301")) == 1,
              "debug switch persisted AGVCISDEBUG=1 to AGVCADJUSTOBJ");

        // 调试态再下发新目标 18 MW：受理成功但物理零发令，虚装置返送 debugYx=1。
        arp::rtdb::CommandValue dbgTarget = arp::rtdb::CommandValue::empty();
        dbgTarget.CTRLSIGNALID = 8001;
        dbgTarget.targetKind = arp::rtdb::SetpointTargetArpSet;
        dbgTarget.SETTINGVALUE = 18.0;
        dbgTarget.controlStep = arp::scada::control_phase::Idle;
        dbgTarget.source = arp::rtdb::CommandSourceDispatch;
        rtdb.writeVirtualDown(dbgTarget);

        simUtcMs += 1000;
        simMonoMs += 1000;
        pushPlantToRtdb(pkg, plant, &rtdb, simUtcMs);
        runtime.tick(simUtcMs, simMonoMs);
        arp::rtdb::ControlResult r3 = arp::rtdb::ControlResult::empty();
        check(rtdb.popControlResult(&r3) && r3.resultCode == arp::scada::control_result::Success,
              "virtual target 18MW accepted during debug mode");

        arp::rtdb::DigitalValue dbgYx = arp::rtdb::DigitalValue::empty();
        check(runtime.stats().setpointsWritten == sentBeforeDbg &&
                  rtdb.readYx(9104, &dbgYx) && static_cast<int>(dbgYx.REALVALUE) == 1,
              "AGVCISDEBUG=1 produces strictly 0 physical setpoints and sets debugYx=1");
    }

    // 5. 策略发布经 configStamp 无扰热重载：保留 activePTargetMw == 18.0 与 PI 积分。
    {
        const double integralBefore = runtime.findEngine(301)->agcIntegralMw();
        ObjectPackage updatedPkg = pkg;
        updatedPkg.debugMode = false;
        updatedPkg.agc.rampMwPerMin = 120.0;
        qint64 verReload = 0;
        check(Store::publishPackage(db, updatedPkg, QStringLiteral("热重载员"), &verReload,
                                        &err),
              "publish updated package for hot-reload");
        const quint64 reloadsBefore = runtime.stats().configReloads;
        rtdb.publishConfigVersion(verReload);
        simUtcMs += 1000;
        simMonoMs += 1000;
        pushPlantToRtdb(pkg, plant, &rtdb, simUtcMs);
        runtime.tick(simUtcMs, simMonoMs);
        const Engine* eng = runtime.findEngine(301);
        check(runtime.stats().configReloads == reloadsBefore + 1 && eng != nullptr &&
                  std::fabs(eng->activePTargetMw() - 18.0) < 1e-6 &&
                  std::fabs(eng->agcIntegralMw() - integralBefore) < 0.5 &&
                  !eng->debugMode(),
              "configStamp hot-reload seamlessly preserves active target and integrator");

        // 5b. 直接在线改单个关系表参数（updateParamField）触发无重启无扰热重载。
        const double integralBeforeParam = eng->agcIntegralMw();
        qint64 verParam = 0;
        check(Store::updateParamField(db, 301, QStringLiteral("agc.deadbandMw"),
                                          QStringLiteral("0.35"), QStringLiteral("在线整定"),
                                          &verParam, &err) &&
                  verParam > verReload,
              "updateParamField updates CFGAGVCPARAM without full package republish");
        rtdb.publishConfigVersion(verParam);
        simUtcMs += 1000;
        simMonoMs += 1000;
        pushPlantToRtdb(pkg, plant, &rtdb, simUtcMs);
        runtime.tick(simUtcMs, simMonoMs);
        eng = runtime.findEngine(301);
        check(runtime.stats().configReloads == reloadsBefore + 2 && eng != nullptr &&
                  std::fabs(eng->package().agc.deadbandMw - 0.35) < 1e-6 &&
                  std::fabs(eng->activePTargetMw() - 18.0) < 1e-6 &&
                  std::fabs(eng->agcIntegralMw() - integralBeforeParam) < 0.5,
              "single-column CFGAGVCPARAM edit hot-reloads bumplessly without restart");
    }

    // 6. 主备跟踪与升主 CRC32 联锁（经真实实时库虚装置镜像 YC）。
    {
        rtdb.setRedundantMode(true);
        const quint32 localCrc = runtime.findEngine(301)->package().crc32;

        // 切至备机，写入对端主机镜像（故意给错误 CRC32）
        rtdb.publishNodeRole(arp::rtdb::NodeRoleStandby, 2, simMonoMs, true);
        std::vector<arp::rtdb::AnalogValue> peerMirrors;
        auto addMirror = [&](qint64 id, double val) {
            arp::rtdb::AnalogValue av = arp::rtdb::AnalogValue::empty();
            av.YCSIGNALID = id;
            av.REALVALUE = val;
            av.CURRENTTIMETAG = simUtcMs;
            peerMirrors.push_back(av);
        };
        addMirror(9001, 21.5);
        addMirror(9007, 1.25);
        addMirror(9009, 20.5);
        addMirror(9011, static_cast<double>(localCrc ^ 0x00FF00FFu));
        rtdb.updateYcImages(peerMirrors);

        simUtcMs += 1000;
        simMonoMs += 1000;
        pushPlantToRtdb(pkg, plant, &rtdb, simUtcMs);
        runtime.tick(simUtcMs, simMonoMs);
        check(std::fabs(runtime.findEngine(301)->activePTargetMw() - 21.5) < 1e-6,
              "standby Runtime tracks peer target from RTDB virtual mirror");

        // 升主：因对端 CRC 不一致，触发 LockCrcMismatch 退开环、物理零发令
        const quint64 sentBeforePromo = runtime.stats().setpointsWritten;
        const qint64 logsBeforePromo =
            scalar(db, QStringLiteral("SELECT COUNT(*) FROM \"HTVQCLOG\""));
        rtdb.publishNodeRole(arp::rtdb::NodeRoleMaster, 3, simMonoMs + 1000, true);
        simUtcMs += 1000;
        simMonoMs += 1000;
        pushPlantToRtdb(pkg, plant, &rtdb, simUtcMs);
        runtime.tick(simUtcMs, simMonoMs);

        const Engine* eng = runtime.findEngine(301);
        check(eng->crcLocked() && (eng->lastLockMask() & LockCrcMismatch) != 0u &&
                  runtime.stats().setpointsWritten == sentBeforePromo &&
                  scalar(db, QStringLiteral("SELECT COUNT(*) FROM \"HTVQCLOG\"")) > logsBeforePromo,
              "promotion with mismatched peer CRC32 locks open-loop with 0 setpoints and logs HTVQCLOG");

        // 6b. [AGVC-05] 无关表改库（configStamp 递增但 AGVC 策略 CRC32 未变）严禁自动解锁陈旧策略；
        // 仅当主机实际修改并发布新的 AGVC 策略包（crc32 变化）时，才清除过期 m_lastPeerCrc 并解锁。
        rtdb.publishConfigVersion(99);
        simUtcMs += 1000;
        simMonoMs += 1000;
        pushPlantToRtdb(pkg, plant, &rtdb, simUtcMs);
        runtime.tick(simUtcMs, simMonoMs);
        eng = runtime.findEngine(301);
        check(eng != nullptr && eng->crcLocked() &&
                  (eng->lastLockMask() & LockCrcMismatch) != 0u &&
                  runtime.stats().setpointsWritten == sentBeforePromo,
              "[AGVC-05] unrelated config version bump does NOT clear LockCrcMismatch on unchanged strategy");

        qint64 verUnlock = 0;
        check(Store::updateParamField(db, 301, QStringLiteral("agc.rampMwPerMin"),
                                      QStringLiteral("150"), QStringLiteral("升主解锁员"),
                                      &verUnlock, &err),
              "[AGVC-05] updateParamField publishes config for promoted master unlock");
        rtdb.publishConfigVersion(verUnlock);
        simUtcMs += 1000;
        simMonoMs += 1000;
        pushPlantToRtdb(pkg, plant, &rtdb, simUtcMs);
        runtime.tick(simUtcMs, simMonoMs);
        eng = runtime.findEngine(301);
        check(eng != nullptr && !eng->crcLocked() &&
                  (eng->lastLockMask() & LockCrcMismatch) == 0u,
              "[AGVC-05] promoted master hot-reload clears LockCrcMismatch without restart");

        // 6c. [AGVC-05] 主机虚装置切换 AGC/AVC/DEBUG 落盘 AGVCADJUSTOBJ 后，策略 CRC32 保持不变，
        // 且备机遇到无效品质/NaN 镜像与缺失 CRC 时不被毒化也不清零已有对端 CRC。
        rtdb.publishNodeRole(arp::rtdb::NodeRoleMaster, 3, simMonoMs, true);
        const quint32 crcBeforeToggle = eng->package().crc32;
        arp::rtdb::CommandValue togDbg = arp::rtdb::CommandValue::empty();
        togDbg.CTRLSIGNALID = 8103;
        togDbg.targetKind = arp::rtdb::SetpointTargetControl;
        togDbg.OPERTYPE = arp::scada::oper_type::Close;
        togDbg.controlStep = arp::scada::control_phase::Executing;
        togDbg.source = arp::rtdb::CommandSourceLocalHmi;
        rtdb.writeVirtualDown(togDbg);
        simUtcMs += 1000;
        simMonoMs += 1000;
        pushPlantToRtdb(pkg, plant, &rtdb, simUtcMs);
        runtime.tick(simUtcMs, simMonoMs);
        ObjectPackage reloadedAfterFlag;
        check(Store::loadObjectById(db, 301, &reloadedAfterFlag, &err) &&
                  reloadedAfterFlag.debugMode && reloadedAfterFlag.crc32 == crcBeforeToggle,
              "[AGVC-05] toggling AGVCISDEBUG via virtual command keeps strategy CRC32 identical");

        // 退出调试态恢复正常
        togDbg.OPERTYPE = arp::scada::oper_type::Trip;
        rtdb.writeVirtualDown(togDbg);
        simUtcMs += 1000;
        simMonoMs += 1000;
        pushPlantToRtdb(pkg, plant, &rtdb, simUtcMs);
        runtime.tick(simUtcMs, simMonoMs);
        arp::rtdb::ControlResult tmpRes = arp::rtdb::ControlResult::empty();
        while (rtdb.popControlResult(&tmpRes)) {
        }

        // 备机先同步有效镜像（含正常目标与不匹配 CRC），随后注入 Invalid/NaN 镜像与无效 CRC
        rtdb.publishNodeRole(arp::rtdb::NodeRoleStandby, 4, simMonoMs, true);
        peerMirrors.clear();
        addMirror(9001, 19.5);
        addMirror(9007, 0.75);
        addMirror(9009, 19.0);
        addMirror(9011, static_cast<double>(crcBeforeToggle ^ 0x0F0F0F0Fu));
        rtdb.updateYcImages(peerMirrors);
        simUtcMs += 1000;
        simMonoMs += 1000;
        pushPlantToRtdb(pkg, plant, &rtdb, simUtcMs);
        runtime.tick(simUtcMs, simMonoMs);

        std::vector<arp::rtdb::AnalogValue> badMirrors;
        {
            arp::rtdb::AnalogValue nanP = arp::rtdb::AnalogValue::empty();
            nanP.YCSIGNALID = 9001;
            nanP.REALVALUE = std::numeric_limits<double>::quiet_NaN();
            nanP.CURRENTTIMETAG = simUtcMs + 1000;
            badMirrors.push_back(nanP);

            arp::rtdb::AnalogValue invI = arp::rtdb::AnalogValue::empty();
            invI.YCSIGNALID = 9007;
            invI.REALVALUE = 999.0;
            invI.STATUS = arp::scada::quality::Invalid;
            invI.CURRENTTIMETAG = simUtcMs + 1000;
            badMirrors.push_back(invI);

            arp::rtdb::AnalogValue invCrc = arp::rtdb::AnalogValue::empty();
            invCrc.YCSIGNALID = 9011;
            invCrc.REALVALUE = 0.0;
            invCrc.STATUS = arp::scada::quality::Invalid;
            invCrc.CURRENTTIMETAG = simUtcMs + 1000;
            badMirrors.push_back(invCrc);
        }
        rtdb.updateYcImages(badMirrors);
        simUtcMs += 1000;
        simMonoMs += 1000;
        pushPlantToRtdb(pkg, plant, &rtdb, simUtcMs);
        runtime.tick(simUtcMs, simMonoMs);
        eng = runtime.findEngine(301);
        check(std::isfinite(eng->activePTargetMw()) &&
                  std::fabs(eng->activePTargetMw() - 19.5) < 1e-6 &&
                  std::fabs(eng->agcIntegralMw() - 0.75) < 1e-6,
              "[AGVC-05] Runtime standby rejects NaN and quality::Invalid peer mirror YCs");

        // 升主后先前不匹配的 CRC 不得被无效 CRC 镜像清零，仍应联锁退开环
        rtdb.publishNodeRole(arp::rtdb::NodeRoleMaster, 5, simMonoMs + 1000, true);
        simUtcMs += 1000;
        simMonoMs += 1000;
        pushPlantToRtdb(pkg, plant, &rtdb, simUtcMs);
        runtime.tick(simUtcMs, simMonoMs);
        check(runtime.findEngine(301)->crcLocked(),
              "[AGVC-05] invalid peer CRC YC did not clear m_lastPeerCrc; promotion still locks");
    }

    // 7. [AGVC-03] 机组表仅填 EQUIPID、未填 BAYID/SITEID（均为 0）时，Runtime 仍须经 CFGEQUIP/CFGBAY
    //    反查归属并命中同间隔挂牌闭锁（102 零发令）。
    {
        // 先解锁主机并把 2 号逆变器（EQUIPID=102）的 BAYID/SITEID 置 0，同时清除原设备挂牌改为间隔挂牌。
        check(db->exec(QStringLiteral(
                           "UPDATE \"CFGAGVCUNIT\" SET \"BAYID\" = 0, \"SITEID\" = 0 "
                           "WHERE \"AGVCADJUSTOBJID\" = 301 AND \"UNITID\" = 2"),
                       &err) &&
                  db->exec(QStringLiteral("DELETE FROM \"HISSIGNDATA\""), &err) &&
                  db->exec(QStringLiteral(
                               "INSERT INTO \"CFGSIGNMODEL\" (\"SIGNID\", \"SIGNNAME\", \"BANOBJECT\", "
                               "\"BANTYPE\", \"ORGSIZEX\", \"ORGSIZEY\", \"SHOWTYPE\") "
                               "VALUES (2, '间隔检修禁操', 1, 1, 64, 32, 1)"),
                           &err) &&
                  db->exec(QStringLiteral(
                               "INSERT INTO \"HISSIGNDATA\" (\"ID\", \"MODELID\", \"EQUIPID\", "
                               "\"POINTX\", \"POINTY\", \"SIZEX\", \"SIZEY\", \"SIGNONLINE\", \"OVERTIME\") "
                               "VALUES (601, 2, 101, 0, 0, 10, 10, 1, NULL)"),
                           &err),
              "[AGVC-03] set unit 2 BAYID=0/SITEID=0 and place bay-level sign on bay 11 (via equip 101)");
        rtdb.publishConfigVersion(ver1 + 9000);
        rtdb.bumpSignGeneration();
        drainMailboxAndAck(&rtdb, simMonoMs);  // 清空前序测试遗留在邮箱中的旧未确认请求

        const quint64 sentBeforeBaySign = runtime.stats().setpointsWritten;
        simUtcMs += 1000;
        simMonoMs += 1000;
        rtdb.publishNodeRole(arp::rtdb::NodeRoleMaster, 5, simMonoMs, true);
        pushPlantToRtdb(pkg, plant, &rtdb, simUtcMs);
        runtime.tick(simUtcMs, simMonoMs);
        const QVector<arp::rtdb::AutoSetpointRequest> bayReqs = drainMailboxAndAck(&rtdb, simMonoMs);
        check(runtime.findEngine(301) != nullptr && !runtime.findEngine(301)->crcLocked() &&
                  (runtime.findEngine(301)->lastLockMask() & LockNoHealthyUnit) != 0u &&
                  bayReqs.isEmpty() && runtime.stats().setpointsWritten == sentBeforeBaySign,
              "[AGVC-03] unit with BAYID=0/SITEID=0 is blocked by bay sign via CFGEQUIP/CFGBAY");
    }

    // 8. [SEAM-03 & AGVC-06]：
    //    - 无关表（CFGUSER）经 OnlineModifyLog 提交并发布 configStamp 时不触发 AGVC 查库重装；
    //    - 在线将 SYSINFOTABLE.AGVCON 置回 0 后，虚装置状态遥信 agcOnYxId(9101)/avcOnYxId(9102) 必须刷新为 0（不冻结在 1）；
    //    - 自动遥调邮箱槽满（kNoSlot）写失败时不得提前提交 m_lastCmdP，槽位释放后下一拍自动补发。
    {
        // 先解除挂牌使对象恢复正常投运，确认 9101/9102 为 1
        check(db->exec(QStringLiteral("DELETE FROM \"HISSIGNDATA\""), &err),
              "[AGVC-06] clear signs before AGVCON=0 status refresh check");
        rtdb.bumpSignGeneration();
        simUtcMs += 1000;
        simMonoMs += 1000;
        rtdb.publishNodeRole(arp::rtdb::NodeRoleMaster, 5, simMonoMs, true);
        pushPlantToRtdb(pkg, plant, &rtdb, simUtcMs);
        runtime.tick(simUtcMs, simMonoMs);
        arp::rtdb::DigitalValue agcYxBefore = arp::rtdb::DigitalValue::empty();
        arp::rtdb::DigitalValue avcYxBefore = arp::rtdb::DigitalValue::empty();
        check(rtdb.readYx(9101, &agcYxBefore) && static_cast<int>(agcYxBefore.REALVALUE) == 1 &&
                  rtdb.readYx(9102, &avcYxBefore) && static_cast<int>(avcYxBefore.REALVALUE) == 1,
              "[AGVC-06] agcOnYx=1 and avcOnYx=1 while AGVCON=1");

        // SEAM-03：提交无关表 CFGSYSUSER 改库版本，configReloads 必须保持不变
        const quint64 reloadsBeforeUnrelated = runtime.stats().configReloads;
        arp::operate::OnlineModifyLog modLog(db);
        arp::operate::OnlineModifyRequest unReq;
        unReq.summary = QStringLiteral("修改无关表CFGSYSUSER");
        unReq.modifyUser = QStringLiteral("tester");
        unReq.saveUser = QStringLiteral("tester");
        unReq.changes.append(
            arp::operate::OnlineModifyChange::update(QStringLiteral("CFGSYSUSER"), 1));
        qint64 unVer = 0;
        check(modLog.commit(unReq, &unVer, &err) && unVer > 0,
              "[SEAM-03] commit unrelated CFGSYSUSER change via OnlineModifyLog");
        rtdb.publishConfigVersion(unVer);
        simUtcMs += 1000;
        simMonoMs += 1000;
        rtdb.publishNodeRole(arp::rtdb::NodeRoleMaster, 5, simMonoMs, true);
        pushPlantToRtdb(pkg, plant, &rtdb, simUtcMs);
        runtime.tick(simUtcMs, simMonoMs);
        check(runtime.stats().configReloads == reloadsBeforeUnrelated,
              "[SEAM-03] unrelated table OnlineModifyLog does NOT trigger AGVC config reload");

        // 在线关闭 SYSINFOTABLE.AGVCON=0 并经 OnlineModifyLog 发布：物理 0 发令，且 9101/9102 立即刷新为 0！
        arp::operate::OnlineModifyRequest offReq;
        offReq.summary = QStringLiteral("关闭站级AGVCON");
        offReq.modifyUser = QStringLiteral("tester");
        offReq.saveUser = QStringLiteral("tester");
        offReq.changes.append(
            arp::operate::OnlineModifyChange::update(QStringLiteral("SYSINFOTABLE"), 1));
        qint64 offVer = 0;
        check(modLog.commit(
                  offReq,
                  [&](QString* applyErr) {
                      return db->exec(QStringLiteral("UPDATE \"SYSINFOTABLE\" SET \"AGVCON\" = 0"),
                                      applyErr);
                  },
                  &offVer, &err)
                  && offVer > unVer,
              "[AGVC-06] turn off SYSINFOTABLE.AGVCON=0 via OnlineModifyLog");
        rtdb.publishConfigVersion(offVer);
        drainMailboxAndAck(&rtdb, simMonoMs);
        const quint64 sentBeforeOff = runtime.stats().setpointsWritten;
        simUtcMs += 1000;
        simMonoMs += 1000;
        rtdb.publishNodeRole(arp::rtdb::NodeRoleMaster, 5, simMonoMs, true);
        pushPlantToRtdb(pkg, plant, &rtdb, simUtcMs);
        runtime.tick(simUtcMs, simMonoMs);
        arp::rtdb::DigitalValue agcYxAfter = arp::rtdb::DigitalValue::empty();
        arp::rtdb::DigitalValue avcYxAfter = arp::rtdb::DigitalValue::empty();
        check(!runtime.systemAgvcOn() && runtime.stats().setpointsWritten == sentBeforeOff &&
                  rtdb.readYx(9101, &agcYxAfter) && static_cast<int>(agcYxAfter.REALVALUE) == 0 &&
                  rtdb.readYx(9102, &avcYxAfter) && static_cast<int>(avcYxAfter.REALVALUE) == 0,
              "[AGVC-06] AGVCON=0 emits 0 setpoints while refreshing agcOnYx/avcOnYx to 0");

        // 恢复 AGVCON=1 供后续多进程命令行冒烟使用
        arp::operate::OnlineModifyRequest onReq = offReq;
        onReq.summary = QStringLiteral("恢复站级AGVCON");
        qint64 onVer = 0;
        check(modLog.commit(
                  onReq,
                  [&](QString* applyErr) {
                      return db->exec(QStringLiteral("UPDATE \"SYSINFOTABLE\" SET \"AGVCON\" = 1"),
                                      applyErr);
                  },
                  &onVer, &err),
              "[AGVC-06] restore SYSINFOTABLE.AGVCON=1");
    }

    runtime.stop();
    rtdb.close();

    // 8b. [AGVC-06] 邮箱槽满（autoSetpointSlots=1，先被其他点占满）导致 writeAutoSetpoints 失败时，
    //     严禁提前更新 m_lastCmdP；待槽位充足重开后下一拍必须补发，绝不因误记 m_lastCmdP 而静默丢令。
    {
        arp::rtdb::Capacity tinyCap;
        tinyCap.analogPoints = 128;
        tinyCap.digitalPoints = 128;
        tinyCap.ycQueue = 64;
        tinyCap.yxQueue = 64;
        tinyCap.autoSetpointSlots = 1;
        tinyCap.virtualDownQueue = 16;
        check(rtdb.open(tinyCap) == arp::rtdb::kOk,
              "[AGVC-06] open tiny RTDB with autoSetpointSlots=1");

        // 用无关目标点占满唯一的邮箱槽位，使 AGVC 目标写入返回 kNoSlot
        std::vector<arp::rtdb::AutoSetpointRequest> blocker(1);
        blocker[0] = arp::rtdb::AutoSetpointRequest::empty();
        blocker[0].targetKind = arp::rtdb::SetpointTargetArpSet;
        blocker[0].targetId = 999999;
        blocker[0].value = 1.0;
        blocker[0].CONTROLTYPE = 6;
        blocker[0].validUntilMonoMs = simMonoMs + 60000;
        check(rtdb.writeAutoSetpoints(&blocker) == 1,
              "[AGVC-06] occupy single autoSetpoint mailbox slot");

        Runtime tinyRt;
        RuntimeConfig tinyCfg;
        tinyCfg.externalRtdb = &rtdb;
        tinyCfg.externalDb = db;
        tinyCfg.requireFrontBeat = true;
        check(tinyRt.start(tinyCfg, &err), "[AGVC-06] start Runtime against full mailbox");
        PlantSimulator p2(pkg);
        p2.setInitialOutput(0, 2.0, 0.0);
        p2.setInitialOutput(1, 2.0, 0.0);
        p2.setInitialOutput(2, 0.0, 0.0);

        simUtcMs += 1000;
        simMonoMs += 1000;
        rtdb.publishNodeRole(arp::rtdb::NodeRoleMaster, 6, simMonoMs, true);
        pushPlantToRtdb(pkg, p2, &rtdb, simUtcMs);
        tinyRt.tick(simUtcMs, simMonoMs);
        check(tinyRt.stats().setpointsWritten == 0,
              "[AGVC-06] full mailbox blocks setpoint write (0 written)");

        // 保持同一 tinyRt（同一 Engine 内存状态！）不重启，仅扩容重开底层 RTDB，下一拍必须自动重发！
        rtdb.close();
        tinyCap.autoSetpointSlots = 16;
        check(rtdb.open(tinyCap) == arp::rtdb::kOk,
              "[AGVC-06] reopen RTDB with free autoSetpointSlots=16");
        simUtcMs += 1500;
        simMonoMs += 1500;
        rtdb.publishNodeRole(arp::rtdb::NodeRoleMaster, 6, simMonoMs, true);
        pushPlantToRtdb(pkg, p2, &rtdb, simUtcMs);
        tinyRt.tick(simUtcMs, simMonoMs);
        check(tinyRt.stats().setpointsWritten >= 2,
              "[AGVC-06] Engine retries previously failed setpoints because m_lastCmdP/Q was not "
              "prematurely committed");
        tinyRt.stop();
        rtdb.close();
    }
}

void runMultiProcessPluginSmoke(const QString& iniPath, const QString& tempDir,
                                const QString& rtdbModule, const QString& agvcModule)
{
    using namespace arp::agvc;
    // 1. 导出 .arpctl 并使用 arp_service --module arp_mod_agvc -- --validate-package 校验。
    const QString pkgFile = QDir(tempDir).filePath(QStringLiteral("smoke.arpctl"));
    QString err;
    check(PackageCodec::savePackageFile(pkgFile, makeLoopPackage(), &err),
          "save smoke .arpctl package file");

    {
        QString prog;
        QStringList args;
        arp::core::resolveServiceLaunch(
            agvcModule, QStringList() << QStringLiteral("--validate-package") << pkgFile, &prog,
            &args);
        QProcess proc;
        proc.setProcessChannelMode(QProcess::MergedChannels);
        proc.start(prog, args);
        check(proc.waitForFinished(15000) && proc.exitCode() == 0,
              "arp_mod_agvc --validate-package exits 0");
        const QByteArray out = proc.readAll();
        check(out.contains("OK object=301") && out.contains("crc32=0x"),
              "arp_mod_agvc --validate-package prints object summary and CRC32");
    }

    // 1b. --show-config 与 --set-param 在线关系表读写命令行冒烟。
    {
        QString prog;
        QStringList args;
        arp::core::resolveServiceLaunch(
            agvcModule,
            QStringList() << QStringLiteral("--show-config") << QStringLiteral("--db-config")
                          << iniPath << QStringLiteral("--object-id") << QStringLiteral("301"),
            &prog, &args);
        QProcess proc;
        proc.setProcessChannelMode(QProcess::MergedChannels);
        proc.start(prog, args);
        check(proc.waitForFinished(15000) && proc.exitCode() == 0,
              "arp_mod_agvc --show-config exits 0");
        const QByteArray out = proc.readAll();
        check(out.contains("OBJECT id=301") && out.contains("source=relational") &&
                  out.contains("deadbandMw=0.35"),
              "arp_mod_agvc --show-config prints relational AGVC config");
    }
    {
        QString prog;
        QStringList args;
        arp::core::resolveServiceLaunch(
            agvcModule,
            QStringList() << QStringLiteral("--set-param") << QStringLiteral("agc.rampMwPerMin=90")
                          << QStringLiteral("--db-config") << iniPath
                          << QStringLiteral("--object-id") << QStringLiteral("301")
                          << QStringLiteral("--operator") << QStringLiteral("现场运维"),
            &prog, &args);
        QProcess proc;
        proc.setProcessChannelMode(QProcess::MergedChannels);
        proc.start(prog, args);
        check(proc.waitForFinished(15000) && proc.exitCode() == 0,
              "arp_mod_agvc --set-param exits 0");
        const QByteArray out = proc.readAll();
        check(out.contains("UPDATED object=301 agc.rampMwPerMin=90"),
              "arp_mod_agvc --set-param updates CFGAGVCPARAM and prints new version/CRC32");
    }

    // 2. 启动 arp_mod_rtdbmng + arp_mod_agvc 真实双进程共享内存段冒烟。
    const QString instance =
        QStringLiteral("agvc_loop_%1_%2")
            .arg(QCoreApplication::applicationPid())
            .arg(QRandomGenerator::global()->generate() & 0xFFFFu);

    QProcess rtdbProc;
    rtdbProc.setProcessChannelMode(QProcess::MergedChannels);
    arp::core::prepareGracefulStop(&rtdbProc);
    QString rtdbProg;
    QStringList rtdbArgs;
    arp::core::resolveServiceLaunch(
        rtdbModule,
        QStringList() << QStringLiteral("--instance") << instance << QStringLiteral("--analog")
                      << QStringLiteral("64") << QStringLiteral("--digital")
                      << QStringLiteral("64") << QStringLiteral("--power")
                      << QStringLiteral("16"),
        &rtdbProg, &rtdbArgs);
    rtdbProc.start(rtdbProg, rtdbArgs);
    QByteArray rtdbOut;
    check(rtdbProc.waitForStarted(10000) &&
              waitForOutputToken(&rtdbProc, QByteArray("ARP_READY"), 15000, &rtdbOut),
          "arp_mod_rtdbmng host process started and printed ARP_READY");

    QProcess agvcProc;
    agvcProc.setProcessChannelMode(QProcess::MergedChannels);
    arp::core::prepareGracefulStop(&agvcProc);
    QString agvcProg;
    QStringList agvcArgs;
    arp::core::resolveServiceLaunch(
        agvcModule,
        QStringList() << QStringLiteral("--instance") << instance << QStringLiteral("--db-config")
                      << iniPath << QStringLiteral("--tick-ms") << QStringLiteral("100")
                      << QStringLiteral("--run-for-ms") << QStringLiteral("500"),
        &agvcProg, &agvcArgs);
    agvcProc.start(agvcProg, agvcArgs);
    QByteArray agvcOut;
    check(agvcProc.waitForStarted(10000) &&
              waitForOutputToken(&agvcProc, QByteArray("ARP_READY"), 15000, &agvcOut),
          "arp_mod_agvc service plugin started and printed ARP_READY");

    check(agvcProc.waitForFinished(15000) && agvcProc.exitCode() == 0,
          "arp_mod_agvc exited cleanly after --run-for-ms");

    // 附着共享段确认 controlBeatMs 已由 arp_mod_agvc 写入。
    arp::rtdb::RtdbMng& rtdb = arp::rtdb::RtdbMng::instance();
    check(rtdb.attachShared(instance.toStdString()) == arp::rtdb::kOk && rtdb.controlBeatMs() > 0,
          "arp_mod_agvc updated RtdbMng::controlBeatMs() in shared memory");
    rtdb.close();

    if (!arp::core::requestGracefulStop(&rtdbProc) || !rtdbProc.waitForFinished(5000)) {
        rtdbProc.kill();
        rtdbProc.waitForFinished(5000);
    }
}

}  // namespace

int main(int argc, char* argv[])
{
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);

    arp::core::Cli cli(
        kProgramName,
        "用法：arp_agvc_loop_check <arp_db_sqlite> <01_schema.sql> <arp_mod_rtdbmng> <arp_mod_agvc>");
    int exitCode = arp::core::kExitOk;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }

    const std::vector<std::string>& pos = cli.positional();
    if (pos.size() < 4) {
        std::fprintf(stderr, "%s: need 4 positional arguments\n", kProgramName);
        return arp::core::kExitUsage;
    }

    QTemporaryDir tempDir;
    check(tempDir.isValid(), "QTemporaryDir valid");

    const QString driverPath = QString::fromStdString(pos[0]);
    const QString schemaPath = QString::fromStdString(pos[1]);
    const QString rtdbModule = QString::fromStdString(pos[2]);
    const QString agvcModule = QString::fromStdString(pos[3]);

    const QString iniPath = QDir(tempDir.path()).filePath(QStringLiteral("agvc_loop.ini"));
    {
        QFile f(iniPath);
        check(f.open(QIODevice::WriteOnly | QIODevice::Text), "create sqlite ini");
        QByteArray content;
        content += "driver=sqlite\nlibrary=" + driverPath.toUtf8() + "\nhost=\nport=0\n";
        content += "database=" +
                   QDir(tempDir.path()).filePath(QStringLiteral("agvc_loop.db")).toUtf8() +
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
        runInProcLoopSuite(&db);
        db.close();
    }

    runMultiProcessPluginSmoke(iniPath, tempDir.path(), rtdbModule, agvcModule);

    std::printf("%s: passed=%d failed=%d\n", kProgramName, g_passed, g_failed);
    return g_failed == 0 ? arp::core::kExitOk : arp::core::kExitFailure;
}
