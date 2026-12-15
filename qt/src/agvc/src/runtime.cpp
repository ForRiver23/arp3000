#include "arp/agvc/runtime.h"

#include "arp/scada/records.h"

#include <QtCore/QDateTime>
#include <QtCore/QHash>
#include <QtCore/QMutex>
#include <QtCore/QMutexLocker>
#include <QtCore/QSet>
#include <QtCore/QStringList>

#include <algorithm>
#include <cmath>
#include <thread>

namespace arp {
namespace agvc {

namespace {

const int kMaxPendingLogs = 2048;

QStringList watchedAgvcTables()
{
    return QStringList() << QStringLiteral("SYSINFOTABLE") << QStringLiteral("AGVCADJUSTOBJ")
                         << QStringLiteral("CFGAGVCPARAM") << QStringLiteral("CFGAGVCVIRTUAL")
                         << QStringLiteral("CFGAGVCUNIT") << QStringLiteral("FILECONF")
                         << QStringLiteral("CFGSIGNMODEL") << QStringLiteral("CFGEQUIP")
                         << QStringLiteral("CFGBAY") << QStringLiteral("HISSIGNDATA");
}

bool isMasterRole(int role)
{
    return role == rtdb::NodeRoleMaster || role == rtdb::NodeRoleUnknown;
}

void collectUniqueId(qint64 id, std::vector<std::int64_t>* ids, QHash<qint64, int>* indexMap)
{
    if (id <= 0 || indexMap->contains(id)) {
        return;
    }
    indexMap->insert(id, static_cast<int>(ids->size()));
    ids->push_back(id);
}

AnalogSample lookupAnalog(qint64 id, const QHash<qint64, int>& idxMap,
                          const std::vector<rtdb::AnalogRawValue>& rawVals,
                          const std::vector<bool>& found)
{
    AnalogSample s;
    if (id <= 0 || !idxMap.contains(id)) {
        return s;
    }
    const int idx = idxMap.value(id);
    if (idx < 0 || static_cast<std::size_t>(idx) >= found.size() || !found[idx]) {
        return s;
    }
    const rtdb::AnalogRawValue& rv = rawVals[idx];
    s.present = true;
    s.value = (rv.rawFieldMonoMs > 0) ? rv.rawFieldValue : rv.REALVALUE;
    s.status = rv.STATUS;
    s.monoMs = rv.rawFieldMonoMs;
    s.manualState = rv.manual;
    return s;
}

DigitalSample lookupDigital(qint64 id, const QHash<qint64, int>& idxMap,
                            const std::vector<rtdb::DigitalValue>& vals,
                            const std::vector<bool>& found, const rtdb::RtdbMng* rtdb)
{
    DigitalSample s;
    if (id <= 0 || !idxMap.contains(id)) {
        return s;
    }
    const int idx = idxMap.value(id);
    if (idx < 0 || static_cast<std::size_t>(idx) >= found.size() || !found[idx]) {
        return s;
    }
    const rtdb::DigitalValue& dv = vals[idx];
    s.present = true;
    s.value = static_cast<int>(dv.REALVALUE);
    s.status = dv.STATUS;
    const int ms = rtdb->manualState(rtdb::ManualPointDigital, id);
    s.manualState = (ms >= 0) ? ms : rtdb::ManualStateNone;
    return s;
}

quint32 doubleToCrc32(double value)
{
    if (!std::isfinite(value) || value < 0.0 || value > 4294967295.0) {
        return 0u;
    }
    return static_cast<quint32>(value + 0.5);
}

}  // namespace

struct Runtime::AsyncReloadState {
    QMutex mutex;
    std::thread worker;
    bool running;
    bool ready;
    quint32 reqGeneration;
    qint64 loadedVersion;
    bool needApply;
    bool failed;
    QString error;
    bool sysOn;
    QVector<LoadedObject> objects;
    ActiveSignBlocks signs;

