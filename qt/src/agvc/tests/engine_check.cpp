// arp_agvc_engine_check：纯内存 AGVC 控制引擎自检（AGC 分配、AVC 两层无功、P/Q 功率圆、
// 一次调频双模、四级安全闭锁、品质/挂牌/人工保持拦截、虚装置命令裁决与主备 CRC 联锁）。

#include "arp/agvc/engine.h"
#include "arp/agvc/package.h"
#include "arp/agvc/plant_simulator.h"
#include "arp/core/cli.h"
#include "arp/core/text.h"
#include "arp/scada/quality.h"
#include "arp/scada/records.h"

#include <QtCore/QCoreApplication>

#include <cmath>
#include <cstdio>
#include <limits>
#include <string>

namespace {

const char kProgramName[] = "arp_agvc_engine_check";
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

arp::agvc::ObjectPackage makeBasePackage()
{
    using namespace arp::agvc;
    ObjectPackage pkg;
    pkg.objectId = 101;
    pkg.objectName = QStringLiteral("场站AGC_1");
    pkg.objectType = AdjustObjRenewableAgvc;
    pkg.siteId = 1;
    pkg.siteName = QStringLiteral("示例站");
    pkg.debugMode = false;
    pkg.remoteMode = true;

    pkg.gridPYcId = 1001;
    pkg.gridQYcId = 1002;
    pkg.gridVYcId = 1003;
    pkg.gridFreqYcId = 1004;
    pkg.gridBreakerYxId = 2001;
    pkg.emergencyStopYxId = 2002;
    pkg.dataBeatTimeoutMs = 2500;
    pkg.sampleMaxAgeMs = 5000;
    pkg.setpointTtlMs = 3000;

    pkg.agc.enabled = true;
    pkg.agc.targetSource = AgcTargetSource::Schedule;
    pkg.agc.allocPolicy = AgcAllocPolicy::EqualMargin;
    pkg.agc.scheduleTargetMw = 15.0;
    pkg.agc.pMinStationMw = 0.0;
    pkg.agc.pMaxStationMw = 30.0;
    pkg.agc.deadbandMw = 0.1;
    pkg.agc.rampMwPerMin = 600.0;  // 10 MW/s，便于单拍测试
    pkg.agc.kp = 0.0;
    pkg.agc.ki = 0.0;
    pkg.agc.integralLimitMw = 20.0;
    pkg.agc.periodMs = 1000;

    pkg.avc.enabled = false;
    pkg.avc.mode = AvcMode::Reactive;
    pkg.avc.pqPolicy = PqConflictPolicy::ActivePriority;
    pkg.avc.targetVoltageKv = 35.0;
    pkg.avc.targetReactiveMvar = 0.0;
    pkg.avc.vMinKv = 32.0;
    pkg.avc.vMaxKv = 38.0;
    pkg.avc.vEmergLowKv = 33.0;
    pkg.avc.vEmergHighKv = 37.2;
    pkg.avc.qMinStationMvar = -20.0;
    pkg.avc.qMaxStationMvar = 20.0;
    pkg.avc.vDeadbandKv = 0.05;
    pkg.avc.qDeadbandMvar = 0.1;
    pkg.avc.vGainMvarPerKv = 20.0;
    pkg.avc.kp = 0.0;
    pkg.avc.ki = 0.0;
    pkg.avc.integralLimitMvar = 15.0;
    pkg.avc.svgReserveRatio = 0.70;
    pkg.avc.svgTransferStepMvar = 2.0;
    pkg.avc.periodMs = 1000;

    pkg.pfr.mode = PfrMode::External;
    pkg.pfr.nominalFreqHz = 50.0;
    pkg.pfr.deadbandHz = 0.03;
    pkg.pfr.droopRatio = 0.03;
    pkg.pfr.maxDeltaPMw = 10.0;
    pkg.pfr.externalActiveYxId = 2003;
    pkg.pfr.softwarePeriodMs = 50;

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
    u1.pRated = 10.0;
    u1.pMin = 0.0;
    u1.pMax = 10.0;
    u1.qMin = -6.0;
    u1.qMax = 6.0;
    u1.sRated = 11.0;
    u1.pDeadband = 0.02;
    u1.qDeadband = 0.02;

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
    u2.pRated = 20.0;
    u2.pMax = 20.0;
    u2.sRated = 21.0;

    pkg.units.append(u1);
    pkg.units.append(u2);
    pkg.crc32 = PackageCodec::computePackageCrc32(pkg, &pkg.sha256);
    return pkg;
}

arp::agvc::TickInput makeHealthyInput(const arp::agvc::ObjectPackage& pkg, double p1, double p2,
                                      double q1, double q2, qint64 tMs)
{
    using namespace arp::agvc;
    TickInput in;
    in.nowUtcMs = 1700000000000LL + tMs;
    in.nowMonoMs = 100000 + tMs;
    in.effectiveRole = arp::rtdb::NodeRoleMaster;
    in.roleEpoch = 1;
    in.frontDataBeatUtcMs = in.nowUtcMs;
    in.requireFrontBeat = true;

    in.gridP.present = true;
    in.gridP.value = p1 + p2;
    in.gridP.monoMs = in.nowMonoMs;
    in.gridQ.present = true;
    in.gridQ.value = q1 + q2;
    in.gridQ.monoMs = in.nowMonoMs;
    in.gridV.present = true;
    in.gridV.value = 35.0;
    in.gridV.monoMs = in.nowMonoMs;
    in.gridFreq.present = true;
    in.gridFreq.value = 50.0;
    in.gridFreq.monoMs = in.nowMonoMs;

    in.gridBreaker.present = true;
    in.gridBreaker.value = 1;
    in.emergencyStop.present = true;
    in.emergencyStop.value = 0;
    in.externalPfrActive.present = true;
    in.externalPfrActive.value = 0;

    in.units.resize(pkg.units.size());
    for (int i = 0; i < pkg.units.size(); ++i) {
        in.units[i].pMeas.present = true;
        in.units[i].pMeas.value = (i == 0) ? p1 : p2;
        in.units[i].pMeas.monoMs = in.nowMonoMs;
        in.units[i].qMeas.present = true;
        in.units[i].qMeas.value = (i == 0) ? q1 : q2;
        in.units[i].qMeas.monoMs = in.nowMonoMs;
        in.units[i].online.present = true;
        in.units[i].online.value = 1;
    }
    return in;
}

double findSetpoint(const arp::agvc::TickOutput& out, qint64 targetId, bool* found)
{
    for (int i = 0; i < out.setpoints.size(); ++i) {
        if (out.setpoints.at(i).targetId == targetId) {
            if (found != nullptr) {
                *found = true;
            }
            return out.setpoints.at(i).value;
        }
    }
    if (found != nullptr) {
        *found = false;
    }
    return 0.0;
}

void testAgcAllocations()
{
    using namespace arp::agvc;
    // 1. 等裕度分配：u1(p=6, max=10 -> margin 4), u2(p=4, max=20 -> margin 16)，总加 +5 MW => u1 +1, u2 +4
    {
        ObjectPackage pkg = makeBasePackage();
        pkg.agc.allocPolicy = AgcAllocPolicy::EqualMargin;
        pkg.agc.scheduleTargetMw = 15.0;
        Engine eng(pkg);
        TickInput in = makeHealthyInput(pkg, 6.0, 4.0, 0.0, 0.0, 1000);
        const TickOutput out = eng.step(in);
        bool f1 = false, f2 = false;
        const double sp1 = findSetpoint(out, 7101, &f1);
        const double sp2 = findSetpoint(out, 7201, &f2);
        check(f1 && f2, "EqualMargin emits setpoints for both units");
        check(std::fabs(sp1 - 7.0) < 0.05 && std::fabs(sp2 - 8.0) < 0.05,
              "EqualMargin distributes delta strictly by remaining headroom");
    }

    // 2. 按额定容量等比例 + 饱和残差重分配：u1(p=9, rated=10, max=10), u2(p=10, rated=20, max=20), target=25 (+6 MW)
    //    u1 最多吸收 +1 MW 达满发 10，其余 +5 MW 由 u2 吸收到 15。
    {
        ObjectPackage pkg = makeBasePackage();
        pkg.agc.allocPolicy = AgcAllocPolicy::Proportional;
        pkg.agc.scheduleTargetMw = 25.0;
        Engine eng(pkg);
        TickInput in = makeHealthyInput(pkg, 9.0, 10.0, 0.0, 0.0, 1000);
        const TickOutput out = eng.step(in);
        bool f1 = false, f2 = false;
        const double sp1 = findSetpoint(out, 7101, &f1);
        const double sp2 = findSetpoint(out, 7201, &f2);
        check(f1 && f2, "Proportional emits setpoints for both units");
        check(std::fabs(sp1 - 10.0) < 0.05 && std::fabs(sp2 - 15.0) < 0.05,
              "Proportional redistributes saturation residual cleanly");
    }

    // 3. 优先级分配：u1 priority=10 先增满，u2 priority=20 接残差；降出力时 u2 先降。
    {
        ObjectPackage pkg = makeBasePackage();
        pkg.agc.allocPolicy = AgcAllocPolicy::Priority;
        pkg.agc.scheduleTargetMw = 16.0;
        Engine eng(pkg);
        TickInput in = makeHealthyInput(pkg, 5.0, 5.0, 0.0, 0.0, 1000);
        const TickOutput out = eng.step(in);
        bool f1 = false, f2 = false;
        const double sp1 = findSetpoint(out, 7101, &f1);
        const double sp2 = findSetpoint(out, 7201, &f2);
        check(f1 && f2 && std::fabs(sp1 - 10.0) < 0.05 && std::fabs(sp2 - 6.0) < 0.05,
              "Priority fills high-priority unit first on ramp-up");
    }
}

void testAvcTwoLayerAndPqCircle()
{
    using namespace arp::agvc;
    // 1. AVC 两层无功：SVG 先吸收动态增量；当 SVG 超出保留区（>70%），平稳置换至逆变器。
    {
        ObjectPackage pkg = makeBasePackage();
        pkg.agc.enabled = false;
        pkg.avc.enabled = true;
        pkg.avc.mode = AvcMode::Reactive;
        pkg.avc.targetReactiveMvar = 4.0;
        pkg.avc.svgReserveRatio = 0.70;
        pkg.avc.svgTransferStepMvar = 2.0;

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
        svg.qDeadband = 0.02;
        pkg.units.append(svg);

        Engine eng(pkg);
        TickInput in = makeHealthyInput(pkg, 5.0, 5.0, 0.0, 0.0, 1000);
        in.units[2].qMeas.present = true;
        in.units[2].qMeas.value = 0.0;
        in.units[2].qMeas.monoMs = in.nowMonoMs;
        in.units[2].online.present = true;
        in.units[2].online.value = 1;

        const TickOutput out1 = eng.step(in);
        bool fSvg = false, fInv1 = false;
        const double qSvg1 = findSetpoint(out1, 7302, &fSvg);
        findSetpoint(out1, 7102, &fInv1);
        check(fSvg && std::fabs(qSvg1 - 4.0) < 0.05 && !fInv1,
              "AVC absorbs moderate reactive step with SVG first");

        // SVG 已出力 9.0 Mvar（>7.0 保留区），目标维持 9.0 Mvar -> 触发向逆变器平滑置换
        pkg.avc.targetReactiveMvar = 9.0;
        Engine eng2(pkg);
        TickInput in2 = makeHealthyInput(pkg, 5.0, 5.0, 0.0, 0.0, 2000);
        in2.gridQ.value = 9.0;
        in2.units[2].qMeas.present = true;
        in2.units[2].qMeas.value = 9.0;
        in2.units[2].qMeas.monoMs = in2.nowMonoMs;
        in2.units[2].online.present = true;
        in2.units[2].online.value = 1;
        const TickOutput out2 = eng2.step(in2);
        bool fSvg2 = false, fInv2 = false;
        const double qSvg2 = findSetpoint(out2, 7302, &fSvg2);
        const double qInv1 = findSetpoint(out2, 7102, &fInv2);
        check(fSvg2 && qSvg2 < 8.5 && fInv2 && qInv1 > 0.5,
              "AVC smoothly transfers excess steady reactive from SVG to inverters");
    }

    // 2. P/Q 视在功率圆仲裁：ActivePriority vs VoltageEmergencyYield
    {
        ObjectPackage pkg = makeBasePackage();
        pkg.units.resize(1);
        pkg.units[0].pRated = 10.0;
        pkg.units[0].pMax = 10.0;
        pkg.units[0].sRated = 10.0;
        pkg.units[0].qMax = 8.0;
        pkg.units[0].qMin = -8.0;
        pkg.agc.enabled = true;
        pkg.agc.scheduleTargetMw = 9.5;
        pkg.avc.enabled = true;
        pkg.avc.mode = AvcMode::Voltage;
        pkg.avc.targetVoltageKv = 35.0;
        pkg.avc.vEmergLowKv = 33.0;
        pkg.avc.kp = 0.6;
        pkg.avc.pqPolicy = PqConflictPolicy::ActivePriority;

        Engine engActive(pkg);
        TickInput in = makeHealthyInput(pkg, 9.5, 0.0, 0.0, 0.0, 1000);
        in.gridP.value = 9.5;
        in.gridV.value = 32.5;  // 严重低电压，需要大无功支撑
        const TickOutput outA = engActive.step(in);
        const double pA = outA.trials.at(0).targetP;
        const double qA = outA.trials.at(0).targetQ;
        const double sA = std::sqrt(pA * pA + qA * qA);
        check(std::fabs(pA - 9.5) < 0.05 && sA <= 10.005,
              "PQ ActivePriority preserves active power and caps reactive inside S_N circle");

        pkg.avc.pqPolicy = PqConflictPolicy::VoltageEmergencyYield;
        Engine engYield(pkg);
        const TickOutput outY = engYield.step(in);
        const double pY = outY.trials.at(0).targetP;
        const double qY = outY.trials.at(0).targetQ;
        const double sY = std::sqrt(pY * pY + qY * qY);
        check(pY < 9.4 && qY > qA + 0.5 && sY <= 10.005,
              "PQ VoltageEmergencyYield yields active power for emergency reactive within S_N circle");
    }
}

void testPfrDualMode()
{
    using namespace arp::agvc;
    // 1. 外部硬件一调模式：低频 49.85Hz + 外部快频动作，冻结向下 AGC 指令防止反向拉扯。
    {
        ObjectPackage pkg = makeBasePackage();
        pkg.pfr.mode = PfrMode::External;
        pkg.agc.scheduleTargetMw = 10.0;  // 想要降出力（当前 16 MW）
        Engine eng(pkg);
        TickInput in = makeHealthyInput(pkg, 8.0, 8.0, 0.0, 0.0, 1000);
        in.gridFreq.value = 49.85;
        in.externalPfrActive.value = 1;
        const TickOutput out = eng.step(in);
        check((out.lockMask & LockExternalPfr) != 0u,
              "External PFR sets LockExternalPfr when hardware PFR is active");
        check(out.setpoints.isEmpty(),
              "External PFR freezes reverse AGC downward command during under-frequency");
    }

    // 2. 直连高速 PCS 软件 50ms 一调快环：低频 49.80Hz 下立即发 AutoPriorityFast 抢占遥调。
    {
        ObjectPackage pkg = makeBasePackage();
        pkg.pfr.mode = PfrMode::Software;
        pkg.pfr.droopRatio = 0.03;
        pkg.pfr.deadbandHz = 0.03;
        pkg.pfr.maxDeltaPMw = 8.0;
        pkg.units[0].kind = UnitKind::Pcs;
        pkg.units[0].fastEthernetPcs = true;
        pkg.agc.scheduleTargetMw = 10.0;
        Engine eng(pkg);
        TickInput in = makeHealthyInput(pkg, 5.0, 5.0, 0.0, 0.0, 50);
        in.gridFreq.value = 49.80;  // df = -0.20 Hz -> 应增发有功
        const TickOutput out = eng.step(in);
        check(out.pfrActive && out.fastPreempt, "Software PFR activates fast preempt on low freq");
        bool foundFast = false;
        for (int i = 0; i < out.setpoints.size(); ++i) {
            if (out.setpoints.at(i).targetId == 7101 &&
                out.setpoints.at(i).priority == arp::rtdb::AutoPriorityFast &&
                (out.setpoints.at(i).flags & arp::rtdb::AutoFlagFast) != 0 &&
                out.setpoints.at(i).value > 5.5) {
                foundFast = true;
            }
        }
        check(foundFast, "Software PFR sends AutoPriorityFast upward setpoint to direct PCS");
    }

    // 3. [AGVC-01] 软件一次调频 50ms 持续低频不叠加冲顶、锁存 P_base 并与慢环周期/积分解耦。
    {
        ObjectPackage pkg = makeBasePackage();
        pkg.pfr.mode = PfrMode::Software;
        pkg.pfr.droopRatio = 0.03;
        pkg.pfr.deadbandHz = 0.03;
        pkg.pfr.maxDeltaPMw = 8.0;
        pkg.agc.periodMs = 1000;
        pkg.agc.scheduleTargetMw = 11.0;
        pkg.agc.rampMwPerMin = 600.0;
        pkg.agc.kp = 0.0;
        pkg.agc.ki = 0.5;
        pkg.units[0].kind = UnitKind::Pcs;
        pkg.units[0].fastEthernetPcs = true;
        Engine eng(pkg);

        // 先走一拍 1000ms 慢环 AGC，建立基准 m_lastAgcMonoMs=101000 与非零积分。
        TickInput baseIn = makeHealthyInput(pkg, 5.0, 5.0, 0.0, 0.0, 1000);
        const TickOutput baseOut = eng.step(baseIn);
        const double integralBefore = eng.agcIntegralMw();
        check(baseOut.agcActive && integralBefore > 0.4,
              "[AGVC-01] baseline slow AGC updates integrator before PFR event");

        // 连续 19 拍 50ms 低频 49.80Hz（PCS 跟随目标反馈到 pMeas）：
        // 理论 deltaP = -(-0.17 / 50.0) / 0.03 * 10.0 = +1.1333 MW，锁存 P_base=5.0 -> 稳态目标 6.1333 MW。
        double pcsMeas = 5.0;
        bool targetStayedBounded = true;
        bool slowUnitUntouched = true;
        bool integralUnpolluted = true;
        int steadyResends = 0;
        for (int k = 1; k <= 19; ++k) {
            TickInput pfrIn = makeHealthyInput(pkg, pcsMeas, 5.0, 0.0, 0.0, 1000 + k * 50);
            pfrIn.gridFreq.value = 49.80;
            const TickOutput pfrOut = eng.step(pfrIn);
            const double t0 = pfrOut.trials.at(0).targetP;
            if (!pfrOut.pfrActive || !pfrOut.fastPreempt || std::fabs(t0 - 6.1333) > 0.02) {
                targetStayedBounded = false;
            }
            bool slowFound = false;
            findSetpoint(pfrOut, 7201, &slowFound);
            if (slowFound) {
                slowUnitUntouched = false;
            }
            if (std::fabs(eng.agcIntegralMw() - integralBefore) > 1e-9) {
                integralUnpolluted = false;
            }
            if (k >= 2 && !pfrOut.setpoints.isEmpty()) {
                ++steadyResends;
            }
            pcsMeas = t0;  // 模拟 PCS 在 50ms 内跟踪到新目标，验证绝不叠乘冲顶
        }
        check(targetStayedBounded,
              "[AGVC-01] sustained 20Hz software PFR stays at P_base+deltaP without runaway");
        check(slowUnitUntouched && integralUnpolluted && steadyResends == 0,
              "[AGVC-01] fastPreempt decouples slow integrator, spares slow units, and avoids identical spam");

        // t=2000ms 频率回到死区退出 PFR：慢环 m_lastAgcMonoMs 未被污染，应立即触发 agcActive，并清除锁存。
        TickInput recIn = makeHealthyInput(pkg, pcsMeas, 5.0, 0.0, 0.0, 2000);
        recIn.gridFreq.value = 50.00;
        const TickOutput recOut = eng.step(recIn);
        check(!recOut.pfrActive && !recOut.fastPreempt && recOut.agcActive,
              "[AGVC-01] exiting PFR clears latch and slow AGC fires on original 1000ms cadence");

        // 退出后新一次低频事件在 pMeas=7.0 上重新锁存 P_base=7.0 -> 目标约 8.1333 MW。
        TickInput pfrIn2 = makeHealthyInput(pkg, 7.0, 5.0, 0.0, 0.0, 2050);
        pfrIn2.gridFreq.value = 49.80;
        const TickOutput pfrOut2 = eng.step(pfrIn2);
        check(pfrOut2.fastPreempt && std::fabs(pfrOut2.trials.at(0).targetP - 8.1333) < 0.02,
              "[AGVC-01] subsequent PFR re-latches fresh P_base after previous exit");
    }

    // 4. [AGVC-01] m_agcOn=false 时软件 PFR 严禁凭 fastPreempt 每 50ms 绕死区刷写未变 pMeas 邮箱。
    {
        ObjectPackage pkg = makeBasePackage();
        pkg.agc.enabled = false;
        pkg.pfr.mode = PfrMode::Software;
        pkg.units[0].kind = UnitKind::Pcs;
        pkg.units[0].fastEthernetPcs = true;
        Engine eng(pkg);

        bool anySpam = false;
        for (int k = 1; k <= 5; ++k) {
            TickInput in = makeHealthyInput(pkg, 5.0, 5.0, 0.0, 0.0, k * 50);
            in.gridFreq.value = 49.80;
            const TickOutput out = eng.step(in);
            if (out.fastPreempt || !out.setpoints.isEmpty()) {
                anySpam = true;
            }
        }
        check(!anySpam,
              "[AGVC-01] m_agcOn=false emits zero setpoints and never spams unchanged pMeas");
    }
}

void testSafetyLocksAndVirtualCommands()
{
    using namespace arp::agvc;
    ObjectPackage pkg = makeBasePackage();
    pkg.agc.scheduleTargetMw = 20.0;

    // 1. 四级安全闭锁逐项核验
    {
        Engine eng(pkg);
        TickInput in = makeHealthyInput(pkg, 5.0, 5.0, 0.0, 0.0, 1000);
        in.effectiveRole = arp::rtdb::NodeRoleStandby;
        const TickOutput out = eng.step(in);
        check((out.lockMask & LockNotMaster) != 0u && out.setpoints.isEmpty() &&
                  out.virtualAnalogs.isEmpty(),
              "Standby role locks output and suppresses virtual writes");
    }
    {
        Engine eng(pkg);
        TickInput in = makeHealthyInput(pkg, 5.0, 5.0, 0.0, 0.0, 1000);
        in.frontDataBeatUtcMs = in.nowUtcMs - 5000;
        const TickOutput out = eng.step(in);
        check((out.lockMask & LockDataStale) != 0u && out.setpoints.isEmpty(),
              "Stale front heartbeat triggers LockDataStale and zero setpoints");
    }
    {
        Engine eng(pkg);
        TickInput in = makeHealthyInput(pkg, 5.0, 5.0, 0.0, 0.0, 1000);
        in.gridBreaker.value = 0;
        const TickOutput out = eng.step(in);
        check((out.lockMask & LockBreakerOpen) != 0u && out.setpoints.isEmpty(),
              "Open grid breaker triggers LockBreakerOpen and zero setpoints");
    }
    {
        Engine eng(pkg);
        TickInput in = makeHealthyInput(pkg, 5.0, 5.0, 0.0, 0.0, 1000);
        in.emergencyStop.value = 1;
        const TickOutput out = eng.step(in);
        check((out.lockMask & LockEmergencyStop) != 0u && out.setpoints.isEmpty(),
              "Emergency stop triggers LockEmergencyStop and zero setpoints");
    }
    {
        ObjectPackage dbgPkg = pkg;
        dbgPkg.debugMode = true;
        Engine eng(dbgPkg);
        TickInput in = makeHealthyInput(dbgPkg, 5.0, 5.0, 0.0, 0.0, 1000);
        const TickOutput out = eng.step(in);
        check((out.lockMask & LockDebugMode) != 0u && out.setpoints.isEmpty() &&
                  out.trials.size() == 2 && out.trials.at(0).targetP > 5.0,
              "AGVCISDEBUG=1 produces trial targets with strictly zero physical setpoints");
    }
    {
        Engine eng(pkg);
        TickInput in = makeHealthyInput(pkg, 5.0, 5.0, 0.0, 0.0, 1000);
        in.gridP.status = arp::scada::quality::Invalid;
        const TickOutput out = eng.step(in);
        check((out.lockMask & LockGridMeasureBad) != 0u && out.setpoints.isEmpty(),
              "Invalid quality on gridP triggers LockGridMeasureBad");
    }
    {
        Engine eng(pkg);
        TickInput in = makeHealthyInput(pkg, 5.0, 5.0, 0.0, 0.0, 1000);
        in.gridP.manualState = arp::rtdb::ManualStateSet;
        const TickOutput out = eng.step(in);
        check((out.lockMask & LockGridMeasureBad) != 0u && out.setpoints.isEmpty(),
              "Manual substituted gridP triggers LockGridMeasureBad");
    }
    {
        Engine eng(pkg);
        TickInput in = makeHealthyInput(pkg, 5.0, 5.0, 0.0, 0.0, 1000);
        in.gridP.monoMs = in.nowMonoMs - 8000;  // 超过 sampleMaxAgeMs=5000
        const TickOutput out = eng.step(in);
        check((out.lockMask & LockGridMeasureBad) != 0u && out.setpoints.isEmpty(),
              "Stale single-point sample age (>sampleMaxAgeMs) triggers LockGridMeasureBad");
    }
    {
        // 单机挂牌闭锁 + 人工保持剔除：u1 挂牌后 0 发令，u2 兜底吸收增量
        Engine eng(pkg);
        TickInput in = makeHealthyInput(pkg, 5.0, 5.0, 0.0, 0.0, 1000);
        in.units[0].signBlocked = true;
        const TickOutput out = eng.step(in);
        bool f1 = false, f2 = false;
        const double sp2 = findSetpoint(out, 7201, &f2);
        findSetpoint(out, 7101, &f1);
        check(!f1 && f2 && sp2 > 14.0,
              "Sign-blocked unit receives zero setpoints while healthy unit absorbs station demand");
    }

    // 2. 虚装置命令裁决（ACTCON+ / ACTCON-）
    {
        Engine eng(pkg);
        arp::rtdb::CommandValue cmd = arp::rtdb::CommandValue::empty();
        cmd.CTRLSIGNALID = 8001;
        cmd.targetKind = arp::rtdb::SetpointTargetArpSet;
        cmd.SETTINGVALUE = 22.5;
        cmd.controlStep = arp::scada::control_phase::Idle;
        cmd.source = arp::rtdb::CommandSourceDispatch;

        VirtualCmdDecision d1 =
            eng.handleVirtualCommand(cmd, arp::rtdb::NodeRoleMaster, 1700000001000LL);
        check(d1.handled && d1.accepted && std::fabs(eng.activePTargetMw() - 22.5) < 1e-6,
              "Virtual dispatch AGC target within bounds gets ACTCON+");

        cmd.SETTINGVALUE = 999.0;
        VirtualCmdDecision d2 =
            eng.handleVirtualCommand(cmd, arp::rtdb::NodeRoleMaster, 1700000002000LL);
        check(d2.handled && !d2.accepted, "Out-of-bounds virtual AGC target gets ACTCON-");

        // 切至就地后拒绝调度目标，但接受本站人机目标
        arp::rtdb::CommandValue remCmd = arp::rtdb::CommandValue::empty();
        remCmd.CTRLSIGNALID = 8104;
        remCmd.targetKind = arp::rtdb::SetpointTargetControl;
        remCmd.OPERTYPE = arp::scada::oper_type::Trip;
        remCmd.controlStep = arp::scada::control_phase::Executing;
        VirtualCmdDecision dRem =
            eng.handleVirtualCommand(remCmd, arp::rtdb::NodeRoleMaster, 1700000003000LL);
        check(dRem.handled && dRem.accepted && !eng.remoteMode(),
              "Virtual remote/local switch toggles to local mode");

        cmd.SETTINGVALUE = 18.0;
        VirtualCmdDecision dLocalRej =
            eng.handleVirtualCommand(cmd, arp::rtdb::NodeRoleMaster, 1700000004000LL);
        check(dLocalRej.handled && !dLocalRej.accepted,
              "Dispatch AGC target rejected in local mode (ACTCON-)");

        cmd.source = arp::rtdb::CommandSourceLocalHmi;
        VirtualCmdDecision dHmiOk =
            eng.handleVirtualCommand(cmd, arp::rtdb::NodeRoleMaster, 1700000005000LL);
        check(dHmiOk.handled && dHmiOk.accepted && std::fabs(eng.activePTargetMw() - 18.0) < 1e-6,
              "Local HMI AGC target accepted in local mode (ACTCON+)");

        VirtualCmdDecision dStandbyRej =
            eng.handleVirtualCommand(cmd, arp::rtdb::NodeRoleStandby, 1700000006000LL);
        check(dStandbyRej.handled && !dStandbyRej.accepted,
              "Standby node rejects virtual commands (ACTCON-)");

        // 3. [AGVC-02] 虚装置权限校验：就地态拒调度投退 AGC/AVC；debug/remote 一律拒调度命令。
        // 当前 eng 处于就地模式（remoteMode == false）。
        arp::rtdb::CommandValue agcEn = arp::rtdb::CommandValue::empty();
        agcEn.CTRLSIGNALID = 8101;
        agcEn.targetKind = arp::rtdb::SetpointTargetControl;
        agcEn.OPERTYPE = arp::scada::oper_type::Trip;
        agcEn.controlStep = arp::scada::control_phase::Executing;
        agcEn.source = arp::rtdb::CommandSourceDispatch;
        VirtualCmdDecision dDispAgcLocal =
            eng.handleVirtualCommand(agcEn, arp::rtdb::NodeRoleMaster, 1700000007000LL);
        check(dDispAgcLocal.handled && !dDispAgcLocal.accepted && eng.agcOn(),
              "[AGVC-02] dispatch AGC enable/disable rejected in local mode");

        arp::rtdb::CommandValue avcEn = agcEn;
        avcEn.CTRLSIGNALID = 8102;
        avcEn.OPERTYPE = arp::scada::oper_type::Close;
        VirtualCmdDecision dDispAvcLocal =
            eng.handleVirtualCommand(avcEn, arp::rtdb::NodeRoleMaster, 1700000008000LL);
        check(dDispAvcLocal.handled && !dDispAvcLocal.accepted && !eng.avcOn(),
              "[AGVC-02] dispatch AVC enable/disable rejected in local mode");

        // 调度企图强切远方（remoteModeCmdId=8104）一律拒绝
        arp::rtdb::CommandValue dispRem = agcEn;
        dispRem.CTRLSIGNALID = 8104;
        dispRem.OPERTYPE = arp::scada::oper_type::Close;
        VirtualCmdDecision dDispRem =
            eng.handleVirtualCommand(dispRem, arp::rtdb::NodeRoleMaster, 1700000009000LL);
        check(dDispRem.handled && !dDispRem.accepted && !eng.remoteMode(),
              "[AGVC-02] dispatch remoteMode switch unconditionally rejected");

        // 本站人机先切回远方并进入调试演练态
        arp::rtdb::CommandValue hmiRem = dispRem;
        hmiRem.source = arp::rtdb::CommandSourceLocalHmi;
        VirtualCmdDecision dHmiRem =
            eng.handleVirtualCommand(hmiRem, arp::rtdb::NodeRoleMaster, 1700000010000LL);
        arp::rtdb::CommandValue hmiDbg = hmiRem;
        hmiDbg.CTRLSIGNALID = 8103;
        hmiDbg.OPERTYPE = arp::scada::oper_type::Close;
        VirtualCmdDecision dHmiDbgOn =
            eng.handleVirtualCommand(hmiDbg, arp::rtdb::NodeRoleMaster, 1700000011000LL);
        check(dHmiRem.accepted && eng.remoteMode() && dHmiDbgOn.accepted && eng.debugMode(),
              "[AGVC-02] local HMI allowed to switch remoteMode and debugMode");

        // 远方态下调度仍不得退出调试演练态或强切就地，但允许投退 AGC/AVC
        arp::rtdb::CommandValue dispDbgOff = hmiDbg;
        dispDbgOff.OPERTYPE = arp::scada::oper_type::Trip;
        dispDbgOff.source = arp::rtdb::CommandSourceDispatch;
        VirtualCmdDecision dDispDbg =
            eng.handleVirtualCommand(dispDbgOff, arp::rtdb::NodeRoleMaster, 1700000012000LL);
        check(dDispDbg.handled && !dDispDbg.accepted && eng.debugMode(),
              "[AGVC-02] dispatch debugMode switch unconditionally rejected even in remote mode");

        VirtualCmdDecision dDispAvcRem =
            eng.handleVirtualCommand(avcEn, arp::rtdb::NodeRoleMaster, 1700000013000LL);
        check(dDispAvcRem.handled && dDispAvcRem.accepted && eng.avcOn(),
              "[AGVC-02] dispatch AVC enable accepted in remote mode");
    }
}

void testStandbyTrackingAndCrcInterlock()
{
    using namespace arp::agvc;
    ObjectPackage pkg = makeBasePackage();

    // 1. CRC 一致时备机跟踪并平滑升主
    {
        Engine standby(pkg);
        TickInput in = makeHealthyInput(pkg, 10.0, 10.0, 0.0, 0.0, 1000);
        in.effectiveRole = arp::rtdb::NodeRoleStandby;
        in.hasPeerMirror = true;
        in.peerActivePTarget = 24.0;
        in.peerAgcRamped = 22.0;
        in.peerAgcIntegral = 1.5;
        in.peerPackageCrc = pkg.crc32;
        standby.step(in);
        check(std::fabs(standby.activePTargetMw() - 24.0) < 1e-6 &&
                  std::fabs(standby.agcIntegralMw() - 1.5) < 1e-6,
              "Standby tracks peer target and PI integrator");

        in.nowMonoMs += 1000;
        in.nowUtcMs += 1000;
        in.effectiveRole = arp::rtdb::NodeRoleMaster;
        const TickOutput out = standby.step(in);
        check(!standby.crcLocked() && (out.lockMask & LockCrcMismatch) == 0u,
              "Promotion with matching CRC32 unlocks seamlessly without mismatch lock");
    }

    // 2. CRC 不一致时升主强制退开环并落 HTVQCLOG
    {
        Engine standby(pkg);
        TickInput in = makeHealthyInput(pkg, 10.0, 10.0, 0.0, 0.0, 1000);
        in.effectiveRole = arp::rtdb::NodeRoleStandby;
        in.hasPeerMirror = true;
        in.peerActivePTarget = 24.0;
        in.peerPackageCrc = pkg.crc32 ^ 0x12345678u;
        standby.step(in);

        in.nowMonoMs += 1000;
        in.nowUtcMs += 1000;
        in.effectiveRole = arp::rtdb::NodeRoleMaster;
        const TickOutput out = standby.step(in);
        check(standby.crcLocked() && (out.lockMask & LockCrcMismatch) != 0u &&
                  out.setpoints.isEmpty() && !out.logs.isEmpty(),
              "Promotion with mismatched CRC32 locks open-loop and emits HTVQCLOG");

        // 3. [AGVC-05] 旧主已宕机时，升主后运维热重载新策略包必须清除过期 m_lastPeerCrc 并解锁。
        ObjectPackage reloadedPkg = pkg;
        reloadedPkg.agc.scheduleTargetMw = 22.0;
        reloadedPkg.crc32 = PackageCodec::computePackageCrc32(reloadedPkg, &reloadedPkg.sha256);
        standby.reloadPackage(reloadedPkg, in.nowUtcMs + 1000);
        in.nowMonoMs += 1000;
        in.nowUtcMs += 1000;
        const TickOutput outUnlocked = standby.step(in);
        check(!standby.crcLocked() && (outUnlocked.lockMask & LockCrcMismatch) == 0u,
              "[AGVC-05] master hot-reload clears stale peer CRC and unlocks LockCrcMismatch");
    }

    // 4. [AGVC-05] 备机镜像含 NaN/Inf 不毒化目标与积分；缺失 CRC 时不清零已有 m_lastPeerCrc。
    {
        Engine standby(pkg);
        TickInput in = makeHealthyInput(pkg, 10.0, 10.0, 0.0, 0.0, 1000);
        in.effectiveRole = arp::rtdb::NodeRoleStandby;
        in.hasPeerMirror = true;
        in.peerActivePTarget = 24.0;
        in.peerAgcRamped = 22.0;
        in.peerAgcIntegral = 1.5;
        in.peerPackageCrc = pkg.crc32 ^ 0x55AA55AAu;
        standby.step(in);

        in.nowMonoMs += 1000;
        in.nowUtcMs += 1000;
        in.peerActivePTarget = std::numeric_limits<double>::quiet_NaN();
        in.peerActiveAvcTarget = std::numeric_limits<double>::infinity();
        in.peerAgcIntegral = std::numeric_limits<double>::quiet_NaN();
        in.peerAvcIntegral = -std::numeric_limits<double>::infinity();
        in.peerAgcRamped = std::numeric_limits<double>::quiet_NaN();
        in.hasPeerPackageCrc = false;
        in.peerPackageCrc = 0u;
        standby.step(in);
        check(std::isfinite(standby.activePTargetMw()) &&
                  std::fabs(standby.activePTargetMw() - 24.0) < 1e-6 &&
                  std::isfinite(standby.agcIntegralMw()) &&
                  std::fabs(standby.agcIntegralMw() - 1.5) < 1e-6,
              "[AGVC-05] NaN/Inf peer mirror values rejected without poisoning state");

        in.nowMonoMs += 1000;
        in.nowUtcMs += 1000;
        in.effectiveRole = arp::rtdb::NodeRoleMaster;
        const TickOutput outPromo = standby.step(in);
        check(standby.crcLocked() && (outPromo.lockMask & LockCrcMismatch) != 0u,
              "[AGVC-05] absent peer CRC preserves prior m_lastPeerCrc and still locks on mismatch");
    }
}

void testAgvc06Regressions()
{
    using namespace arp::agvc;

    // 1. AvcMode::PowerFactor 保留 gridQ 超前/滞后极性并带积分抗饱和。
    {
        ObjectPackage pkg = makeBasePackage();
        pkg.agc.enabled = false;
        pkg.avc.enabled = true;
        pkg.avc.mode = AvcMode::PowerFactor;
        pkg.avc.targetPowerFactor = 0.98;  // 滞后感性目标（要求 Q > 0，约 +4.06 Mvar @ P=20MW）
        pkg.avc.pfDeadband = 0.005;
        pkg.avc.kp = 0.5;
        pkg.avc.ki = 0.5;
        pkg.avc.integralLimitMvar = 15.0;

        Engine eng(pkg);
        // 实测 P=20MW, Q=-4.061Mvar（|cos phi|=0.98，但为超前容性负无功，与 +0.98 目标异号！）
        TickInput in = makeHealthyInput(pkg, 10.0, 10.0, -2.0305, -2.0305, 1000);
        const TickOutput out = eng.step(in);
        check(!out.setpoints.isEmpty() && out.trials.at(0).targetQ > 0.0,
              "[AGVC-06] PowerFactor mode distinguishes leading(-Q) from lagging(+Q) target");

        // 若目标本身为 -0.98（超前容性），实测 Q=-4.061Mvar 则精确落入死区不误调。
        pkg.avc.targetPowerFactor = -0.98;
        Engine engLead(pkg);
        const TickOutput outLead = engLead.step(in);
        check(outLead.setpoints.isEmpty(),
              "[AGVC-06] PowerFactor mode stays in deadband when negative Q matches negative PF target");

        // 抗积分饱和：给定极端无功需求超出机组上限（u1/u2 qMax=6+6=12，P=50MW @ PF=0.80 需 Q=37.5Mvar），
        // 饱和同向时积分项不得持续冲顶到 integralLimitMvar=15。
        pkg.avc.targetPowerFactor = 0.80;
        pkg.avc.qMaxStationMvar = 12.0;
        Engine engWindup(pkg);
        for (int k = 1; k <= 10; ++k) {
            TickInput wIn = makeHealthyInput(pkg, 25.0, 25.0, 6.0, 6.0, k * 1000);
            engWindup.step(wIn);
        }
        check(std::fabs(engWindup.avcIntegralMvar()) < 1e-6,
              "[AGVC-06] PowerFactor mode suppresses positive integral windup at stationQMaxMvar");
    }

    // 2. m_svgSaturated 跨拍持久化消除 1s/2s 紧急电压让渡震荡，并在 !agcDue 的 AVC 拍触发有功让渡发令。
    {
        ObjectPackage pkg = makeBasePackage();
        pkg.units.resize(1);
        pkg.units[0].pRated = 10.0;
        pkg.units[0].pMax = 10.0;
        pkg.units[0].sRated = 10.0;
        pkg.units[0].qMax = 8.0;
        pkg.units[0].qMin = -8.0;
        pkg.agc.enabled = true;
        pkg.agc.periodMs = 1000;
        pkg.agc.scheduleTargetMw = 9.5;
        pkg.avc.enabled = true;
        pkg.avc.periodMs = 2000;
        pkg.avc.mode = AvcMode::Voltage;
        pkg.avc.pqPolicy = PqConflictPolicy::VoltageEmergencyYield;
        pkg.avc.targetVoltageKv = 35.0;
        pkg.avc.vEmergLowKv = 33.0;
        pkg.avc.kp = 0.6;

        Engine eng(pkg);
        // t=1000ms：agcDue && avcDue 均触发，低电压 32.5kV 迫使有功让渡至 <= 6.5MW
        TickInput in1 = makeHealthyInput(pkg, 9.5, 0.0, 0.0, 0.0, 1000);
        in1.gridP.value = 9.5;
        in1.gridV.value = 32.5;
        const TickOutput out1 = eng.step(in1);
        for (int s = 0; s < out1.setpoints.size(); ++s) {
            eng.confirmSetpointDispatched(out1.setpoints.at(s).targetKind,
                                          out1.setpoints.at(s).targetId,
                                          out1.setpoints.at(s).value);
        }
        check(out1.trials.at(0).targetP < 7.0, "[AGVC-06] tick 1 emergency voltage yield lowers P");

        // t=2000ms：agcDue=true, avcDue=false（AVC 周期 2000ms 未到）-> 严禁因局部变量清零把 P 弹回 9.5MW！
        TickInput in2 = makeHealthyInput(pkg, out1.trials.at(0).targetP, 0.0,
                                         out1.trials.at(0).targetQ, 0.0, 2000);
        in2.gridP.value = out1.trials.at(0).targetP;
        in2.gridQ.value = out1.trials.at(0).targetQ;
        in2.gridV.value = 32.5;
        const TickOutput out2 = eng.step(in2);
        check(std::fabs(out2.trials.at(0).targetP - out1.trials.at(0).targetP) < 0.1,
              "[AGVC-06] persisted m_svgSaturated prevents 1s/2s emergency yield oscillation");

        // 反过来：agc.periodMs=2000, avc.periodMs=1000；在 !agcDue && avcDue 拍突发低电压，必须立即下发降有功指令！
        pkg.agc.periodMs = 2000;
        pkg.avc.periodMs = 1000;
        Engine engFastAvc(pkg);
        TickInput normalIn = makeHealthyInput(pkg, 9.5, 0.0, 0.0, 0.0, 1000);
        normalIn.gridP.value = 9.5;
        normalIn.gridV.value = 35.0;
        engFastAvc.step(normalIn);

        TickInput sagIn = makeHealthyInput(pkg, 9.5, 0.0, 0.0, 0.0, 2000);  // !agcDue, avcDue!
        sagIn.gridP.value = 9.5;
        sagIn.gridV.value = 32.5;
        const TickOutput sagOut = engFastAvc.step(sagIn);
        bool foundYieldP = false;
        const double spYieldP = findSetpoint(sagOut, 7101, &foundYieldP);
        check(!sagOut.agcActive && sagOut.avcActive && foundYieldP && spYieldP < 7.0,
              "[AGVC-06] emergency voltage yield dispatches lowered P setpoint even on !agcDue tick");
    }

    // 3. 先分配无功缺口 invDeltaQ，再做 SVG 裕度置换（避免先回退 SVG 导致满负荷无功缺额）。
    {
        ObjectPackage pkg = makeBasePackage();
        pkg.units.resize(1);  // 1 台逆变器 qMax=5.0 + 1 台 SVG qMax=10.0，总上限 15.0 Mvar
        pkg.units[0].qMin = -5.0;
        pkg.units[0].qMax = 5.0;
        pkg.units[0].sRated = 20.0;
        UnitConfig svg;
        svg.unitId = 3;
        svg.kind = UnitKind::Svg;
        svg.qMeasYcId = 1302;
        svg.onlineYxId = 2301;
        svg.qSetTargetKind = arp::rtdb::SetpointTargetArpSet;
        svg.qSetTargetId = 7302;
        svg.qSetControlType = arp::scada::control_type::SetpointFloat;
        svg.qMin = -10.0;
        svg.qMax = 10.0;
        svg.sRated = 10.0;
        svg.qDeadband = 0.02;
        pkg.units.append(svg);

        pkg.agc.enabled = false;
        pkg.avc.enabled = true;
        pkg.avc.mode = AvcMode::Reactive;
        pkg.avc.targetReactiveMvar = 15.0;
        pkg.avc.svgReserveRatio = 0.70;
        pkg.avc.svgTransferStepMvar = 2.0;

        Engine eng(pkg);
        TickInput in = makeHealthyInput(pkg, 5.0, 0.0, 0.0, 0.0, 1000);
        in.gridP.value = 5.0;
        in.gridQ.value = 0.0;
        in.units[1].qMeas.present = true;
        in.units[1].qMeas.value = 0.0;
        in.units[1].qMeas.monoMs = in.nowMonoMs;
        in.units[1].online.present = true;
        in.units[1].online.value = 1;

        const TickOutput out = eng.step(in);
        check(std::fabs(out.trials.at(0).targetQ - 5.0) < 0.05 &&
                  std::fabs(out.trials.at(1).targetQ - 10.0) < 0.05,
              "[AGVC-06] deficit invDeltaQ allocated before SVG pullback delivers full 15 Mvar");
    }

    // 4. stationQMaxMvar/MinMvar 计入不可调基础无功 fixedBaseQ。
    {
        ObjectPackage pkg = makeBasePackage();
        pkg.units.resize(1);  // 单台可调机组 qMax=6 Mvar，但并网点含不可调基础无功 +8 Mvar
        pkg.units[0].qMax = 6.0;
        pkg.units[0].qMin = -6.0;
        pkg.agc.enabled = false;
        pkg.avc.enabled = true;
        pkg.avc.mode = AvcMode::Reactive;
        pkg.avc.targetReactiveMvar = 12.0;
        pkg.avc.qMaxStationMvar = 20.0;
        pkg.avc.qMinStationMvar = -20.0;

        Engine eng(pkg);
        TickInput in = makeHealthyInput(pkg, 5.0, 0.0, 0.0, 0.0, 1000);
        in.gridP.value = 5.0;
        in.gridQ.value = 8.0;  // fixedBaseQ = 8.0 - 0.0 = +8.0 Mvar -> stationQMax = 14.0 Mvar
        const TickOutput out = eng.step(in);
        check(std::fabs(out.stationQMaxMvar - 14.0) < 0.05 &&
                  std::fabs(out.trials.at(0).targetQ - 4.0) < 0.05,
              "[AGVC-06] stationQ bounds include fixedBaseQ (+8 Mvar) and command +4 Mvar delta");
    }

    // 5. 硬闭锁（并网主开关分位）或停运期间复位斜坡与积分，消除恢复瞬间阶跃冲击。
    {
        ObjectPackage pkg = makeBasePackage();
        pkg.agc.scheduleTargetMw = 25.0;
        pkg.agc.rampMwPerMin = 120.0;  // 2 MW/s
        pkg.agc.kp = 0.2;
        pkg.agc.ki = 0.5;
        Engine eng(pkg);

        // 先正常走几拍建立高斜坡值与非零积分
        for (int k = 1; k <= 5; ++k) {
            TickInput runIn = makeHealthyInput(pkg, 10.0, 10.0, 0.0, 0.0, k * 1000);
            eng.step(runIn);
        }
        check(eng.agcIntegralMw() > 0.5, "[AGVC-06] integrator accumulated before breaker trip");

        // 并网开关跳闸触发硬闭锁 LockBreakerOpen -> 积分与斜坡必须立即清零复位
        TickInput tripIn = makeHealthyInput(pkg, 1.0, 1.0, 0.0, 0.0, 6000);
        tripIn.gridBreaker.value = 0;
        eng.step(tripIn);
        check(std::fabs(eng.agcIntegralMw()) < 1e-9,
              "[AGVC-06] LockBreakerOpen resets AGC integrator to zero");

        // 开关重合后现场出力仅 2.0 MW，首拍斜坡必须从当前 2.0 MW 平滑起步（<= 5 MW），严禁直跳 25 MW！
        TickInput recIn = makeHealthyInput(pkg, 1.0, 1.0, 0.0, 0.0, 7000);
        const TickOutput recOut = eng.step(recIn);
        const double totalTargetP =
            recOut.trials.at(0).targetP + recOut.trials.at(1).targetP;
        check(totalTargetP > 2.0 && totalTargetP < 6.0,
              "[AGVC-06] recovery after hard-block ramps smoothly from live gridP without jump");
    }
}

}  // namespace

int main(int argc, char* argv[])
{
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);

    arp::core::Cli cli(kProgramName, "用法：arp_agvc_engine_check");
    int exitCode = arp::core::kExitOk;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }

    testAgcAllocations();
    testAvcTwoLayerAndPqCircle();
    testPfrDualMode();
    testSafetyLocksAndVirtualCommands();
    testStandbyTrackingAndCrcInterlock();
    testAgvc06Regressions();

    std::printf("%s: passed=%d failed=%d\n", kProgramName, g_passed, g_failed);
    return g_failed == 0 ? arp::core::kExitOk : arp::core::kExitFailure;
}
