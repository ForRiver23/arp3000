#include "arp/agvc/engine.h"

#include "arp/agvc/package.h"
#include "arp/scada/quality.h"
#include "arp/scada/records.h"

#include <QtCore/QStringList>

#include <algorithm>
#include <cmath>
#include <vector>

namespace arp {
namespace agvc {

namespace {

double clampVal(double v, double lo, double hi)
{
    if (lo > hi) {
        return lo;
    }
    if (!std::isfinite(v)) {
        if (0.0 >= lo && 0.0 <= hi) {
            return 0.0;
        }
        return lo;
    }
    if (v < lo) {
        return lo;
    }
    if (v > hi) {
        return hi;
    }
    return v;
}

double round4(double v)
{
    return std::floor(v * 10000.0 + 0.5) / 10000.0;
}

bool isMasterRole(int role)
{
    return role == rtdb::NodeRoleMaster || role == rtdb::NodeRoleUnknown;
}

struct UnitSlot {
    int idx;
    double pMeas;
    double qMeas;
    double pMin;
    double pMax;
    double qMin;
    double qMax;
    double pRated;
    double sRated;
    int priority;
    UnitKind kind;
    bool fastPcs;
    bool availP;
    bool availQ;
    double targetP;
    double targetQ;
};

// 迭代分配总有功目标（支持等裕度、等比例、优先级三种策略，保证精确守恒且不越限）。
void allocateActivePower(AgcAllocPolicy policy, double desiredSum, QVector<UnitSlot>* units)
{
    QVector<int> active;
    double currentSum = 0.0;
    for (int i = 0; i < units->size(); ++i) {
        if (units->at(i).availP) {
            (*units)[i].targetP = clampVal(units->at(i).pMeas, units->at(i).pMin, units->at(i).pMax);
            currentSum += (*units)[i].targetP;
            active.append(i);
        }
    }
    if (active.isEmpty()) {
        return;
    }

    if (policy == AgcAllocPolicy::Priority) {
        std::sort(active.begin(), active.end(), [&](int a, int b) {
            if (units->at(a).priority != units->at(b).priority) {
                return units->at(a).priority < units->at(b).priority;
            }
            return units->at(a).idx < units->at(b).idx;
        });
        double delta = desiredSum - currentSum;
        if (delta > 0.0) {
            for (int k = 0; k < active.size() && delta > 1e-6; ++k) {
                UnitSlot& u = (*units)[active.at(k)];
                const double room = std::max(0.0, u.pMax - u.targetP);
                const double add = std::min(delta, room);
                u.targetP += add;
                delta -= add;
            }
        } else if (delta < 0.0) {
            // 降出力按低优先级先降（逆序）
            double need = -delta;
            for (int k = active.size() - 1; k >= 0 && need > 1e-6; --k) {
                UnitSlot& u = (*units)[active.at(k)];
                const double room = std::max(0.0, u.targetP - u.pMin);
                const double sub = std::min(need, room);
                u.targetP -= sub;
                need -= sub;
            }
        }
        return;
    }

    // EqualMargin / Proportional：多轮迭代吸收饱和残差。
    double residual = desiredSum - currentSum;
    for (int iter = 0; iter < 8 && std::fabs(residual) > 1e-6; ++iter) {
        const bool up = (residual > 0.0);
        double totalWeight = 0.0;
        QVector<double> weights(active.size(), 0.0);
        for (int k = 0; k < active.size(); ++k) {
            const UnitSlot& u = units->at(active.at(k));
            const double room = up ? std::max(0.0, u.pMax - u.targetP)
                                   : std::max(0.0, u.targetP - u.pMin);
            if (room <= 1e-6) {
                continue;
            }
            const double w =
                (policy == AgcAllocPolicy::Proportional) ? std::max(0.01, u.pRated) : room;
            weights[k] = w;
            totalWeight += w;
        }
        if (totalWeight <= 1e-9) {
            break;
        }
        double distributed = 0.0;
        for (int k = 0; k < active.size(); ++k) {
            if (weights[k] <= 0.0) {
                continue;
            }
            UnitSlot& u = (*units)[active.at(k)];
            const double share = residual * (weights[k] / totalWeight);
            const double nextVal = clampVal(u.targetP + share, u.pMin, u.pMax);
            distributed += (nextVal - u.targetP);
            u.targetP = nextVal;
        }
        if (std::fabs(distributed) <= 1e-9) {
            break;
        }
        residual -= distributed;
    }
}

void allocateReactivePool(const QVector<int>& indices, double deltaQ, QVector<UnitSlot>* units,
                          double* absorbedOut)
{
    double residual = deltaQ;
    double totalAbsorbed = 0.0;
    for (int iter = 0; iter < 8 && std::fabs(residual) > 1e-6; ++iter) {
        const bool up = (residual > 0.0);
        double totalRoom = 0.0;
        QVector<double> rooms(indices.size(), 0.0);
        for (int k = 0; k < indices.size(); ++k) {
            const UnitSlot& u = units->at(indices.at(k));
            const double room = up ? std::max(0.0, u.qMax - u.targetQ)
                                   : std::max(0.0, u.targetQ - u.qMin);
            rooms[k] = room;
            totalRoom += room;
        }
        if (totalRoom <= 1e-9) {
            break;
        }
        double stepSum = 0.0;
        for (int k = 0; k < indices.size(); ++k) {
            if (rooms[k] <= 1e-9) {
                continue;
            }
            UnitSlot& u = (*units)[indices.at(k)];
            const double share = residual * (rooms[k] / totalRoom);
            const double nextQ = clampVal(u.targetQ + share, u.qMin, u.qMax);
            stepSum += (nextQ - u.targetQ);
            u.targetQ = nextQ;
        }
        if (std::fabs(stepSum) <= 1e-9) {
            break;
        }
        totalAbsorbed += stepSum;
        residual -= stepSum;
    }
    if (absorbedOut != nullptr) {
        *absorbedOut = totalAbsorbed;
    }
}

}  // namespace

Engine::Engine(const ObjectPackage& pkg)
    : m_pkg(pkg)
    , m_agcOn(pkg.agc.enabled)
    , m_avcOn(pkg.avc.enabled)
    , m_debugMode(pkg.debugMode)
    , m_remoteMode(pkg.remoteMode)
    , m_activePTargetMw(pkg.agc.scheduleTargetMw)
    , m_hasPTarget(pkg.agc.targetSource == AgcTargetSource::Schedule)
    , m_activeAvcTarget(pkg.avc.mode == AvcMode::Voltage
                            ? pkg.avc.targetVoltageKv
                            : (pkg.avc.mode == AvcMode::Reactive ? pkg.avc.targetReactiveMvar
                                                                 : pkg.avc.targetPowerFactor))
    , m_agcRampedTargetMw(0.0)
    , m_hasRampedTarget(false)
    , m_agcIntegralMw(0.0)
    , m_avcIntegralMvar(0.0)
    , m_lastStepMonoMs(0)
    , m_lastAgcMonoMs(0)
    , m_lastAvcMonoMs(0)
    , m_lastLockMask(LockNone)
    , m_hasStepped(false)
    , m_seenStandby(false)
    , m_lastPeerCrc(0)
    , m_crcLocked(false)
    , m_promotionHoldTicks(0)
    , m_pfrLatched(false)
    , m_svgSaturated(false)
    , m_pfrBaseP(pkg.units.size(), 0.0)
    , m_hasPfrBaseP(pkg.units.size(), false)
    , m_lastCmdP(pkg.units.size(), 0.0)
    , m_hasLastCmdP(pkg.units.size(), false)
    , m_lastCmdQ(pkg.units.size(), 0.0)
    , m_hasLastCmdQ(pkg.units.size(), false)
{
    if (m_pkg.crc32 == 0u) {
        m_pkg.crc32 = PackageCodec::computePackageCrc32(m_pkg, &m_pkg.sha256);
    }
}

const ObjectPackage& Engine::package() const
{
    return m_pkg;
}

RuntimeSnapshot Engine::runtimeSnapshot(qint64 nowUtcMs) const
{
    RuntimeSnapshot s;
    s.objectId = m_pkg.objectId;
    s.agcOn = m_agcOn;
    s.avcOn = m_avcOn;
    s.debugMode = m_debugMode;
    s.remoteMode = m_remoteMode;
    s.activePTargetMw = m_activePTargetMw;
    s.activeAvcTarget = m_activeAvcTarget;
    s.agcIntegralMw = m_agcIntegralMw;
    s.avcIntegralMvar = m_avcIntegralMvar;
    s.agcRampedTargetMw = m_agcRampedTargetMw;
    s.savedAtUtcMs = nowUtcMs;
    return s;
}

void Engine::restoreSnapshot(const RuntimeSnapshot& snap)
{
    if (snap.objectId != m_pkg.objectId) {
        return;
    }
    m_agcOn = snap.agcOn;
    m_avcOn = snap.avcOn;
    m_debugMode = snap.debugMode;
    m_remoteMode = snap.remoteMode;
    if (std::isfinite(snap.activePTargetMw)) {
        m_activePTargetMw = clampPTarget(snap.activePTargetMw);
        m_hasPTarget = true;
    }
    if (std::isfinite(snap.activeAvcTarget)) {
        m_activeAvcTarget = clampAvcTarget(snap.activeAvcTarget);
    }
    if (std::isfinite(snap.agcIntegralMw)) {
        m_agcIntegralMw = clampVal(snap.agcIntegralMw, -m_pkg.agc.integralLimitMw,
                                   m_pkg.agc.integralLimitMw);
    }
    if (std::isfinite(snap.avcIntegralMvar)) {
        m_avcIntegralMvar = clampVal(snap.avcIntegralMvar, -m_pkg.avc.integralLimitMvar,
                                     m_pkg.avc.integralLimitMvar);
    }
    if (std::isfinite(snap.agcRampedTargetMw)) {
        m_agcRampedTargetMw = clampPTarget(snap.agcRampedTargetMw);
        m_hasRampedTarget = true;
    }
}

VqcLogEntry Engine::reloadPackage(const ObjectPackage& newPkg, qint64 nowUtcMs)
{
    const quint32 oldCrc = m_pkg.crc32;
    const bool oldRemoteMode = m_pkg.remoteMode;
    m_pkg = newPkg;
    if (m_pkg.crc32 == 0u) {
        m_pkg.crc32 = PackageCodec::computePackageCrc32(m_pkg, &m_pkg.sha256);
    }
    if (m_pkg.remoteMode != oldRemoteMode) {
        m_remoteMode = m_pkg.remoteMode;
    }
    // 无扰继承当前生效目标、PI 积分与斜坡状态（仅钳位至新限值）。
    m_activePTargetMw = clampPTarget(m_activePTargetMw);
    m_activeAvcTarget = clampAvcTarget(m_activeAvcTarget);
    m_agcIntegralMw = clampVal(m_agcIntegralMw, -m_pkg.agc.integralLimitMw,
                               m_pkg.agc.integralLimitMw);
    m_avcIntegralMvar = clampVal(m_avcIntegralMvar, -m_pkg.avc.integralLimitMvar,
                                 m_pkg.avc.integralLimitMvar);
    if (m_hasRampedTarget) {
        m_agcRampedTargetMw = clampPTarget(m_agcRampedTargetMw);
    }
    if (!m_seenStandby) {
        // 主机侧经运维显式热重载策略包时，清除过期对端 CRC 记忆并解除 CRC 不一致闭锁，
        // 避免旧主已宕机时升主后永久死锁。
        m_lastPeerCrc = 0u;
        m_crcLocked = false;
    } else if (m_lastPeerCrc == 0u || m_lastPeerCrc == m_pkg.crc32) {
        m_crcLocked = false;
    }
    m_pfrLatched = false;
    m_svgSaturated = false;
    m_pfrBaseP.fill(0.0, m_pkg.units.size());
    m_hasPfrBaseP.fill(false, m_pkg.units.size());
    m_lastCmdP.fill(0.0, m_pkg.units.size());
    m_hasLastCmdP.fill(false, m_pkg.units.size());
    m_lastCmdQ.fill(0.0, m_pkg.units.size());
    m_hasLastCmdQ.fill(false, m_pkg.units.size());

    return makeLog(RecConfig, ActAgc, QStringLiteral("策略包无扰热重载"),
                   QStringLiteral("CRC 0x%1 -> 0x%2")
                       .arg(oldCrc, 8, 16, QLatin1Char('0'))
                       .arg(m_pkg.crc32, 8, 16, QLatin1Char('0')),
                   QStringLiteral("P目标=%1MW").arg(m_activePTargetMw, 0, 'f', 2),
                   QStringLiteral("P目标=%1MW 机组=%2")
                       .arg(m_activePTargetMw, 0, 'f', 2)
                       .arg(m_pkg.units.size()),
                   QStringLiteral("本站配置"), QStringLiteral("AGVC"), nowUtcMs);
}

void Engine::applyDatabaseFlags(bool agcOn, bool avcOn, bool debugMode, qint64 nowUtcMs,
                                    QVector<VqcLogEntry>* logs)
{
    if (agcOn != m_agcOn || avcOn != m_avcOn || debugMode != m_debugMode) {
        const QString before = QStringLiteral("AGC=%1 AVC=%2 调试=%3")
                                   .arg(m_agcOn ? 1 : 0)
                                   .arg(m_avcOn ? 1 : 0)
                                   .arg(m_debugMode ? 1 : 0);
        m_agcOn = agcOn;
        m_avcOn = avcOn;
        m_debugMode = debugMode;
        if (!m_agcOn) {
            m_agcIntegralMw = 0.0;
            m_hasRampedTarget = false;
            m_lastAgcMonoMs = 0;
            m_pfrLatched = false;
            m_hasPfrBaseP.fill(false, m_pkg.units.size());
            m_hasLastCmdP.fill(false, m_pkg.units.size());
        }
        if (!m_avcOn) {
            m_avcIntegralMvar = 0.0;
            m_svgSaturated = false;
            m_lastAvcMonoMs = 0;
            m_hasLastCmdQ.fill(false, m_pkg.units.size());
        }
        const QString after = QStringLiteral("AGC=%1 AVC=%2 调试=%3")
                                  .arg(m_agcOn ? 1 : 0)
                                  .arg(m_avcOn ? 1 : 0)
                                  .arg(m_debugMode ? 1 : 0);
        if (logs != nullptr) {
            logs->append(makeLog(RecModeChange, ActAgc, QStringLiteral("运行开关同步"),
                                 after, before, after, QStringLiteral("配置库"),
                                 QStringLiteral("AGVC"), nowUtcMs));
        }
    }
}

bool Engine::isAnalogHealthy(const AnalogSample& sample, qint64 nowMonoMs, qint64 maxAgeMs)
{
    if (!sample.present || !std::isfinite(sample.value)) {
        return false;
    }
    if (scada::quality::suppressesAlarm(sample.status)) {
        return false;
    }
    if (sample.manualState != rtdb::ManualStateNone) {
        return false;
    }
    if (maxAgeMs > 0 && sample.monoMs > 0 && nowMonoMs > 0
        && (nowMonoMs - sample.monoMs) > maxAgeMs) {
        return false;
    }
    return true;
}

bool Engine::isDigitalHealthy(const DigitalSample& sample)
{
    if (!sample.present) {
        return false;
    }
    if (scada::quality::suppressesAlarm(sample.status)) {
        return false;
    }
    if (sample.manualState != rtdb::ManualStateNone) {
        return false;
    }
    return true;
}

QString Engine::describeLockMask(quint32 mask)
{
    if (mask == LockNone) {
        return QStringLiteral("正常");
    }
    QStringList parts;
    if (mask & LockNotMaster) parts << QStringLiteral("备机或租约过期");
    if (mask & LockDataStale) parts << QStringLiteral("前置数据心跳超时");
    if (mask & LockBreakerOpen) parts << QStringLiteral("并网主开关分位");
    if (mask & LockEmergencyStop) parts << QStringLiteral("急停/消防闭锁");
    if (mask & LockDebugMode) parts << QStringLiteral("调试演练态(零发令)");
    if (mask & LockGridMeasureBad) parts << QStringLiteral("并网点量测无效或人工置数");
    if (mask & LockNoHealthyUnit) parts << QStringLiteral("无可调健康机组");
    if (mask & LockCrcMismatch) parts << QStringLiteral("主备策略包CRC不一致");
    if (mask & LockExternalPfr) parts << QStringLiteral("外部一次调频冻结反向AGC");
    if (mask & LockManualHeld) parts << QStringLiteral("机组人工保持窗");
    return parts.join(QStringLiteral("；"));
}

double Engine::clampPTarget(double mw) const
{
    return clampVal(mw, m_pkg.agc.pMinStationMw, m_pkg.agc.pMaxStationMw);
}

double Engine::clampAvcTarget(double val) const
{
    if (m_pkg.avc.mode == AvcMode::Voltage) {
        return clampVal(val, m_pkg.avc.vMinKv, m_pkg.avc.vMaxKv);
    }
    if (m_pkg.avc.mode == AvcMode::Reactive) {
        return clampVal(val, m_pkg.avc.qMinStationMvar, m_pkg.avc.qMaxStationMvar);
    }
    return clampVal(val, -1.0, 1.0);
}

VqcLogEntry Engine::makeLog(qint64 recType, qint64 tactic, const QString& result,
                                const QString& actSet, const QString& before, const QString& after,
                                const QString& orig, const QString& op, qint64 utcMs) const
{
    VqcLogEntry e;
    e.siteId = m_pkg.siteId;
    e.siteName = m_pkg.siteName;
    e.deviceId = m_pkg.objectId;
    e.deviceName = m_pkg.objectName;
    e.tfUnitName = m_pkg.objectName;
    e.adjustSite = m_pkg.siteId;
    e.recType = recType;
    e.actTactic = tactic;
    e.actResult = result;
    e.actSet = actSet;
    e.actInfoBefore = before;
    e.actInfoAfter = after;
    e.origStation = orig;
    e.operatorName = op;
    e.utcMs = utcMs;
    return e;
}

VirtualCmdDecision Engine::handleVirtualCommand(const rtdb::CommandValue& cmd,
                                                    int effectiveRole, qint64 nowUtcMs)
{
    VirtualCmdDecision dec;
    const VirtualPointMap& vp = m_pkg.virtualPoints;
    const QString srcName = QString::fromStdString(
        rtdb::utf8Field(cmd.sourceName, sizeof(cmd.sourceName)));
    const QString opName = QString::fromStdString(
        rtdb::utf8Field(cmd.operatorName, sizeof(cmd.operatorName)));

    const bool isAgcTarget = (vp.agcTargetCmdId > 0 && cmd.CTRLSIGNALID == vp.agcTargetCmdId
                              && cmd.targetKind == vp.agcTargetKind);
    const bool isAvcTarget = (vp.avcTargetCmdId > 0 && cmd.CTRLSIGNALID == vp.avcTargetCmdId
                              && cmd.targetKind == vp.avcTargetKind);
    const bool isAgcEnable = (vp.agcEnableCmdId > 0 && cmd.CTRLSIGNALID == vp.agcEnableCmdId
                              && cmd.targetKind == rtdb::SetpointTargetControl);
    const bool isAvcEnable = (vp.avcEnableCmdId > 0 && cmd.CTRLSIGNALID == vp.avcEnableCmdId
                              && cmd.targetKind == rtdb::SetpointTargetControl);
    const bool isDebugCmd = (vp.debugModeCmdId > 0 && cmd.CTRLSIGNALID == vp.debugModeCmdId
                             && cmd.targetKind == rtdb::SetpointTargetControl);
    const bool isRemoteCmd = (vp.remoteModeCmdId > 0 && cmd.CTRLSIGNALID == vp.remoteModeCmdId
                              && cmd.targetKind == rtdb::SetpointTargetControl);

    if (!isAgcTarget && !isAvcTarget && !isAgcEnable && !isAvcEnable && !isDebugCmd
        && !isRemoteCmd) {
        return dec;
    }

    dec.handled = true;
    if (!isMasterRole(effectiveRole)) {
        dec.accepted = false;
        dec.reason = QStringLiteral("备机拒收虚装置控制命令");
        return dec;
    }

    // 选择或撤销阶段不做状态变更，仅做前置合法性校验。
    const bool isSelectOrCancel = (cmd.controlStep == scada::control_phase::Selected
                                   || cmd.controlStep == scada::control_phase::Cancel);
    const bool fromDispatch = (cmd.source == rtdb::CommandSourceDispatch);

    if (isAgcEnable) {
        const bool turnOn = (cmd.OPERTYPE == scada::oper_type::Close);
        if (fromDispatch && !m_remoteMode) {
            dec.accepted = false;
            dec.reason = QStringLiteral("AGVC处于就地模式，拒绝调度投退AGC");
            if (!isSelectOrCancel) {
                dec.logs.append(makeLog(RecModeChange, ActAgc, dec.reason,
                                        turnOn ? QStringLiteral("拒收 AGC=1")
                                               : QStringLiteral("拒收 AGC=0"),
                                        QString(), dec.reason, srcName, opName, nowUtcMs));
            }
            return dec;
        }
        dec.accepted = true;
        dec.reason = turnOn ? QStringLiteral("AGC投入确认") : QStringLiteral("AGC退出确认");
        if (!isSelectOrCancel && turnOn != m_agcOn) {
            const QString before = m_agcOn ? QStringLiteral("投入") : QStringLiteral("退出");
            m_agcOn = turnOn;
            if (!m_agcOn) {
                m_agcIntegralMw = 0.0;
                m_hasRampedTarget = false;
                m_lastAgcMonoMs = 0;
                m_pfrLatched = false;
                m_hasPfrBaseP.fill(false, m_pkg.units.size());
                m_hasLastCmdP.fill(false, m_pkg.units.size());
            }
            dec.logs.append(makeLog(RecModeChange, ActAgc, dec.reason,
                                    turnOn ? QStringLiteral("AGC=1") : QStringLiteral("AGC=0"),
                                    before, turnOn ? QStringLiteral("投入") : QStringLiteral("退出"),
                                    srcName, opName, nowUtcMs));
        }
        return dec;
    }

    if (isAvcEnable) {
        const bool turnOn = (cmd.OPERTYPE == scada::oper_type::Close);
        if (fromDispatch && !m_remoteMode) {
            dec.accepted = false;
            dec.reason = QStringLiteral("AGVC处于就地模式，拒绝调度投退AVC");
            if (!isSelectOrCancel) {
                dec.logs.append(makeLog(RecModeChange, ActAvc, dec.reason,
                                        turnOn ? QStringLiteral("拒收 AVC=1")
                                               : QStringLiteral("拒收 AVC=0"),
                                        QString(), dec.reason, srcName, opName, nowUtcMs));
            }
            return dec;
        }
        dec.accepted = true;
        dec.reason = turnOn ? QStringLiteral("AVC投入确认") : QStringLiteral("AVC退出确认");
        if (!isSelectOrCancel && turnOn != m_avcOn) {
            const QString before = m_avcOn ? QStringLiteral("投入") : QStringLiteral("退出");
            m_avcOn = turnOn;
            if (!m_avcOn) {
                m_avcIntegralMvar = 0.0;
                m_svgSaturated = false;
                m_lastAvcMonoMs = 0;
                m_hasLastCmdQ.fill(false, m_pkg.units.size());
            }
            dec.logs.append(makeLog(RecModeChange, ActAvc, dec.reason,
                                    turnOn ? QStringLiteral("AVC=1") : QStringLiteral("AVC=0"),
                                    before, turnOn ? QStringLiteral("投入") : QStringLiteral("退出"),
                                    srcName, opName, nowUtcMs));
        }
        return dec;
    }

    if (isDebugCmd) {
        const bool dbg = (cmd.OPERTYPE == scada::oper_type::Close);
        if (fromDispatch) {
            dec.accepted = false;
            dec.reason = QStringLiteral("调试演练模式仅允许本站人机操作，拒绝调度命令");
            if (!isSelectOrCancel) {
                dec.logs.append(makeLog(RecModeChange, ActAgc, dec.reason,
                                        dbg ? QStringLiteral("拒收 DEBUG=1")
                                            : QStringLiteral("拒收 DEBUG=0"),
                                        QString(), dec.reason, srcName, opName, nowUtcMs));
            }
            return dec;
        }
        dec.accepted = true;
        dec.reason = dbg ? QStringLiteral("进入调试演练态") : QStringLiteral("退出调试演练态");
        if (!isSelectOrCancel && dbg != m_debugMode) {
            m_debugMode = dbg;
            dec.logs.append(makeLog(RecModeChange, ActAgc, dec.reason,
                                    dbg ? QStringLiteral("DEBUG=1") : QStringLiteral("DEBUG=0"),
                                    QString(), dec.reason, srcName, opName, nowUtcMs));
        }
        return dec;
    }

    if (isRemoteCmd) {
        const bool rem = (cmd.OPERTYPE == scada::oper_type::Close);
        if (fromDispatch) {
            dec.accepted = false;
            dec.reason = QStringLiteral("远方/就地切换仅允许本站人机操作，拒绝调度命令");
            if (!isSelectOrCancel) {
                dec.logs.append(makeLog(RecModeChange, ActAgc, dec.reason,
                                        rem ? QStringLiteral("拒收 REMOTE=1")
                                            : QStringLiteral("拒收 REMOTE=0"),
                                        QString(), dec.reason, srcName, opName, nowUtcMs));
            }
            return dec;
        }
        dec.accepted = true;
        dec.reason = rem ? QStringLiteral("切至远方调度模式") : QStringLiteral("切至本站就地模式");
        if (!isSelectOrCancel && rem != m_remoteMode) {
            m_remoteMode = rem;
            dec.logs.append(makeLog(RecModeChange, ActAgc, dec.reason,
                                    rem ? QStringLiteral("REMOTE=1") : QStringLiteral("REMOTE=0"),
                                    QString(), dec.reason, srcName, opName, nowUtcMs));
        }
        return dec;
    }

    if (isAgcTarget) {
        if (!m_agcOn) {
            dec.accepted = false;
            dec.reason = QStringLiteral("AGC未投入，拒绝有功目标");
        } else if (fromDispatch && !m_remoteMode) {
            dec.accepted = false;
            dec.reason = QStringLiteral("AGVC处于就地模式，拒绝调度有功目标");
        } else if (m_crcLocked) {
            dec.accepted = false;
            dec.reason = QStringLiteral("主备策略包CRC不一致闭锁，拒绝目标");
        } else if (!std::isfinite(cmd.SETTINGVALUE) || cmd.SETTINGVALUE < m_pkg.agc.pMinStationMw
                   || cmd.SETTINGVALUE > m_pkg.agc.pMaxStationMw) {
            dec.accepted = false;
            dec.reason = QStringLiteral("有功目标 %1 MW 越界 [%2, %3]")
                             .arg(cmd.SETTINGVALUE, 0, 'f', 2)
                             .arg(m_pkg.agc.pMinStationMw, 0, 'f', 2)
                             .arg(m_pkg.agc.pMaxStationMw, 0, 'f', 2);
        } else {
            dec.accepted = true;
            dec.reason = QStringLiteral("有功目标受理成功");
            if (!isSelectOrCancel) {
                const double oldTarget = m_activePTargetMw;
                m_activePTargetMw = cmd.SETTINGVALUE;
                m_hasPTarget = true;
                dec.logs.append(makeLog(
                    RecTargetAccept, ActAgc, dec.reason,
                    QStringLiteral("P=%1MW").arg(m_activePTargetMw, 0, 'f', 2),
                    QStringLiteral("%1MW").arg(oldTarget, 0, 'f', 2),
                    QStringLiteral("%1MW").arg(m_activePTargetMw, 0, 'f', 2),
                    srcName, opName, nowUtcMs));
            }
        }
        if (!dec.accepted && !isSelectOrCancel) {
            dec.logs.append(makeLog(RecTargetAccept, ActAgc, dec.reason,
                                    QStringLiteral("拒收 P=%1MW").arg(cmd.SETTINGVALUE, 0, 'f', 2),
                                    QString(), dec.reason, srcName, opName, nowUtcMs));
        }
        return dec;
    }

    // isAvcTarget
    const bool inRange =
        std::isfinite(cmd.SETTINGVALUE)
        && ((m_pkg.avc.mode == AvcMode::Voltage && cmd.SETTINGVALUE >= m_pkg.avc.vMinKv
             && cmd.SETTINGVALUE <= m_pkg.avc.vMaxKv)
            || (m_pkg.avc.mode == AvcMode::Reactive
                && cmd.SETTINGVALUE >= m_pkg.avc.qMinStationMvar
                && cmd.SETTINGVALUE <= m_pkg.avc.qMaxStationMvar)
            || (m_pkg.avc.mode == AvcMode::PowerFactor && cmd.SETTINGVALUE >= -1.0
                && cmd.SETTINGVALUE <= 1.0 && std::fabs(cmd.SETTINGVALUE) >= 0.5));
    if (!m_avcOn) {
        dec.accepted = false;
        dec.reason = QStringLiteral("AVC未投入，拒绝无功/电压目标");
    } else if (fromDispatch && !m_remoteMode) {
        dec.accepted = false;
        dec.reason = QStringLiteral("AGVC处于就地模式，拒绝调度AVC目标");
    } else if (m_crcLocked) {
        dec.accepted = false;
        dec.reason = QStringLiteral("主备策略包CRC不一致闭锁，拒绝AVC目标");
    } else if (!inRange) {
        dec.accepted = false;
        dec.reason = QStringLiteral("AVC目标 %1 越界").arg(cmd.SETTINGVALUE, 0, 'f', 3);
    } else {
        dec.accepted = true;
        dec.reason = QStringLiteral("AVC目标受理成功");
        if (!isSelectOrCancel) {
            const double oldTarget = m_activeAvcTarget;
            m_activeAvcTarget = cmd.SETTINGVALUE;
            dec.logs.append(makeLog(
                RecTargetAccept, ActAvc, dec.reason,
                QStringLiteral("AVC=%1").arg(m_activeAvcTarget, 0, 'f', 3),
                QString::number(oldTarget, 'f', 3), QString::number(m_activeAvcTarget, 'f', 3),
                srcName, opName, nowUtcMs));
        }
    }
    if (!dec.accepted && !isSelectOrCancel) {
        dec.logs.append(makeLog(RecTargetAccept, ActAvc, dec.reason,
                                QStringLiteral("拒收 AVC=%1").arg(cmd.SETTINGVALUE, 0, 'f', 3),
                                QString(), dec.reason, srcName, opName, nowUtcMs));
    }
    return dec;
}

TickOutput Engine::step(const TickInput& input)
{
    TickOutput out;
    const double dtSec =
        (m_lastStepMonoMs > 0 && input.nowMonoMs > m_lastStepMonoMs)
            ? clampVal(static_cast<double>(input.nowMonoMs - m_lastStepMonoMs) / 1000.0, 0.01, 10.0)
            : 1.0;
    m_lastStepMonoMs = input.nowMonoMs;

    const bool masterNow = isMasterRole(input.effectiveRole);
    quint32 lockMask = LockNone;

    // 1. 主备角色跟踪与升主 CRC32 联锁。
    if (!masterNow) {
        lockMask |= LockNotMaster;
        m_seenStandby = true;
        if (input.hasPeerMirror) {
            if (input.hasPeerActivePTarget && std::isfinite(input.peerActivePTarget)) {
                m_activePTargetMw = clampPTarget(input.peerActivePTarget);
                m_hasPTarget = true;
            }
            if (input.hasPeerActiveAvcTarget && std::isfinite(input.peerActiveAvcTarget)) {
                m_activeAvcTarget = clampAvcTarget(input.peerActiveAvcTarget);
            }
            if (input.hasPeerAgcIntegral && std::isfinite(input.peerAgcIntegral)) {
                m_agcIntegralMw = clampVal(input.peerAgcIntegral, -m_pkg.agc.integralLimitMw,
                                           m_pkg.agc.integralLimitMw);
            }
            if (input.hasPeerAvcIntegral && std::isfinite(input.peerAvcIntegral)) {
                m_avcIntegralMvar = clampVal(input.peerAvcIntegral, -m_pkg.avc.integralLimitMvar,
                                             m_pkg.avc.integralLimitMvar);
            }
            if (input.hasPeerAgcRamped && std::isfinite(input.peerAgcRamped)) {
                m_agcRampedTargetMw = clampPTarget(input.peerAgcRamped);
                m_hasRampedTarget = true;
            }
            if (input.hasPeerPackageCrc && input.peerPackageCrc != 0u) {
                m_lastPeerCrc = input.peerPackageCrc;
            }
        }
    } else if (m_seenStandby) {
        m_seenStandby = false;
        if (m_lastPeerCrc != 0u && m_lastPeerCrc != m_pkg.crc32) {
            m_crcLocked = true;
            out.logs.append(makeLog(
                RecLockChange, ActAgc, QStringLiteral("升主CRC不一致退开环"),
                QStringLiteral("本地0x%1 != 对端0x%2")
                    .arg(m_pkg.crc32, 8, 16, QLatin1Char('0'))
                    .arg(m_lastPeerCrc, 8, 16, QLatin1Char('0')),
                QStringLiteral("备机跟踪"), QStringLiteral("闭锁开环"),
                QStringLiteral("主备切换"), QStringLiteral("AGVC"), input.nowUtcMs));
        } else {
            m_crcLocked = false;
            m_promotionHoldTicks = 2;
            // 升主后用主机跟踪到的最后状态平滑接管，先清旧下发缓存避免误跳。
            m_hasLastCmdP.fill(false, m_pkg.units.size());
            m_hasLastCmdQ.fill(false, m_pkg.units.size());
        }
    }

    if (m_crcLocked) {
        lockMask |= LockCrcMismatch;
    }

    // 2. L0 硬安全闭锁矩阵。
    if (input.requireFrontBeat && m_pkg.dataBeatTimeoutMs > 0) {
        if (input.frontDataBeatUtcMs <= 0
            || (input.nowUtcMs - input.frontDataBeatUtcMs) > m_pkg.dataBeatTimeoutMs) {
            lockMask |= LockDataStale;
        }
    }
    if (m_pkg.gridBreakerYxId > 0) {
        if (!isDigitalHealthy(input.gridBreaker) || input.gridBreaker.value == 0) {
            lockMask |= LockBreakerOpen;
        }
    }
    if (m_pkg.emergencyStopYxId > 0) {
        if (!isDigitalHealthy(input.emergencyStop) || input.emergencyStop.value != 0) {
            lockMask |= LockEmergencyStop;
        }
    }
    if (m_pkg.bayWfLockYxId > 0) {
        if (!isDigitalHealthy(input.bayWfLock) || input.bayWfLock.value != 0) {
            lockMask |= LockEmergencyStop;
        }
    }
    if (m_debugMode) {
        lockMask |= LockDebugMode;
    }

    // 3. 并网点采样品质检查。
    const bool gridPOk =
        (m_pkg.gridPYcId <= 0)
            ? false
            : isAnalogHealthy(input.gridP, input.nowMonoMs, m_pkg.sampleMaxAgeMs);
    const bool gridQOk =
        (m_pkg.gridQYcId <= 0)
            ? false
            : isAnalogHealthy(input.gridQ, input.nowMonoMs, m_pkg.sampleMaxAgeMs);
    const bool gridVOk =
        (m_pkg.gridVYcId <= 0)
            ? false
            : isAnalogHealthy(input.gridV, input.nowMonoMs, m_pkg.sampleMaxAgeMs);
    const bool gridFreqOk =
        (m_pkg.gridFreqYcId <= 0)
            ? false
            : isAnalogHealthy(input.gridFreq, input.nowMonoMs, m_pkg.sampleMaxAgeMs);

    const bool needAgcGridBad = m_agcOn && !gridPOk;
    const bool needAvcGridBad =
        m_avcOn
        && ((m_pkg.avc.mode == AvcMode::Voltage && !gridVOk)
            || (m_pkg.avc.mode == AvcMode::Reactive && !gridQOk)
            || (m_pkg.avc.mode == AvcMode::PowerFactor && (!gridPOk || !gridQOk)));
    if (needAgcGridBad || needAvcGridBad) {
        lockMask |= LockGridMeasureBad;
    }

    // 4. 逐台评估机组可用性（在线 / 无通信故障 / 无就地锁 / 无挂牌 / 非人工保持 / 量测健康）。
    QVector<UnitSlot> slots;
    slots.reserve(m_pkg.units.size());
    double availPMaxSum = 0.0;
    double availPMinSum = 0.0;
    double availQMaxSum = 0.0;
    double availQMinSum = 0.0;
    double availPMeasSum = 0.0;
    double availQMeasSum = 0.0;
    bool anyManualHeld = false;
    int healthyUnitCount = 0;
    int availPCount = 0;
    int availQCount = 0;

    for (int i = 0; i < m_pkg.units.size(); ++i) {
        const UnitConfig& uc = m_pkg.units.at(i);
        const UnitRuntimeInput ui =
            (i < input.units.size()) ? input.units.at(i) : UnitRuntimeInput();

        UnitSlot s;
        s.idx = i;
        s.pMeas = ui.pMeas.present ? ui.pMeas.value : 0.0;
        s.qMeas = ui.qMeas.present ? ui.qMeas.value : 0.0;
        s.pMin = uc.pMin;
        s.pMax = uc.pMax;
        s.qMin = uc.qMin;
        s.qMax = uc.qMax;
        s.pRated = uc.pRated;
        s.sRated = uc.sRated;
        s.priority = uc.priority;
        s.kind = uc.kind;
        s.fastPcs = uc.fastEthernetPcs && uc.kind == UnitKind::Pcs;

        if (ui.manualHeld) {
            anyManualHeld = true;
        }

        const bool onlineOk =
            (uc.onlineYxId <= 0) || (isDigitalHealthy(ui.online) && ui.online.value != 0);
        const bool commOk =
            (uc.commFaultYxId <= 0) || (isDigitalHealthy(ui.commFault) && ui.commFault.value == 0);
        const bool localOk =
            (uc.localLockYxId <= 0) || (isDigitalHealthy(ui.localLock) && ui.localLock.value == 0);
        const bool baseHealthy =
            uc.enabled && onlineOk && commOk && localOk && !ui.signBlocked && !ui.manualHeld;

        const bool pMeasOk =
            (uc.pMeasYcId <= 0) || isAnalogHealthy(ui.pMeas, input.nowMonoMs, m_pkg.sampleMaxAgeMs);
        const bool qMeasOk =
            (uc.qMeasYcId <= 0) || isAnalogHealthy(ui.qMeas, input.nowMonoMs, m_pkg.sampleMaxAgeMs);

        s.availP = baseHealthy && pMeasOk && uc.pSetTargetId > 0 && uc.kind != UnitKind::Svg;
        s.availQ = baseHealthy && qMeasOk && uc.qSetTargetId > 0;
        s.targetP = clampVal(s.pMeas, s.pMin, s.pMax);
        s.targetQ = clampVal(s.qMeas, s.qMin, s.qMax);

        if (s.availP) {
            availPMaxSum += s.pMax;
            availPMinSum += s.pMin;
            availPMeasSum += s.pMeas;
            ++availPCount;
        }
        if (s.availQ) {
            availQMaxSum += s.qMax;
            availQMinSum += s.qMin;
            availQMeasSum += s.qMeas;
            ++availQCount;
        }
        if (s.availP || s.availQ) {
            ++healthyUnitCount;
        }
        slots.append(s);
    }

    if (anyManualHeld) {
        lockMask |= LockManualHeld;
    }
    if (healthyUnitCount == 0 && (m_agcOn || m_avcOn)) {
        lockMask |= LockNoHealthyUnit;
    }

    const double fixedBaseP = gridPOk ? (input.gridP.value - availPMeasSum) : 0.0;
    const double fixedBaseQ = gridQOk ? (input.gridQ.value - availQMeasSum) : 0.0;
    out.stationPMaxMw = clampPTarget(fixedBaseP + availPMaxSum);
    out.stationPMinMw = clampPTarget(fixedBaseP + availPMinSum);
    out.stationQMaxMvar =
        clampVal(fixedBaseQ + availQMaxSum, m_pkg.avc.qMinStationMvar, m_pkg.avc.qMaxStationMvar);
    out.stationQMinMvar =
        clampVal(fixedBaseQ + availQMinSum, m_pkg.avc.qMinStationMvar, m_pkg.avc.qMaxStationMvar);

    // 5. 判断是否允许运行算法（调试态仍运行算法并填 trials，但物理零发令）。
    const quint32 kStopAlgoMask =
        LockNotMaster | LockDataStale | LockBreakerOpen | LockEmergencyStop | LockCrcMismatch;
    const bool canRunAlgo = ((lockMask & kStopAlgoMask) == 0u);
    const bool canSendPhysical = canRunAlgo && !m_debugMode;

    // AGVC-06：主机在停运、硬闭锁、量测失效或无可调机组时复位斜坡与积分，消除恢复瞬间的阶跃冲击。
    if (masterNow) {
        if (!canRunAlgo || !m_agcOn || needAgcGridBad || availPCount == 0) {
            m_agcIntegralMw = 0.0;
            m_hasRampedTarget = false;
            m_lastAgcMonoMs = 0;
            m_pfrLatched = false;
            m_hasPfrBaseP.fill(false, m_pkg.units.size());
            m_hasLastCmdP.fill(false, m_pkg.units.size());
        }
        if (!canRunAlgo || !m_avcOn || needAvcGridBad || availQCount == 0) {
            m_avcIntegralMvar = 0.0;
            m_svgSaturated = false;
            m_lastAvcMonoMs = 0;
            m_hasLastCmdQ.fill(false, m_pkg.units.size());
        }
    }

    // 6. 一次调频（PFR）判断：
    //    - External（默认）：检测到外部快频动作时，冻结反向 AGC 调节；
    //    - Software：高速直连 PCS 在 50ms 快环计算下垂附加有功 deltaP_pfr 并设快抢占标志。
    bool freezeAgcDown = false;
    bool freezeAgcUp = false;
    double pfrFastDeltaPMw = 0.0;

    if (canRunAlgo && m_pkg.pfr.mode == PfrMode::External && m_pkg.pfr.externalActiveYxId > 0) {
        if (isDigitalHealthy(input.externalPfrActive) && input.externalPfrActive.value != 0) {
            lockMask |= LockExternalPfr;
            out.pfrActive = true;
            if (gridFreqOk) {
                const double df = input.gridFreq.value - m_pkg.pfr.nominalFreqHz;
                if (df < 0.0) {
                    freezeAgcDown = true;  // 低频：硬件正在增出力，冻结 AGC 压降
                } else if (df > 0.0) {
                    freezeAgcUp = true;    // 高频：硬件正在降出力，冻结 AGC 上抬
                } else {
                    freezeAgcDown = true;
                    freezeAgcUp = true;
                }
            } else {
                freezeAgcDown = true;
                freezeAgcUp = true;
            }
        }
    } else if (canRunAlgo && m_agcOn && gridPOk && m_pkg.pfr.mode == PfrMode::Software
               && gridFreqOk && m_pkg.pfr.droopRatio > 0.0 && m_pkg.pfr.nominalFreqHz > 0.0) {
        const double df = input.gridFreq.value - m_pkg.pfr.nominalFreqHz;
        if (std::fabs(df) > m_pkg.pfr.deadbandHz) {
            const double effDf =
                (df > 0.0) ? (df - m_pkg.pfr.deadbandHz) : (df + m_pkg.pfr.deadbandHz);
            double fastPcsRated = 0.0;
            for (int i = 0; i < slots.size(); ++i) {
                if (slots.at(i).availP && slots.at(i).fastPcs) {
                    fastPcsRated += slots.at(i).pRated;
                }
            }
            if (fastPcsRated > 0.0) {
                const double rawDelta =
                    -(effDf / m_pkg.pfr.nominalFreqHz) / m_pkg.pfr.droopRatio * fastPcsRated;
                pfrFastDeltaPMw = clampVal(rawDelta, -m_pkg.pfr.maxDeltaPMw, m_pkg.pfr.maxDeltaPMw);
                if (std::fabs(pfrFastDeltaPMw) > 1e-6) {
                    out.pfrActive = true;
                    out.fastPreempt = true;
                }
            }
        }
    }

    if (!out.fastPreempt && m_pfrLatched) {
        // 退出软件一次调频（频率回到死区、停机闭锁或退出 AGC）时清除基准出力锁存。
        m_pfrLatched = false;
        m_hasPfrBaseP.fill(false, m_pkg.units.size());
    }

    // 7. AGC 有功闭环与软件一次调频快环（快环独立于慢环周期与积分，基于锁存 P_base 叠加）。
    if (out.fastPreempt) {
        // 软件一次调频快环：动作入口锁存各高速 PCS 的基准出力 P_base，按 P_base + pfrDeltaP 设定目标，
        // 不污染慢环 m_lastAgcMonoMs 与 m_agcIntegralMw，防止 20Hz 反复累加实测 pMeas 导致正反馈冲顶。
        QVector<int> fastUnits;
        for (int i = 0; i < slots.size(); ++i) {
            if (slots.at(i).availP && slots.at(i).fastPcs) {
                fastUnits.append(i);
                if (!m_pfrLatched || !m_hasPfrBaseP.at(i)) {
                    m_pfrBaseP[i] = clampVal(slots.at(i).pMeas, slots.at(i).pMin, slots.at(i).pMax);
                    m_hasPfrBaseP[i] = true;
                }
                slots[i].targetP =
                    clampVal(m_pfrBaseP.at(i), slots.at(i).pMin, slots.at(i).pMax);
            } else {
                m_hasPfrBaseP[i] = false;
            }
        }
        m_pfrLatched = !fastUnits.isEmpty();

        double rem = pfrFastDeltaPMw;
        for (int iter = 0; iter < 4 && std::fabs(rem) > 1e-6; ++iter) {
            const bool up = rem > 0.0;
            double roomSum = 0.0;
            for (int k = 0; k < fastUnits.size(); ++k) {
                const UnitSlot& u = slots.at(fastUnits.at(k));
                roomSum += up ? std::max(0.0, u.pMax - u.targetP)
                              : std::max(0.0, u.targetP - u.pMin);
            }
            if (roomSum <= 1e-9) {
                break;
            }
            double moved = 0.0;
            for (int k = 0; k < fastUnits.size(); ++k) {
                UnitSlot& u = slots[fastUnits.at(k)];
                const double room = up ? std::max(0.0, u.pMax - u.targetP)
                                       : std::max(0.0, u.targetP - u.pMin);
                const double nxt = clampVal(u.targetP + rem * (room / roomSum), u.pMin, u.pMax);
                moved += (nxt - u.targetP);
                u.targetP = nxt;
            }
            if (std::fabs(moved) <= 1e-9) {
                break;
            }
            rem -= moved;
        }
    } else {
        const bool agcDue =
            (m_lastAgcMonoMs == 0) || (input.nowMonoMs - m_lastAgcMonoMs >= m_pkg.agc.periodMs);
        if (canRunAlgo && m_agcOn && gridPOk && agcDue) {
            out.agcActive = true;
            const double agcDt =
                (m_lastAgcMonoMs > 0 && input.nowMonoMs > m_lastAgcMonoMs)
                    ? clampVal(static_cast<double>(input.nowMonoMs - m_lastAgcMonoMs) / 1000.0,
                               0.05, 10.0)
                    : dtSec;
            m_lastAgcMonoMs = input.nowMonoMs;

            double rawTarget = input.gridP.value;
            if (m_hasPTarget) {
                rawTarget = m_activePTargetMw;
            } else if (m_pkg.agc.targetSource == AgcTargetSource::Schedule) {
                rawTarget = m_pkg.agc.scheduleTargetMw;
            }
            rawTarget = clampPTarget(rawTarget);

            if (!m_hasRampedTarget) {
                m_agcRampedTargetMw = input.gridP.value;
                m_hasRampedTarget = true;
            }

            const double maxStep = std::max(0.01, m_pkg.agc.rampMwPerMin * agcDt / 60.0);
            const bool rampFrozen =
                (freezeAgcDown && rawTarget < m_agcRampedTargetMw)
                || (freezeAgcUp && rawTarget > m_agcRampedTargetMw);
            bool slewing = false;
            if (m_promotionHoldTicks > 0) {
                // 升主后 2 拍保持当前跟踪目标，防止切换跳变。
                --m_promotionHoldTicks;
            } else if (!rampFrozen) {
                const double diff = rawTarget - m_agcRampedTargetMw;
                if (std::fabs(diff) <= maxStep) {
                    m_agcRampedTargetMw = rawTarget;
                } else {
                    m_agcRampedTargetMw += (diff > 0.0 ? maxStep : -maxStep);
                    slewing = true;
                }
            }

            const double effectiveTarget = clampPTarget(m_agcRampedTargetMw);
            double err = effectiveTarget - input.gridP.value;
            const bool errFrozen = (freezeAgcDown && err < 0.0) || (freezeAgcUp && err > 0.0);
            if (errFrozen) {
                err = 0.0;
            }

            double desiredStationP = input.gridP.value;
            if (!errFrozen && std::fabs(err) > m_pkg.agc.deadbandMw) {
                const double pTerm = m_pkg.agc.kp * err;
                // 积分分离：斜坡跟踪阶段不累积积分，避免惯性滞后导致过冲；稳态阶段再由积分消除静差。
                const double nextInt =
                    slewing ? m_agcIntegralMw
                            : clampVal(m_agcIntegralMw + m_pkg.agc.ki * err * agcDt,
                                       -m_pkg.agc.integralLimitMw, m_pkg.agc.integralLimitMw);
                // 工业标准前馈 + PI 微调律：P_cmd = r_ramp + Kp*(r_ramp - P_meas) + I
                const double rawDesired = effectiveTarget + pTerm + nextInt;
                const double clampedDesired =
                    clampVal(rawDesired, out.stationPMinMw, out.stationPMaxMw);
                // 抗积分饱和：未在同向饱和且非斜坡段时才提交积分更新。
                const bool saturatedUp = (rawDesired > out.stationPMaxMw && err > 0.0);
                const bool saturatedDown = (rawDesired < out.stationPMinMw && err < 0.0);
                if (!slewing && !saturatedUp && !saturatedDown) {
                    m_agcIntegralMw = nextInt;
                }
                desiredStationP = clampedDesired;
            } else {
                // 死区内或被外部一次调频反向冻结时严格保持当前出力，不发多余指令。
                desiredStationP = input.gridP.value;
            }

            const double availDesired = desiredStationP - fixedBaseP;
            allocateActivePower(m_pkg.agc.allocPolicy, availDesired, &slots);
        }
    }

    // 8. AVC 连续两层无功协调（SVG 快速优先 → 先分配剩余无功缺口至逆变器/PCS → 再做 SVG 裕度置换）。
    const bool avcDue =
        (m_lastAvcMonoMs == 0) || (input.nowMonoMs - m_lastAvcMonoMs >= m_pkg.avc.periodMs);
    if (canRunAlgo && m_avcOn && !needAvcGridBad && avcDue) {
        out.avcActive = true;
        const double avcDt =
            (m_lastAvcMonoMs > 0 && input.nowMonoMs > m_lastAvcMonoMs)
                ? clampVal(static_cast<double>(input.nowMonoMs - m_lastAvcMonoMs) / 1000.0, 0.1,
                           15.0)
                : dtSec;
        m_lastAvcMonoMs = input.nowMonoMs;

        double deltaQTotal = 0.0;
        if (m_pkg.avc.mode == AvcMode::Voltage && gridVOk) {
            const double vErr = m_activeAvcTarget - input.gridV.value;
            if (std::fabs(vErr) > m_pkg.avc.vDeadbandKv) {
                const double qErr = vErr * m_pkg.avc.vGainMvarPerKv;
                const double iStep = m_pkg.avc.ki * qErr * avcDt;
                const double rawStep = m_pkg.avc.kp * qErr + iStep;
                const double baseQ = gridQOk ? input.gridQ.value : availQMeasSum;
                const double projQ = baseQ + rawStep;
                const bool satUp = (projQ > out.stationQMaxMvar + 1e-6 && qErr > 0.0);
                const bool satDn = (projQ < out.stationQMinMvar - 1e-6 && qErr < 0.0);
                if (!satUp && !satDn) {
                    m_avcIntegralMvar = clampVal(m_avcIntegralMvar + iStep,
                                                 -m_pkg.avc.integralLimitMvar,
                                                 m_pkg.avc.integralLimitMvar);
                }
                deltaQTotal = clampVal(projQ, out.stationQMinMvar, out.stationQMaxMvar) - baseQ;
            }
        } else if (m_pkg.avc.mode == AvcMode::Reactive && gridQOk) {
            const double qErr = m_activeAvcTarget - input.gridQ.value;
            if (std::fabs(qErr) > m_pkg.avc.qDeadbandMvar) {
                const double nextInt = clampVal(m_avcIntegralMvar + m_pkg.avc.ki * qErr * avcDt,
                                                -m_pkg.avc.integralLimitMvar,
                                                m_pkg.avc.integralLimitMvar);
                const double rawDesiredQ = m_activeAvcTarget + m_pkg.avc.kp * qErr + nextInt;
                const double desiredQ =
                    clampVal(rawDesiredQ, out.stationQMinMvar, out.stationQMaxMvar);
                const bool satUp = (rawDesiredQ > out.stationQMaxMvar + 1e-6 && qErr > 0.0);
                const bool satDn = (rawDesiredQ < out.stationQMinMvar - 1e-6 && qErr < 0.0);
                if (!satUp && !satDn) {
                    m_avcIntegralMvar = nextInt;
                }
                deltaQTotal = desiredQ - input.gridQ.value;
            }
        } else if (m_pkg.avc.mode == AvcMode::PowerFactor && gridPOk && gridQOk) {
            const double pAbs = std::fabs(input.gridP.value);
            const double sMag = std::hypot(pAbs, input.gridQ.value);
            if (sMag > 1e-3 && pAbs > 1e-3) {
                const double pfClamped = clampVal(std::fabs(m_activeAvcTarget), 0.5, 1.0);
                const double tgtSign = (m_activeAvcTarget < 0.0) ? -1.0 : 1.0;
                const double cosPhiMeas = pAbs / sMag;
                const double sinPhiMeas = input.gridQ.value / sMag;
                const double sinPhiTgt =
                    std::sqrt(std::max(0.0, 1.0 - pfClamped * pfClamped)) * tgtSign;
                // 保留 gridQ 无功极性（超前/滞后）：异号跨越 cos(phi)=1 时按连续弧距度量偏差。
                const double pfErrMag = (sinPhiMeas * sinPhiTgt >= 0.0)
                                            ? std::fabs(pfClamped - cosPhiMeas)
                                            : ((1.0 - pfClamped) + (1.0 - cosPhiMeas));
                if (pfErrMag > m_pkg.avc.pfDeadband) {
                    const double qTarget = pAbs * std::tan(std::acos(pfClamped)) * tgtSign;
                    const double qErr = qTarget - input.gridQ.value;
                    const double nextInt = clampVal(m_avcIntegralMvar + m_pkg.avc.ki * qErr * avcDt,
                                                    -m_pkg.avc.integralLimitMvar,
                                                    m_pkg.avc.integralLimitMvar);
                    const double rawDesiredQ = qTarget + m_pkg.avc.kp * qErr + nextInt;
                    const double desiredQ =
                        clampVal(rawDesiredQ, out.stationQMinMvar, out.stationQMaxMvar);
                    const bool satUp = (rawDesiredQ > out.stationQMaxMvar + 1e-6 && qErr > 0.0);
                    const bool satDn = (rawDesiredQ < out.stationQMinMvar - 1e-6 && qErr < 0.0);
                    if (!satUp && !satDn) {
                        m_avcIntegralMvar = nextInt;
                    }
                    deltaQTotal = desiredQ - input.gridQ.value;
                }
            }
        }

        QVector<int> svgIdx;
        QVector<int> invIdx;
        double svgRatedCap = 0.0;
        for (int i = 0; i < slots.size(); ++i) {
            if (!slots.at(i).availQ) {
                continue;
            }
            if (slots.at(i).kind == UnitKind::Svg) {
                svgIdx.append(i);
                svgRatedCap += std::max(std::fabs(slots.at(i).qMax), std::fabs(slots.at(i).qMin));
            } else {
                invIdx.append(i);
            }
        }

        // 第一层：SVG 优先吸收快速无功需求。
        double svgAbsorbed = 0.0;
        if (!svgIdx.isEmpty() && std::fabs(deltaQTotal) > 1e-6) {
            allocateReactivePool(svgIdx, deltaQTotal, &slots, &svgAbsorbed);
        }
        const double qResidual = deltaQTotal - svgAbsorbed;

        // 第二层（先补缺口）：SVG 未能吸收的剩余无功缺口优先分配给逆变器/PCS，防止先回退 SVG 损失总无功出力。
        double invGapAbsorbed = 0.0;
        if (!invIdx.isEmpty() && std::fabs(qResidual) > 1e-6) {
            allocateReactivePool(invIdx, qResidual, &slots, &invGapAbsorbed);
        }

        // 第三层（再做裕度置换）：缺口分配完成后，若 SVG 仍超出保留阈值且逆变器尚有余量，再平稳置换回退 SVG。
        if (svgRatedCap > 1e-6) {
            double svgAfter = 0.0;
            for (int k = 0; k < svgIdx.size(); ++k) {
                svgAfter += slots.at(svgIdx.at(k)).targetQ;
            }
            const double reserveLimit = svgRatedCap * m_pkg.avc.svgReserveRatio;
            if (std::fabs(svgAfter) > reserveLimit && !invIdx.isEmpty()
                && m_pkg.avc.svgTransferStepMvar > 0.0) {
                const double excess = (svgAfter > 0.0) ? (svgAfter - reserveLimit)
                                                       : (svgAfter + reserveLimit);
                const double transfer =
                    clampVal(excess, -m_pkg.avc.svgTransferStepMvar, m_pkg.avc.svgTransferStepMvar);
                double invAccepted = 0.0;
                allocateReactivePool(invIdx, transfer, &slots, &invAccepted);
                if (std::fabs(invAccepted) > 1e-6) {
                    allocateReactivePool(svgIdx, -invAccepted, &slots, nullptr);
                }
            }
            double svgFinal = 0.0;
            for (int k = 0; k < svgIdx.size(); ++k) {
                svgFinal += slots.at(svgIdx.at(k)).targetQ;
            }
            m_svgSaturated = (std::fabs(svgFinal) >= svgRatedCap * 0.98)
                             || (std::fabs(qResidual) > 1e-3);
        } else {
            m_svgSaturated = true;
        }
    } else if (canRunAlgo && m_avcOn && !needAvcGridBad) {
        // 非 AVC 触发拍：沿用最近一次有效无功指令作为功率圆校核基线，消除跨周期紧急让渡震荡。
        for (int i = 0; i < slots.size(); ++i) {
            if (!slots.at(i).availQ) {
                continue;
            }
            const UnitRuntimeInput ui =
                (i < input.units.size()) ? input.units.at(i) : UnitRuntimeInput();
            if (ui.hasLastSentQ) {
                slots[i].targetQ = clampVal(ui.lastSentQ, slots.at(i).qMin, slots.at(i).qMax);
            } else if (m_hasLastCmdQ.at(i)) {
                slots[i].targetQ =
                    clampVal(m_lastCmdQ.at(i), slots.at(i).qMin, slots.at(i).qMax);
            }
        }
    }

    // 9. P/Q 视在功率圆冲突仲裁（P^2 + Q^2 <= S_N^2）。
    const bool emergencyVoltageYield =
        (canRunAlgo && m_pkg.avc.pqPolicy == PqConflictPolicy::VoltageEmergencyYield && m_avcOn
         && gridVOk && m_svgSaturated
         && (input.gridV.value < m_pkg.avc.vEmergLowKv
             || input.gridV.value > m_pkg.avc.vEmergHighKv));

    QVector<bool> unitYieldedP(slots.size(), false);
    for (int i = 0; i < slots.size(); ++i) {
        UnitSlot& u = slots[i];
        if (u.kind == UnitKind::Svg || u.sRated <= 0.0) {
            continue;
        }
        const double s2 = u.sRated * u.sRated;
        if (u.targetP * u.targetP + u.targetQ * u.targetQ <= s2 + 1e-9) {
            continue;
        }
        if (emergencyVoltageYield) {
            const double prevTargetP = u.targetP;
            u.targetQ = clampVal(u.targetQ, -u.sRated, u.sRated);
            const double pLim = std::sqrt(std::max(0.0, s2 - u.targetQ * u.targetQ));
            u.targetP = clampVal(u.targetP, std::max(u.pMin, -pLim), std::min(u.pMax, pLim));
            if (std::fabs(u.targetP - prevTargetP) > 1e-6) {
                unitYieldedP[i] = true;
            }
        } else {
            u.targetP = clampVal(u.targetP, -u.sRated, u.sRated);
            const double qLim = std::sqrt(std::max(0.0, s2 - u.targetP * u.targetP));
            u.targetQ = clampVal(u.targetQ, std::max(u.qMin, -qLim), std::min(u.qMax, qLim));
        }
    }

    // 10. 输出试算结果与车道 A 自动遥调邮箱请求（调试态与硬闭锁态严格零发令）。
    out.trials.reserve(slots.size());
    for (int i = 0; i < slots.size(); ++i) {
        const UnitSlot& u = slots.at(i);
        const UnitConfig& uc = m_pkg.units.at(i);
        const UnitRuntimeInput ui =
            (i < input.units.size()) ? input.units.at(i) : UnitRuntimeInput();

        UnitTrialResult tr;
        tr.unitId = uc.unitId;
        tr.available = u.availP || u.availQ;
        tr.targetP = round4(u.targetP);
        tr.targetQ = round4(u.targetQ);
        out.trials.append(tr);

        if (!canSendPhysical) {
            continue;
        }

        const bool fastPcsPreempt = (out.fastPreempt && u.fastPcs);
        const bool emergencyYieldDispatch = unitYieldedP.at(i);
        if (u.availP && (out.agcActive || fastPcsPreempt || emergencyYieldDispatch)) {
            const double refP = ui.hasLastSentP ? ui.lastSentP
                                                : (m_hasLastCmdP.at(i) ? m_lastCmdP.at(i) : u.pMeas);
            const double sendDeadband = fastPcsPreempt ? 1e-4 : uc.pDeadband;
            if (std::fabs(u.targetP - refP) > sendDeadband) {
                rtdb::AutoSetpointRequest req = rtdb::AutoSetpointRequest::empty();
                req.targetKind = uc.pSetTargetKind;
                req.targetId = uc.pSetTargetId;
                req.value = round4(u.targetP);
                req.CONTROLTYPE = uc.pSetControlType;
                req.objectId = static_cast<std::int32_t>(m_pkg.objectId);
                req.issuerEpoch = input.roleEpoch;
                req.priority = fastPcsPreempt ? rtdb::AutoPriorityFast
                                              : rtdb::AutoPriorityNormal;
                req.flags = fastPcsPreempt ? rtdb::AutoFlagFast : rtdb::AutoFlagNone;
                req.validUntilMonoMs =
                    (m_pkg.setpointTtlMs > 0 && input.nowMonoMs > 0)
                        ? (input.nowMonoMs + m_pkg.setpointTtlMs)
                        : 0;
                out.setpoints.append(req);
            }
        }

        if (u.availQ && out.avcActive) {
            const double refQ = ui.hasLastSentQ ? ui.lastSentQ
                                                : (m_hasLastCmdQ.at(i) ? m_lastCmdQ.at(i) : u.qMeas);
            if (std::fabs(u.targetQ - refQ) > uc.qDeadband) {
                rtdb::AutoSetpointRequest req = rtdb::AutoSetpointRequest::empty();
                req.targetKind = uc.qSetTargetKind;
                req.targetId = uc.qSetTargetId;
                req.value = round4(u.targetQ);
                req.CONTROLTYPE = uc.qSetControlType;
                req.objectId = static_cast<std::int32_t>(m_pkg.objectId);
                req.issuerEpoch = input.roleEpoch;
                req.priority = rtdb::AutoPriorityNormal;
                req.flags = rtdb::AutoFlagNone;
                req.validUntilMonoMs =
                    (m_pkg.setpointTtlMs > 0 && input.nowMonoMs > 0)
                        ? (input.nowMonoMs + m_pkg.setpointTtlMs)
                        : 0;
                out.setpoints.append(req);
            }
        }
    }

    // 11. 仅在闭锁状态边沿写 HTVQCLOG（不每拍刷库）。
    if (!m_hasStepped || lockMask != m_lastLockMask) {
        if (m_hasStepped || lockMask != LockNone) {
            out.logs.append(makeLog(RecLockChange, ActAgc,
                                    lockMask == LockNone ? QStringLiteral("闭锁解除")
                                                         : QStringLiteral("闭锁状态变更"),
                                    describeLockMask(lockMask), describeLockMask(m_lastLockMask),
                                    describeLockMask(lockMask), QStringLiteral("AGVC"),
                                    QStringLiteral("AGVC"), input.nowUtcMs));
        }
        m_lastLockMask = lockMask;
        m_hasStepped = true;
    }

    // 12. 填充虚装置返送 YC/YX（仅主机写，经 ImageSync 实时镜像至备机实现无扰跟踪）。
    out.lockMask = lockMask;
    out.activePTargetMw = m_activePTargetMw;
    out.activeAvcTarget = m_activeAvcTarget;
    if (masterNow) {
        const VirtualPointMap& vp = m_pkg.virtualPoints;
        auto pushYc = [&](qint64 id, double val) {
            if (id > 0) {
                VirtualAnalogOut v;
                v.signalId = id;
                v.value = val;
                out.virtualAnalogs.append(v);
            }
        };
        auto pushYx = [&](qint64 id, bool on) {
            if (id > 0) {
                VirtualDigitalOut v;
                v.signalId = id;
                v.value = on ? 1 : 0;
                out.virtualDigitals.append(v);
            }
        };
        pushYc(vp.activePTargetYcId, m_activePTargetMw);
        pushYc(vp.activeQTargetYcId, m_activeAvcTarget);
        pushYc(vp.pCapMaxYcId, out.stationPMaxMw);
        pushYc(vp.pCapMinYcId, out.stationPMinMw);
        pushYc(vp.qCapMaxYcId, out.stationQMaxMvar);
        pushYc(vp.qCapMinYcId, out.stationQMinMvar);
        pushYc(vp.agcIntegralYcId, m_agcIntegralMw);
        pushYc(vp.avcIntegralYcId, m_avcIntegralMvar);
        pushYc(vp.agcRampedYcId, m_agcRampedTargetMw);
        pushYc(vp.lockMaskYcId, static_cast<double>(lockMask));
        pushYc(vp.packageCrcYcId, static_cast<double>(m_pkg.crc32));

        pushYx(vp.agcOnYxId, m_agcOn);
        pushYx(vp.avcOnYxId, m_avcOn);
        pushYx(vp.remoteYxId, m_remoteMode);
        pushYx(vp.debugYxId, m_debugMode);
        pushYx(vp.lockedYxId, (lockMask & ~static_cast<quint32>(LockDebugMode)) != 0u);
    }

    return out;
}

void Engine::confirmSetpointDispatched(qint64 targetKind, qint64 targetId, double value)
{
    if (targetId <= 0 || !std::isfinite(value)) {
        return;
    }
    for (int i = 0; i < m_pkg.units.size(); ++i) {
        const UnitConfig& uc = m_pkg.units.at(i);
        if (uc.pSetTargetId == targetId && uc.pSetTargetKind == targetKind
            && i < m_lastCmdP.size() && i < m_hasLastCmdP.size()) {
            m_lastCmdP[i] = value;
            m_hasLastCmdP[i] = true;
        }
        if (uc.qSetTargetId == targetId && uc.qSetTargetKind == targetKind
            && i < m_lastCmdQ.size() && i < m_hasLastCmdQ.size()) {
            m_lastCmdQ[i] = value;
            m_hasLastCmdQ[i] = true;
        }
    }
}

}  // namespace agvc
}  // namespace arp