    AsyncReloadState()
        : mutex()
        , worker()
        , running(false)
        , ready(false)
        , reqGeneration(0u)
        , loadedVersion(-1)
        , needApply(false)
        , failed(false)
        , error()
        , sysOn(false)
        , objects()
        , signs()
    {
    }
};

Runtime::Runtime()
    : m_config()
    , m_ownedDb()
    , m_rtdb(nullptr)
    , m_ownsRtdb(false)
    , m_started(false)
    , m_systemAgvcOn(false)
    , m_engines()
    , m_signBlocks()
    , m_configWatch(watchedAgvcTables())
    , m_lastSignGen(0u)
    , m_lastSnapshotSaveMonoMs(0)
    , m_dbRetryAfterMonoMs(0)
    , m_asyncReload(new AsyncReloadState())
    , m_pendingLogs()
    , m_stats()
{
}

Runtime::~Runtime()
{
    stop();
}

db::Database* Runtime::activeDb()
{
    return m_config.externalDb != nullptr ? m_config.externalDb : &m_ownedDb;
}

bool Runtime::ensureDbOpen(qint64 nowMonoMs, QString* error)
{
    db::Database* db = activeDb();
    if (db->isOpen()) {
        return true;
    }
    if (m_config.externalDb != nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("外部数据库连接未打开");
        }
        return false;
    }
    if (nowMonoMs > 0 && nowMonoMs < m_dbRetryAfterMonoMs) {
        return false;
    }
    QString err;
    if (!m_ownedDb.loadFromIni(m_config.dbConfigPath, &err) || !m_ownedDb.open(&err)) {
        recordDbError(err, nowMonoMs);
        if (error != nullptr) {
            *error = err;
        }
        return false;
    }
    return true;
}

void Runtime::recordDbError(const QString& err, qint64 nowMonoMs)
{
    m_stats.dbErrors += 1;
    m_stats.lastError = err;
    m_dbRetryAfterMonoMs = nowMonoMs + std::max(200, m_config.dbRetryPeriodMs);
    if (m_config.externalDb == nullptr && m_ownedDb.isOpen()) {
        m_ownedDb.close();
    }
}

bool Runtime::start(const RuntimeConfig& config, QString* error)
{
    stop();
    m_config = config;
    m_stats = RuntimeStats();
    m_pendingLogs.clear();

    if (m_config.externalRtdb != nullptr) {
        m_rtdb = m_config.externalRtdb;
        m_ownsRtdb = false;
        if (!m_rtdb->isOpen()) {
            if (error != nullptr) {
                *error = QStringLiteral("注入的实时库尚未打开");
            }
            return false;
        }
    } else {
        if (m_config.instanceName.isEmpty()) {
            if (error != nullptr) {
                *error = QStringLiteral("--instance 必填");
            }
            return false;
        }
        m_rtdb = &rtdb::RtdbMng::instance();
        const rtdb::WriteStatus ws = m_rtdb->attachShared(m_config.instanceName.toStdString());
        if (ws != rtdb::kOk) {
            if (error != nullptr) {
                *error = QStringLiteral("附着实时库实例 %1 失败（状态码=%2）")
                             .arg(m_config.instanceName)
                             .arg(static_cast<int>(ws));
            }
            m_rtdb = nullptr;
            return false;
        }
        m_ownsRtdb = true;
    }

    if (m_config.externalDb == nullptr && m_config.dbConfigPath.isEmpty()) {
        if (error != nullptr) {
            *error = QStringLiteral("--db-config 必填");
        }
        stop();
        return false;
    }

    QString dbErr;
    if (!ensureDbOpen(0, &dbErr)) {
        if (error != nullptr) {
            *error = dbErr;
        }
        stop();
        return false;
    }

    const rtdb::ConfigStamp initStamp = m_rtdb->configStamp();
    qint64 initVer = 0;
    QString verErr;
    if (!operate::readConfigVersion(activeDb(), &initVer, &verErr)) {
        initVer = initStamp.generation != 0u ? initStamp.version : -1;
    }
    m_configWatch.markLoaded(initStamp.generation, initVer);

    const qint64 nowUtcMs = QDateTime::currentMSecsSinceEpoch();
    if (!reloadFromDatabase(nowUtcMs, true, &dbErr)) {
        if (error != nullptr) {
            *error = dbErr;
        }
        stop();
        return false;
    }

    m_lastSignGen = m_rtdb->signGeneration();
    m_lastSnapshotSaveMonoMs = rtdb::RtdbMng::monotonicNowMs();
    m_started = true;
    return true;
}

void Runtime::joinAsyncReload()
{
    if (!m_asyncReload) {
        return;
    }
    if (m_asyncReload->worker.joinable()) {
        m_asyncReload->worker.join();
    }
    QMutexLocker locker(&m_asyncReload->mutex);
    m_asyncReload->running = false;
    m_asyncReload->ready = false;
    m_asyncReload->objects.clear();
}

void Runtime::stop()
{
    joinAsyncReload();
    if (m_started) {
        const qint64 nowUtcMs = QDateTime::currentMSecsSinceEpoch();
        const qint64 nowMonoMs = rtdb::RtdbMng::monotonicNowMs();
        int effectiveRole = m_rtdb != nullptr ? m_rtdb->effectiveNodeRole(nowMonoMs) : -1;
        if (m_config.redundant && effectiveRole != rtdb::NodeRoleMaster) {
            effectiveRole = rtdb::NodeRoleStandby;
        }
        if (isMasterRole(effectiveRole)) {
            flushRuntimeSnapshots(nowUtcMs, nullptr);
            if (!m_pendingLogs.isEmpty()) {
                flushVqcLogs(QVector<VqcLogEntry>(), nowMonoMs);
            }
        }
    }
    m_engines.clear();
    m_signBlocks = ActiveSignBlocks();
    m_pendingLogs.clear();
    m_systemAgvcOn = false;
    if (m_ownsRtdb && m_rtdb != nullptr) {
        m_rtdb->close();
    }
    m_rtdb = nullptr;
    m_ownsRtdb = false;
    if (m_config.externalDb == nullptr && m_ownedDb.isOpen()) {
        m_ownedDb.close();
    }
    m_started = false;
}

bool Runtime::reloadFromDatabase(qint64 nowUtcMs, bool initial, QString* error)
{
    db::Database* db = activeDb();
    bool sysOn = false;
    if (!Store::loadSystemAgvcOn(db, &sysOn, error)) {
        return false;
    }
    QVector<LoadedObject> loaded;
    if (!Store::loadObjects(db, &loaded, error)) {
        return false;
    }
    ActiveSignBlocks signs;
    if (!Store::loadActiveSignBlocks(db, &signs, error)) {
        return false;
    }
    applyLoadedState(sysOn, loaded, signs, nowUtcMs, initial);
    return true;
}

void Runtime::applyLoadedState(bool sysOn, const QVector<LoadedObject>& loaded,
                               const ActiveSignBlocks& signs, qint64 nowUtcMs, bool initial)
{
    m_systemAgvcOn = sysOn;
    m_signBlocks = signs;

    QHash<qint64, std::size_t> existingIdx;
    for (std::size_t i = 0; i < m_engines.size(); ++i) {
        existingIdx.insert(m_engines[i]->package().objectId, i);
    }

    std::vector<std::unique_ptr<Engine> > nextEngines;
    nextEngines.reserve(static_cast<std::size_t>(loaded.size()));
    QVector<VqcLogEntry> reloadLogs;

    for (int i = 0; i < loaded.size(); ++i) {
        const LoadedObject& lo = loaded.at(i);
        const bool effAgcOn = m_systemAgvcOn && lo.agcOn;
        const bool effAvcOn = m_systemAgvcOn && lo.avcOn;

        if (!initial && existingIdx.contains(lo.package.objectId)) {
            const std::size_t oldPos = existingIdx.value(lo.package.objectId);
            std::unique_ptr<Engine> eng(m_engines[oldPos].release());
            if (eng->package().crc32 != lo.package.crc32) {
                reloadLogs.append(eng->reloadPackage(lo.package, nowUtcMs));
            }
            eng->applyDatabaseFlags(effAgcOn, effAvcOn, lo.debugMode, nowUtcMs, &reloadLogs);
            nextEngines.push_back(std::move(eng));
        } else {
            ObjectPackage pkg = lo.package;
            pkg.agc.enabled = effAgcOn;
            pkg.avc.enabled = effAvcOn;
            pkg.debugMode = lo.debugMode;
            std::unique_ptr<Engine> eng(new Engine(pkg));
            if (initial && lo.hasSnapshot) {
                eng->restoreSnapshot(lo.snapshot);
                // 仍以库内 AGVCON / AGVCADJUSTOBJ 开关为最终准绳。
                eng->applyDatabaseFlags(effAgcOn, effAvcOn, lo.debugMode, nowUtcMs, nullptr);
            }
            nextEngines.push_back(std::move(eng));
        }
    }

    m_engines.swap(nextEngines);
    if (!initial) {
        m_stats.configReloads += 1;
        for (int i = 0; i < reloadLogs.size(); ++i) {
            m_pendingLogs.append(reloadLogs.at(i));
        }
    }
}

void Runtime::handleConfigWatch(qint64 nowUtcMs, qint64 nowMonoMs)
{
    const rtdb::ConfigStamp cfgStamp = m_rtdb->configStamp();

    // 生产服务（externalDb == nullptr）通过独立后台连接查库过滤与预装载，绝不阻塞 50ms 快环。
    if (m_config.externalDb == nullptr && m_asyncReload) {
        bool hasReady = false;
        bool isRunning = false;
        quint32 doneGen = 0u;
        qint64 doneVer = -1;
        bool doneApply = false;
        bool doneFailed = false;
        QString doneErr;
        bool doneSysOn = false;
        QVector<LoadedObject> doneObjs;
        ActiveSignBlocks doneSigns;
        {
            QMutexLocker locker(&m_asyncReload->mutex);
            isRunning = m_asyncReload->running;
            if (!isRunning && m_asyncReload->ready) {
                hasReady = true;
                m_asyncReload->ready = false;
                doneGen = m_asyncReload->reqGeneration;
                doneVer = m_asyncReload->loadedVersion;
                doneApply = m_asyncReload->needApply;
                doneFailed = m_asyncReload->failed;
                doneErr = m_asyncReload->error;
                doneSysOn = m_asyncReload->sysOn;
                doneObjs = m_asyncReload->objects;
                doneSigns = m_asyncReload->signs;
                m_asyncReload->objects.clear();
            }
        }
        if (isRunning) {
            return;
        }
        if (hasReady) {
            if (m_asyncReload->worker.joinable()) {
                m_asyncReload->worker.join();
            }
            if (doneFailed) {
                recordDbError(doneErr, nowMonoMs);
                return;
            }
            if (doneApply) {
                applyLoadedState(doneSysOn, doneObjs, doneSigns, nowUtcMs, false);
                m_lastSignGen = m_rtdb->signGeneration();
            }
            m_configWatch.reloaded(doneGen, doneVer);
        }

        if (!m_configWatch.changed(cfgStamp.generation)) {
            return;
        }
        if (nowMonoMs > 0 && nowMonoMs < m_dbRetryAfterMonoMs) {
            return;
        }
        if (m_asyncReload->worker.joinable()) {
            m_asyncReload->worker.join();
        }
        const QString dbCfgPath = m_config.dbConfigPath;
        const qint64 prevVer = m_configWatch.loadedVersion();
        const quint32 reqGen = cfgStamp.generation;
        const qint64 reqVer = cfgStamp.version;
        AsyncReloadState* st = m_asyncReload.get();
        {
            QMutexLocker locker(&st->mutex);
            st->running = true;
            st->ready = false;
            st->failed = false;
            st->needApply = false;
            st->error.clear();
        }
        st->worker = std::thread([st, dbCfgPath, prevVer, reqGen, reqVer]() {
            db::Database bgDb;
            QString err;
            bool failed = false;
            bool needApply = false;
            qint64 finalVer = prevVer;
            bool sysOn = false;
            QVector<LoadedObject> objs;
            ActiveSignBlocks signs;

            if (!bgDb.loadFromIni(dbCfgPath, &err) || !bgDb.open(&err)) {
                failed = true;
            } else {
                operate::ConfigWatch localWatch(watchedAgvcTables());
                localWatch.markLoaded(reqGen ^ 1u, prevVer);
                QString why;
                bool doReload = localWatch.needsReload(reqGen, reqVer, &bgDb, &why, &err);
                if (!doReload && err.isEmpty() && prevVer >= 0 && reqVer > prevVer) {
                    QSet<QString> allTouched;
                    if (operate::readChangedTables(&bgDb, prevVer, reqVer, &allTouched, &err)
                        && allTouched.isEmpty()) {
                        doReload = true;
                    }
                }
                if (!err.isEmpty()) {
                    failed = true;
                } else if (doReload) {
                    qint64 preVer = reqVer;
                    QString verErr;
                    if (!operate::readConfigVersion(&bgDb, &preVer, &verErr)) {
                        preVer = reqGen != 0u ? reqVer : -1;
                    }
                    if (Store::loadSystemAgvcOn(&bgDb, &sysOn, &err)
                        && Store::loadObjects(&bgDb, &objs, &err)
                        && Store::loadActiveSignBlocks(&bgDb, &signs, &err)) {
                        needApply = true;
                        finalVer = preVer;
                    } else {
                        failed = true;
                    }
                } else {
                    finalVer = localWatch.loadedVersion();
                }
                bgDb.close();
            }

            QMutexLocker locker(&st->mutex);
            st->reqGeneration = reqGen;
            st->loadedVersion = finalVer;
            st->needApply = needApply;
            st->failed = failed;
            st->error = err;
            st->sysOn = sysOn;
            st->objects = objs;
            st->signs = signs;
            st->running = false;
            st->ready = true;
        });
        return;
    }

    // 注入 externalDb 的单线程进程内测试模式：同步按 AGVC 相关表精确过滤。
    if (!m_configWatch.changed(cfgStamp.generation)) {
        return;
    }
    QString err;
    if (!ensureDbOpen(nowMonoMs, &err)) {
        return;
    }
    const qint64 prevVer = m_configWatch.loadedVersion();
    QString why;
    bool doReload =
        m_configWatch.needsReload(cfgStamp.generation, cfgStamp.version, activeDb(), &why, &err);
    if (!doReload && err.isEmpty() && prevVer >= 0 && cfgStamp.version > prevVer) {
        QSet<QString> allTouched;
        if (operate::readChangedTables(activeDb(), prevVer, cfgStamp.version, &allTouched, &err)
            && allTouched.isEmpty()) {
            doReload = true;
        }
    }
    if (!err.isEmpty()) {
        recordDbError(err, nowMonoMs);
        return;
    }
    if (doReload) {
        qint64 preVer = cfgStamp.version;
        QString verErr;
        if (!operate::readConfigVersion(activeDb(), &preVer, &verErr)) {
            preVer = cfgStamp.generation != 0u ? cfgStamp.version : -1;
        }
        if (reloadFromDatabase(nowUtcMs, false, &err)) {
            m_configWatch.reloaded(cfgStamp.generation, preVer);
            m_lastSignGen = m_rtdb->signGeneration();
        } else {
            recordDbError(err, nowMonoMs);
        }
    }
}

bool Runtime::reloadSigns(qint64 nowMonoMs)
{
    QString err;
    if (!ensureDbOpen(nowMonoMs, &err)) {
        return false;
    }
    ActiveSignBlocks nextSigns;
    if (!Store::loadActiveSignBlocks(activeDb(), &nextSigns, &err)) {
        recordDbError(err, nowMonoMs);
        return false;
    }
    m_signBlocks = nextSigns;
    m_stats.signReloads += 1;
    return true;
}

void Runtime::drainVirtualCommands(int effectiveRole, qint64 nowUtcMs, qint64 nowMonoMs,
                                       QVector<VqcLogEntry>* pendingLogs)
{
    std::vector<rtdb::ControlTargetKey> ownedTargets;
    auto addTarget = [&](qint64 kind, qint64 id) {
        if (id > 0) {
            rtdb::ControlTargetKey k;
            k.targetKind = kind;
            k.targetId = id;
            ownedTargets.push_back(k);
        }
    };
    for (std::size_t i = 0; i < m_engines.size(); ++i) {
        const VirtualPointMap& vp = m_engines[i]->package().virtualPoints;
        addTarget(vp.agcTargetKind, vp.agcTargetCmdId);
        addTarget(vp.avcTargetKind, vp.avcTargetCmdId);
        addTarget(rtdb::SetpointTargetControl, vp.agcEnableCmdId);
        addTarget(rtdb::SetpointTargetControl, vp.avcEnableCmdId);
        addTarget(rtdb::SetpointTargetControl, vp.debugModeCmdId);
        addTarget(rtdb::SetpointTargetControl, vp.remoteModeCmdId);
    }
    if (ownedTargets.empty()) {
        return;
    }
    std::sort(ownedTargets.begin(), ownedTargets.end(),
              [](const rtdb::ControlTargetKey& a, const rtdb::ControlTargetKey& b) {
                  if (a.targetKind != b.targetKind) {
                      return a.targetKind < b.targetKind;
                  }
                  return a.targetId < b.targetId;
              });

    rtdb::CommandValue cmd = rtdb::CommandValue::empty();
    while (m_rtdb->popVirtualDownForTargets(&ownedTargets[0], ownedTargets.size(), &cmd)) {
        m_stats.virtualCommandsHandled += 1;

        VirtualCmdDecision decision;
        Engine* matchedEngine = nullptr;
        bool oldAgcOn = false;
        bool oldAvcOn = false;
        bool oldDebug = false;

        if (!m_systemAgvcOn) {
            decision.handled = true;
            decision.accepted = false;
            decision.reason = QStringLiteral("站级总开关 AGVCON 未投入");
        } else {
            for (std::size_t i = 0; i < m_engines.size(); ++i) {
                oldAgcOn = m_engines[i]->agcOn();
                oldAvcOn = m_engines[i]->avcOn();
                oldDebug = m_engines[i]->debugMode();
                decision = m_engines[i]->handleVirtualCommand(cmd, effectiveRole, nowUtcMs);
                if (decision.handled) {
                    matchedEngine = m_engines[i].get();
                    break;
                }
            }
            if (!decision.handled) {
                decision.accepted = false;
                decision.reason = QStringLiteral("未找到匹配的虚装置控制目标");
            }
        }

        if (decision.accepted) {
            m_stats.virtualCommandsAccepted += 1;
        } else {
            m_stats.virtualCommandsRejected += 1;
        }

        rtdb::ControlResult receipt = rtdb::ControlResult::empty();
        receipt.CTRLSIGNALID = cmd.CTRLSIGNALID;
        receipt.targetKind = cmd.targetKind;
        receipt.controlStep = cmd.controlStep;
        receipt.resultCode =
            decision.accepted ? scada::control_result::Success : scada::control_result::Rejected;
        receipt.CURRENTTIMETAG = nowUtcMs;
        receipt.source = rtdb::ControlResultSourceFront;
        receipt.requestId = cmd.requestId;
        rtdb::copyUtf8Field(decision.reason.toUtf8().toStdString(), receipt.reason,
                            sizeof(receipt.reason));
        m_rtdb->writeControlResult(receipt);

        for (int i = 0; i < decision.logs.size(); ++i) {
            pendingLogs->append(decision.logs.at(i));
        }

        // 执行态虚装置命令改变了 AGC/AVC/调试开关时同步落盘 AGVCADJUSTOBJ（不递增改库版本）。
        if (matchedEngine != nullptr && decision.accepted &&
            (cmd.controlStep == scada::control_phase::Idle ||
             cmd.controlStep == scada::control_phase::Executing) &&
            (matchedEngine->agcOn() != oldAgcOn || matchedEngine->avcOn() != oldAvcOn ||
             matchedEngine->debugMode() != oldDebug)) {
            QString dbErr;
            if (ensureDbOpen(nowMonoMs, &dbErr)) {
                if (!Store::updateObjectFlags(
                        activeDb(), matchedEngine->package().objectId, matchedEngine->agcOn(),
                        matchedEngine->avcOn(), matchedEngine->debugMode(), &dbErr)) {
                    recordDbError(dbErr, nowMonoMs);
                }
            }
        }
    }
}

void Runtime::buildTickInput(const Engine& engine, int effectiveRole, quint32 roleEpoch,
                                 qint64 frontBeatUtcMs, qint64 nowUtcMs, qint64 nowMonoMs,
                                 TickInput* out) const
{
    const ObjectPackage& pkg = engine.package();
    *out = TickInput();
    out->nowUtcMs = nowUtcMs;
    out->nowMonoMs = nowMonoMs;
    out->effectiveRole = effectiveRole;
    out->roleEpoch = roleEpoch;
    out->frontDataBeatUtcMs = frontBeatUtcMs;
    out->requireFrontBeat = m_config.requireFrontBeat;

    std::vector<std::int64_t> ycIds;
    QHash<qint64, int> ycMap;
    collectUniqueId(pkg.gridPYcId, &ycIds, &ycMap);
    collectUniqueId(pkg.gridQYcId, &ycIds, &ycMap);
    collectUniqueId(pkg.gridVYcId, &ycIds, &ycMap);
    collectUniqueId(pkg.gridFreqYcId, &ycIds, &ycMap);

    const bool standby = !isMasterRole(effectiveRole);
    const VirtualPointMap& vp = pkg.virtualPoints;
    if (standby) {
        collectUniqueId(vp.activePTargetYcId, &ycIds, &ycMap);
        collectUniqueId(vp.activeQTargetYcId, &ycIds, &ycMap);
        collectUniqueId(vp.agcIntegralYcId, &ycIds, &ycMap);
        collectUniqueId(vp.avcIntegralYcId, &ycIds, &ycMap);
        collectUniqueId(vp.agcRampedYcId, &ycIds, &ycMap);
        collectUniqueId(vp.packageCrcYcId, &ycIds, &ycMap);
    }

    std::vector<std::int64_t> yxIds;
    QHash<qint64, int> yxMap;
    collectUniqueId(pkg.gridBreakerYxId, &yxIds, &yxMap);
    collectUniqueId(pkg.emergencyStopYxId, &yxIds, &yxMap);
    collectUniqueId(pkg.bayWfLockYxId, &yxIds, &yxMap);
    collectUniqueId(pkg.pfr.externalActiveYxId, &yxIds, &yxMap);

    for (int i = 0; i < pkg.units.size(); ++i) {
        const UnitConfig& u = pkg.units.at(i);
        collectUniqueId(u.pMeasYcId, &ycIds, &ycMap);
        collectUniqueId(u.qMeasYcId, &ycIds, &ycMap);
        collectUniqueId(u.onlineYxId, &yxIds, &yxMap);
        collectUniqueId(u.commFaultYxId, &yxIds, &yxMap);
        collectUniqueId(u.localLockYxId, &yxIds, &yxMap);
    }

    std::vector<rtdb::AnalogRawValue> ycVals;
    std::vector<bool> ycFound;
    if (!ycIds.empty()) {
        m_rtdb->readYcRawBatch(ycIds, &ycVals, &ycFound);
    }
    std::vector<rtdb::DigitalValue> yxVals;
    std::vector<bool> yxFound;
    if (!yxIds.empty()) {
        m_rtdb->readYxBatch(yxIds, &yxVals, &yxFound);
    }

    out->gridP = lookupAnalog(pkg.gridPYcId, ycMap, ycVals, ycFound);
    out->gridQ = lookupAnalog(pkg.gridQYcId, ycMap, ycVals, ycFound);
    out->gridV = lookupAnalog(pkg.gridVYcId, ycMap, ycVals, ycFound);
    out->gridFreq = lookupAnalog(pkg.gridFreqYcId, ycMap, ycVals, ycFound);
    out->gridBreaker = lookupDigital(pkg.gridBreakerYxId, yxMap, yxVals, yxFound, m_rtdb);
    out->emergencyStop = lookupDigital(pkg.emergencyStopYxId, yxMap, yxVals, yxFound, m_rtdb);
    out->bayWfLock = lookupDigital(pkg.bayWfLockYxId, yxMap, yxVals, yxFound, m_rtdb);
    out->externalPfrActive =
        lookupDigital(pkg.pfr.externalActiveYxId, yxMap, yxVals, yxFound, m_rtdb);

    if (standby) {
        const AnalogSample pTgt = lookupAnalog(vp.activePTargetYcId, ycMap, ycVals, ycFound);
        const AnalogSample qTgt = lookupAnalog(vp.activeQTargetYcId, ycMap, ycVals, ycFound);
        const AnalogSample agcI = lookupAnalog(vp.agcIntegralYcId, ycMap, ycVals, ycFound);
        const AnalogSample avcI = lookupAnalog(vp.avcIntegralYcId, ycMap, ycVals, ycFound);
        const AnalogSample ramp = lookupAnalog(vp.agcRampedYcId, ycMap, ycVals, ycFound);
        const AnalogSample crc = lookupAnalog(vp.packageCrcYcId, ycMap, ycVals, ycFound);

        const bool pTgtOk = Engine::isAnalogHealthy(pTgt, nowMonoMs, pkg.sampleMaxAgeMs);
        const bool qTgtOk = Engine::isAnalogHealthy(qTgt, nowMonoMs, pkg.sampleMaxAgeMs);
        const bool agcIOk = Engine::isAnalogHealthy(agcI, nowMonoMs, pkg.sampleMaxAgeMs);
        const bool avcIOk = Engine::isAnalogHealthy(avcI, nowMonoMs, pkg.sampleMaxAgeMs);
        const bool rampOk = Engine::isAnalogHealthy(ramp, nowMonoMs, pkg.sampleMaxAgeMs);
        const bool crcOk = Engine::isAnalogHealthy(crc, nowMonoMs, pkg.sampleMaxAgeMs);
        const quint32 parsedCrc = crcOk ? doubleToCrc32(crc.value) : 0u;
        const bool hasValidCrc = crcOk && (parsedCrc != 0u);

        if (pTgtOk || qTgtOk || agcIOk || avcIOk || rampOk || hasValidCrc) {
            out->hasPeerMirror = true;
            out->hasPeerActivePTarget = pTgtOk;
            out->peerActivePTarget = pTgtOk ? pTgt.value : engine.activePTargetMw();
            out->hasPeerActiveAvcTarget = qTgtOk;
            out->peerActiveAvcTarget = qTgtOk ? qTgt.value : engine.activeAvcTarget();
            out->hasPeerAgcIntegral = agcIOk;
            out->peerAgcIntegral = agcIOk ? agcI.value : engine.agcIntegralMw();
            out->hasPeerAvcIntegral = avcIOk;
            out->peerAvcIntegral = avcIOk ? avcI.value : engine.avcIntegralMvar();
            out->hasPeerAgcRamped = rampOk;
            out->peerAgcRamped = rampOk ? ramp.value : out->peerActivePTarget;
            out->hasPeerPackageCrc = hasValidCrc;
            out->peerPackageCrc = parsedCrc;
        }
    }

    out->units.resize(pkg.units.size());
    for (int i = 0; i < pkg.units.size(); ++i) {
        const UnitConfig& uc = pkg.units.at(i);
        UnitRuntimeInput& ui = out->units[i];
        ui.pMeas = lookupAnalog(uc.pMeasYcId, ycMap, ycVals, ycFound);
        ui.qMeas = lookupAnalog(uc.qMeasYcId, ycMap, ycVals, ycFound);
        ui.online = lookupDigital(uc.onlineYxId, yxMap, yxVals, yxFound, m_rtdb);
        ui.commFault = lookupDigital(uc.commFaultYxId, yxMap, yxVals, yxFound, m_rtdb);
        ui.localLock = lookupDigital(uc.localLockYxId, yxMap, yxVals, yxFound, m_rtdb);
        qint64 effBayId = uc.bayId;
        qint64 effSiteId = uc.siteId;
        if (effBayId <= 0 && uc.equipId > 0) {
            effBayId = m_signBlocks.equipToBay.value(uc.equipId, 0);
        }
        if (effSiteId <= 0 && effBayId > 0) {
            effSiteId = m_signBlocks.bayToSite.value(effBayId, 0);
        }
        if (effSiteId <= 0 && pkg.siteId > 0) {
            effSiteId = pkg.siteId;
        }
        ui.signBlocked = m_signBlocks.isBlocked(uc.equipId, effBayId, effSiteId);

        if (uc.pSetTargetId > 0) {
            rtdb::AutoSetpointRequest req = rtdb::AutoSetpointRequest::empty();
            rtdb::AutoSetpointResponse resp = rtdb::AutoSetpointResponse::empty();
            if (m_rtdb->readAutoSetpoint(uc.pSetTargetKind, uc.pSetTargetId, &req, &resp)) {
                if (resp.state == rtdb::AutoHeldByManual) {
                    ui.manualHeld = true;
                }
                if (resp.state == rtdb::AutoDone || resp.state == rtdb::AutoSent) {
                    ui.hasLastSentP = true;
                    ui.lastSentP = resp.lastSentValue;
                }
            }
        }
        if (uc.qSetTargetId > 0) {
            rtdb::AutoSetpointRequest req = rtdb::AutoSetpointRequest::empty();
            rtdb::AutoSetpointResponse resp = rtdb::AutoSetpointResponse::empty();
            if (m_rtdb->readAutoSetpoint(uc.qSetTargetKind, uc.qSetTargetId, &req, &resp)) {
                if (resp.state == rtdb::AutoHeldByManual) {
                    ui.manualHeld = true;
                }
                if (resp.state == rtdb::AutoDone || resp.state == rtdb::AutoSent) {
                    ui.hasLastSentQ = true;
                    ui.lastSentQ = resp.lastSentValue;
                }
            }
        }
    }
}

void Runtime::flushVqcLogs(const QVector<VqcLogEntry>& logs, qint64 nowMonoMs)
{
    for (int i = 0; i < logs.size(); ++i) {
        if (m_pendingLogs.size() >= kMaxPendingLogs) {
            m_pendingLogs.removeFirst();
        }
        m_pendingLogs.append(logs.at(i));
    }
    if (m_pendingLogs.isEmpty()) {
        return;
    }
    QString err;
    if (!ensureDbOpen(nowMonoMs, &err)) {
        return;
    }
    if (!Store::appendVqcLogs(activeDb(), m_pendingLogs, &err)) {
        recordDbError(err, nowMonoMs);
        return;
    }
    m_stats.logsWritten += static_cast<quint64>(m_pendingLogs.size());
    m_pendingLogs.clear();
}

bool Runtime::flushRuntimeSnapshots(qint64 nowUtcMs, QString* error)
{
    if (!m_started || m_engines.empty()) {
        return true;
    }
    const qint64 nowMonoMs = rtdb::RtdbMng::monotonicNowMs();
    QString err;
    if (!ensureDbOpen(nowMonoMs, &err)) {
        if (error != nullptr) {
            *error = err;
        }
        return false;
    }
    bool allOk = true;
    for (std::size_t i = 0; i < m_engines.size(); ++i) {
        const RuntimeSnapshot snap = m_engines[i]->runtimeSnapshot(nowUtcMs);
        if (!Store::saveRuntimeSnapshot(activeDb(), snap.objectId, snap, &err)) {
            recordDbError(err, nowMonoMs);
            if (error != nullptr) {
                *error = err;
            }
            allOk = false;
            break;
        }
        m_stats.snapshotsSaved += 1;
    }
    return allOk;
}

bool Runtime::tick(qint64 nowUtcMs, qint64 nowMonoMs)
{
    if (!m_started || m_rtdb == nullptr || !m_rtdb->isOpen()) {
        return false;
    }
    m_stats.ticks += 1;

    // 1. 挂牌门铃检查：arp_scada 改写 HISSIGNDATA 立即递增 signGeneration，单拍内重装挂牌闭锁集。
    const quint32 signGen = m_rtdb->signGeneration();
    if (signGen != m_lastSignGen) {
        if (reloadSigns(nowMonoMs)) {
            m_lastSignGen = signGen;
        }
    }

    // 2. 配置版本按表过滤检查（生产环境经后台连接异步预装，不因无关表改动阻塞 50ms 快环）。
    handleConfigWatch(nowUtcMs, nowMonoMs);

    // 3. 判定有效运行角色（双机冗余模式下非有效主机一律 fail-safe 降为备机跟踪）。
    int effectiveRole = m_rtdb->effectiveNodeRole(nowMonoMs);
    if (m_config.redundant && effectiveRole != rtdb::NodeRoleMaster) {
        effectiveRole = rtdb::NodeRoleStandby;
    }
    const quint32 roleEpoch = m_rtdb->roleEpoch();
    const qint64 frontBeatUtcMs = m_rtdb->dataBeatMs();

    QVector<VqcLogEntry> tickLogs;

    // 4. 消费虚装置下行队列并即时回执 ACTCON+ / ACTCON-。
    drainVirtualCommands(effectiveRole, nowUtcMs, nowMonoMs, &tickLogs);

    // 5. 推进调节对象：AGVCON == 0 时仍刷新虚装置状态遥测/遥信（避免 agcOnYx/avcOnYx 冻结为 1），
    //    但严格禁止产生任何物理自动遥调指令；且仅在邮箱逐槽写入确认成功后才更新 m_lastCmdP/Q。
    if (!m_engines.empty()) {
        std::vector<rtdb::AutoSetpointRequest> allSetpoints;
        std::vector<rtdb::AnalogValue> virtualYcs;
        std::vector<rtdb::DigitalValue> virtualYxs;

        for (std::size_t i = 0; i < m_engines.size(); ++i) {
            TickInput in;
            buildTickInput(*m_engines[i], effectiveRole, roleEpoch, frontBeatUtcMs, nowUtcMs,
                           nowMonoMs, &in);
            const TickOutput out = m_engines[i]->step(in);

            if (m_systemAgvcOn) {
                for (int k = 0; k < out.setpoints.size(); ++k) {
                    allSetpoints.push_back(out.setpoints.at(k));
                }
            }
            for (int k = 0; k < out.virtualAnalogs.size(); ++k) {
                rtdb::AnalogValue av = rtdb::AnalogValue::empty();
                av.YCSIGNALID = out.virtualAnalogs.at(k).signalId;
                av.REALVALUE = out.virtualAnalogs.at(k).value;
                av.STATUS = 0;
                av.CURRENTTIMETAG = nowUtcMs;
                virtualYcs.push_back(av);
            }
            for (int k = 0; k < out.virtualDigitals.size(); ++k) {
                rtdb::DigitalValue dv = rtdb::DigitalValue::empty();
                dv.YXSIGNALID = out.virtualDigitals.at(k).signalId;
                dv.REALVALUE = static_cast<double>(out.virtualDigitals.at(k).value);
                dv.STATUS = 0;
                dv.CURRENTTIMETAG = nowUtcMs;
                virtualYxs.push_back(dv);
            }
            if (m_systemAgvcOn) {
                for (int k = 0; k < out.logs.size(); ++k) {
                    tickLogs.append(out.logs.at(k));
                }
            }
        }

        if (m_systemAgvcOn && !allSetpoints.empty()) {
            std::vector<rtdb::WriteStatus> statuses;
            const int written = m_rtdb->writeAutoSetpoints(&allSetpoints, &statuses);
            if (written > 0) {
                m_stats.setpointsWritten += static_cast<quint64>(written);
            }
            for (std::size_t idx = 0; idx < allSetpoints.size() && idx < statuses.size(); ++idx) {
                if (statuses[idx] == rtdb::kOk) {
                    const rtdb::AutoSetpointRequest& req = allSetpoints[idx];
                    for (std::size_t eIdx = 0; eIdx < m_engines.size(); ++eIdx) {
                        if (m_engines[eIdx]->package().objectId == req.objectId) {
                            m_engines[eIdx]->confirmSetpointDispatched(
                                req.targetKind, req.targetId, req.value);
                            break;
                        }
                    }
                }
            }
        }
        if (!virtualYcs.empty()) {
            m_rtdb->updateYcImages(virtualYcs);
        }
        if (!virtualYxs.empty()) {
            m_rtdb->updateYxImages(virtualYxs);
        }
    }

    // 6. 写控制引擎心跳，供人机与监控监视控制进程存活。
    m_rtdb->beatControl(nowUtcMs);

    // 7. 仅主机落库 HTVQCLOG 与周期性冷启动运行态快照（FILECONF FILETYPE=22）。
    if (isMasterRole(effectiveRole)) {
        if (!tickLogs.isEmpty() || !m_pendingLogs.isEmpty()) {
            flushVqcLogs(tickLogs, nowMonoMs);
        }
        if (m_systemAgvcOn && !m_engines.empty() && m_config.snapshotSavePeriodMs > 0 &&
            (nowMonoMs - m_lastSnapshotSaveMonoMs) >= m_config.snapshotSavePeriodMs) {
            if (flushRuntimeSnapshots(nowUtcMs, nullptr)) {
                m_lastSnapshotSaveMonoMs = nowMonoMs;
            }
        }
    }

    return true;
}

int Runtime::recommendedTickMs(int defaultTickMs) const
{
    int period = std::max(20, defaultTickMs);
    for (std::size_t i = 0; i < m_engines.size(); ++i) {
        const PfrConfig& pfr = m_engines[i]->package().pfr;
        if (pfr.mode == PfrMode::Software) {
            period = std::min(period, std::max(20, pfr.softwarePeriodMs));
        }
    }
    return period;
}

const Engine* Runtime::findEngine(qint64 objectId) const
{
    for (std::size_t i = 0; i < m_engines.size(); ++i) {
        if (m_engines[i]->package().objectId == objectId) {
            return m_engines[i].get();
        }
    }
    return nullptr;
}

}  // namespace agvc
}  // namespace arp
