#include "arp/front/front_runtime.h"

#include "dispatch_wf.h"

#include "arp/front/can_port_channel.h"
#include "arp/front/control_dispatcher.h"
#include "arp/front/front_log.h"
#include "arp/front/front_monitor.h"
#include "arp/front/iec103_port_channel.h"
#include "arp/front/iec104_forward_channel.h"
#include "arp/front/iec104_port_channel.h"
#include "arp/front/iec61850_port_channel.h"
#include "arp/front/modbus_tcp_port_channel.h"
#include "arp/front/modbus_rtu_port_channel.h"
#include "arp/front/port_config_diff.h"
#include "arp/front/rtdb_sink.h"
#include "arp/db/database.h"
#include "arp/operate/config_watch.h"
#include "arp/proto_debug/monitor_channel.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/wf/wf_config.h"

#include <QtCore/QDateTime>
#include <QtCore/QHash>
#include <QtCore/QStringList>
#include <QtCore/QThread>
#include <QtCore/QTimer>

namespace arp {
namespace front {

namespace {

// 现场数据心跳的周期。人机按停了超过 realtime::kDataSilentMs（10 秒）判前置停了。
const int kBeatMs = 1000;
// 读取段头主备角色的周期：主备切换后尽快启停采集与调度通道。
const int kRolePollMs = 200;

bool roleShouldActivate(int role)
{
    return role != rtdb::NodeRoleStandby;
}

bool isWfOnlyChange(const QStringList& changedTables, const QStringList& wfTables)
{
    if (changedTables.isEmpty() || wfTables.isEmpty()) {
        return false;
    }
    for (int i = 0; i < changedTables.size(); ++i) {
        if (!wfTables.contains(changedTables.at(i), Qt::CaseInsensitive)) {
            return false;
        }
    }
    return true;
}

// 后台线程预装端口、调度通道及五防配置，完成后回主线程原子切换，避免读库阻塞网络/串口事件循环。
class FrontReloadThread : public QThread {
public:
    FrontReloadThread(const PortConfigSource* source, bool wfOnly, bool hasExistingWf,
                      quint32 generation, qint64 version, const QString& why)
        : m_source(source),
          m_wfOnly(wfOnly),
          m_hasExistingWf(hasExistingWf),
          m_generation(generation),
          m_version(version),
          m_why(why),
          m_ok(false),
          m_wfLoaded(false),
          m_wfOk(false)
    {
    }

    bool wfOnly() const { return m_wfOnly; }
    quint32 generation() const { return m_generation; }
    qint64 version() const { return m_version; }
    const QString& why() const { return m_why; }
    bool ok() const { return m_ok; }
    const QString& error() const { return m_error; }
    const QVector<PortConfig>& ports() const { return m_ports; }
    const QVector<PortConfig>& forwards() const { return m_forwards; }
    bool wfLoaded() const { return m_wfLoaded; }
    bool wfOk() const { return m_wfOk; }
    const wf::WfTables& wfTables() const { return m_wfTables; }
    const QString& wfError() const { return m_wfError; }

protected:
    void run() override
    {
        if (m_source == nullptr) {
            m_error = QStringLiteral("端口配置来源为空");
            m_ok = false;
            return;
        }
        if (m_wfOnly) {
            m_wfLoaded = true;
            m_wfOk = m_source->loadWfTables(&m_wfTables, &m_wfError);
            m_ok = true;
            return;
        }
        m_ok = m_source->loadChannels(&m_ports, &m_forwards, &m_error);
        if (m_ok && (!m_forwards.isEmpty() || m_hasExistingWf)) {
            m_wfLoaded = true;
            m_wfOk = m_source->loadWfTables(&m_wfTables, &m_wfError);
        }
    }

private:
    const PortConfigSource* m_source;
    bool m_wfOnly;
    bool m_hasExistingWf;
    quint32 m_generation;
    qint64 m_version;
    QString m_why;
    bool m_ok;
    QString m_error;
    QVector<PortConfig> m_ports;
    QVector<PortConfig> m_forwards;
    bool m_wfLoaded;
    bool m_wfOk;
    wf::WfTables m_wfTables;
    QString m_wfError;
};

}  // namespace

struct FrontRuntime::AsyncReloadState {
    std::unique_ptr<FrontReloadThread> worker;
    bool hasFailed;
    quint32 failedGeneration;
    int failStreak;
    qint64 retryAtMonoMs;

    AsyncReloadState()
        : worker(),
          hasFailed(false),
          failedGeneration(0),
          failStreak(0),
          retryAtMonoMs(0)
    {
    }

    bool inBackoff(quint32 generation, qint64 nowMonoMs) const
    {
        return hasFailed && failedGeneration == generation && nowMonoMs < retryAtMonoMs;
    }

    void noteFailure(quint32 generation, qint64 nowMonoMs)
    {
        if (hasFailed && failedGeneration == generation) {
            if (failStreak < 5) {
                ++failStreak;
            }
        } else {
            hasFailed = true;
            failedGeneration = generation;
            failStreak = 1;
        }
        qint64 delayMs = static_cast<qint64>(1000) << (failStreak - 1);
        if (delayMs > 30000) {
            delayMs = 30000;
        }
        retryAtMonoMs = nowMonoMs + delayMs;
    }

    void clearFailure()
    {
        hasFailed = false;
        failedGeneration = 0;
        failStreak = 0;
        retryAtMonoMs = 0;
    }
};

FrontRuntime::FrontRuntime(QObject* parent)
    : QObject(parent),
      m_sink(nullptr),
      m_dispatcher(nullptr),
      m_monitor(nullptr),
      m_channels(),
      m_forwards(),
      m_beat(new QTimer(this)),
      m_roleTimer(new QTimer(this)),
      m_nodeRole(rtdb::NodeRoleUnknown),
      m_redundant(false),
      m_active(false),
      m_started(false),
      m_source(nullptr),
      m_reloads(0),
      m_asyncReload(new AsyncReloadState()),
      m_auditLog(),
      m_filterOwnedTargets(false),
      m_watchBundle(false),
      m_bundleGeneration(0)
{
    m_beat->setInterval(kBeatMs);
    connect(m_beat, SIGNAL(timeout()), this, SLOT(onBeat()));
    m_roleTimer->setInterval(kRolePollMs);
    connect(m_roleTimer, SIGNAL(timeout()), this, SLOT(onRoleTick()));
}

FrontRuntime::~FrontRuntime()
{
    stopAsyncReload();
    delete m_sink;
    m_sink = nullptr;
}

void FrontRuntime::setRedundantMode(bool enabled)
{
    m_redundant = enabled;
}

bool FrontRuntime::redundantMode() const
{
    return m_redundant;
}

void FrontRuntime::setAuditLogDir(const QString& directory)
{
    m_auditLog.setDirectory(directory);
}

QString FrontRuntime::auditLogDir() const
{
    return m_auditLog.directory();
}

void FrontRuntime::setFilterOwnedTargets(bool enabled)
{
    m_filterOwnedTargets = enabled;
    if (m_dispatcher != nullptr) {
        m_dispatcher->setFilterOwnedTargets(enabled);
    }
}

bool FrontRuntime::filterOwnedTargets() const
{
    return m_filterOwnedTargets;
}

void FrontRuntime::watchBundleConfiguration()
{
    m_watchBundle = true;
    m_bundleGeneration = rtdb::RtdbMng::instance().configStamp().generation;
}

int FrontRuntime::currentEffectiveRole() const
{
    const rtdb::RtdbMng& db = rtdb::RtdbMng::instance();
    if (m_redundant || db.redundantMode()) {
        return db.effectiveNodeRole() == rtdb::NodeRoleMaster ? rtdb::NodeRoleMaster
                                                              : rtdb::NodeRoleStandby;
    }
    return db.nodeRole();
}

bool FrontRuntime::shouldActivate(int effectiveRole) const
{
    const rtdb::RtdbMng& db = rtdb::RtdbMng::instance();
    if (m_redundant || db.redundantMode()) {
        return effectiveRole == rtdb::NodeRoleMaster;
    }
    return roleShouldActivate(effectiveRole);
}

bool FrontRuntime::start(const QString& instanceName, const PortConfigSource& source,
                         QString* error)
{
    if (m_started) {
        return true;
    }
    if (!rtdb::RtdbMng::validInstanceName(instanceName.toStdString())) {
        *error = QStringLiteral("实时库实例名不合法：%1").arg(instanceName);
        return false;
    }
    rtdb::RtdbMng& db = rtdb::RtdbMng::instance();
    const rtdb::WriteStatus attached = db.attachShared(instanceName.toStdString());
    if (attached != rtdb::kOk) {
        *error = QStringLiteral("附着实时库 %1 失败，状态 %2")
                     .arg(instanceName)
                     .arg(static_cast<int>(attached));
        return false;
    }
    delete m_monitor;
    m_monitor = nullptr;
    delete m_dispatcher;
    m_dispatcher = nullptr;
    delete m_sink;
    m_sink = nullptr;

    m_sink = new RtdbSink(&db);
    m_dispatcher = new ControlDispatcher(&db, this);
    m_dispatcher->setFilterOwnedTargets(m_filterOwnedTargets);
    m_monitor = new FrontMonitor(this);
    const QString monitorChannel = proto_debug::monitorChannelName(instanceName);
    QString monitorError;
    if (m_monitor->listen(monitorChannel, &monitorError)) {
        logInfo(QStringLiteral("报文监视通道 %1").arg(monitorChannel));
    } else {
        logError(QStringLiteral("报文监视通道 %1 打不开，报文监视看不到本进程的报文：%2")
                     .arg(monitorChannel)
                     .arg(monitorError));
    }

    QVector<PortConfig> ports;
    QVector<PortConfig> forwards;
    if (!source.loadChannels(&ports, &forwards, error)) {
        delete m_monitor;
        m_monitor = nullptr;
        delete m_dispatcher;
        m_dispatcher = nullptr;
        delete m_sink;
        m_sink = nullptr;
        db.close();
        return false;
    }
    m_source = &source;
    m_ports = ports;
    m_forwardConfigs = forwards;
    m_nodeRole = currentEffectiveRole();
    m_started = true;
    if (shouldActivate(m_nodeRole)) {
        activateChannels(false);
        rtdb::RtdbMng::instance().beatData(QDateTime::currentMSecsSinceEpoch());
    } else {
        m_active = false;
        logInfo(QStringLiteral("本机当前为备机或角色租约未就绪，前置处于热备待命状态，暂不建立采集与调度连接"));
    }
    m_beat->start();
    m_roleTimer->start();
    return true;
}

void FrontRuntime::onBeat()
{
    pollNodeRole();
    if (m_active) {
        if (m_sink != nullptr) {
            m_sink->flushPendingSoe();
        }
        rtdb::RtdbMng::instance().beatData(QDateTime::currentMSecsSinceEpoch());
    }
    pollConfigurationAsync();
}

void FrontRuntime::onRoleTick()
{
    pollNodeRole();
}

bool FrontRuntime::pollNodeRole()
{
    if (!m_started) {
        return false;
    }
    const int role = currentEffectiveRole();
    if (role < 0) {
        return false;
    }
    const bool wantActive = shouldActivate(role);
    if (role == m_nodeRole && wantActive == m_active) {
        return false;
    }
    const int previousRole = m_nodeRole;
    m_nodeRole = role;
    if (wantActive == m_active) {
        return false;
    }
    if (wantActive) {
        rtdb::RtdbMng& db = rtdb::RtdbMng::instance();
        const qint64 nowWall = QDateTime::currentMSecsSinceEpoch();
        const bool hotImageValid = (previousRole == rtdb::NodeRoleStandby) && db.dataBeatMs() > 0
                                   && !db.dataStale(nowWall);
        logInfo(hotImageValid
                    ? QStringLiteral("节点角色由热备切为主机（%1），保留热备断面启动采集与调度通道").arg(role)
                    : QStringLiteral("节点角色切为激活（%1），启动采集与调度通道").arg(role));
        activateChannels(hotImageValid);
        db.beatData(nowWall);
    } else {
        logInfo(QStringLiteral("节点角色切为备机（或租约过期），停止采集与调度通道并转入待命"));
        deactivateChannels(false);
    }
    return true;
}

void FrontRuntime::activateChannels(bool preserveHotImage)
{
    m_active = true;
    for (int i = 0; i < m_ports.size(); ++i) {
        startChannel(m_ports.at(i), preserveHotImage);
    }
    if (m_dispatcher != nullptr) {
        m_dispatcher->start();
    }
    loadWf(m_forwardConfigs);
    for (int i = 0; i < m_forwardConfigs.size(); ++i) {
        startForward(m_forwardConfigs.at(i));
    }
}

void FrontRuntime::deactivateChannels(bool invalidateOnStop)
{
    m_active = false;
    if (m_dispatcher != nullptr) {
        m_dispatcher->stop();
    }
    while (!m_forwards.isEmpty()) {
        stopForward(m_forwards.last());
    }
    m_retiredWf.clear();
    m_wf.reset();
    while (!m_channels.isEmpty()) {
        stopChannel(m_channels.last(), invalidateOnStop);
    }
}

bool FrontRuntime::startChannel(const PortConfig& config, bool preserveHotImage)
{
    if (config.port.IFOPENED == 0) {
        logInfo(QStringLiteral("端口 %1 未启用（IFOPENED=0），已跳过")
                    .arg(static_cast<qlonglong>(config.port.PORTID)));
        return false;
    }
    PortChannel* channel = nullptr;
    if (config.kind == PortKind::Iec104) {
        channel = new Iec104PortChannel(config, m_sink, this);
    } else if (config.kind == PortKind::ModbusTcp) {
        channel = new ModbusTcpPortChannel(config, m_sink, this);
    } else if (config.kind == PortKind::ModbusRtu) {
        channel = new ModbusRtuPortChannel(config, m_sink, this);
    } else if (config.kind == PortKind::Iec103) {
        channel = new Iec103PortChannel(config, m_sink, this);
    } else if (config.kind == PortKind::Can) {
        channel = new CanPortChannel(config, m_sink, this);
    } else if (config.kind == PortKind::Iec61850) {
        channel = new Iec61850PortChannel(config, m_sink, this);
    } else {
        logInfo(QStringLiteral("端口 %1 的规约暂不支持，已跳过")
                    .arg(static_cast<qlonglong>(config.port.PORTID)));
        return false;
    }
    QString channelError;
    channel->setAuditLog(&m_auditLog);
    m_monitor->watch(channel);
    if (!channel->start(&channelError, preserveHotImage)) {
        logError(channelError);
        delete channel;
        return false;
    }
    m_channels.append(channel);
    m_dispatcher->addChannel(channel);
    return true;
}

// 停下的端口把点置无效并写明原因（PortChannel::stop），不再派遥控；热备降备待命时 invalidateOnStop 为假。
// 重装时在自己的槽里调，通道可能还在发信号的半路，放到事件循环里再删。
void FrontRuntime::stopChannel(PortChannel* channel, bool invalidateOnStop)
{
    m_dispatcher->removeChannel(channel);
    channel->stop(invalidateOnStop);
    m_channels.removeAll(channel);
    channel->deleteLater();
}

// 调度遥控要经五防：五防配置与端口配置同一个来源，读不出时调度遥控一律按五防不可用拒绝。
// 重装时先解绑各转发通道上的五防入口再绑定新实例，立即析构旧实例释放数据库连接与 Lua 虚拟机。
bool FrontRuntime::loadWf(const QVector<PortConfig>& forwards)
{
    if (forwards.isEmpty() && m_wf == nullptr) {
        return true;
    }
    wf::WfTables tables;
    QString wfError;
    const bool ok = m_source->loadWfTables(&tables, &wfError);
    applyWfTables(forwards, tables, ok, wfError);
    return ok;
}

void FrontRuntime::applyWfTables(const QVector<PortConfig>& forwards, const wf::WfTables& tables,
                                 bool ok, const QString& wfError)
{
    if (forwards.isEmpty() && m_forwards.isEmpty()) {
        m_retiredWf.clear();
        m_wf.reset();
        return;
    }
    std::unique_ptr<DispatchWf> wf(new DispatchWf(&rtdb::RtdbMng::instance()));
    if (m_source != nullptr) {
        wf->setDatabaseIni(m_source->databaseIniPath());
    }
    if (ok) {
        wf->load(tables);
        logInfo(wf->summary());
    } else {
        wf->fail(wfError);
        logError(wf->summary());
    }
    for (int i = 0; i < m_forwards.size(); ++i) {
        m_forwards.at(i)->setWf(nullptr, nullptr);
        m_forwards.at(i)->setWf(wf->checker(), wf->view());
    }
    m_retiredWf.clear();
    m_wf = std::move(wf);
}

// 调度转发通道读写的是同一个实时库；起不来的只写日志，不影响采集。
bool FrontRuntime::startForward(const PortConfig& config)
{
    const qlonglong id = static_cast<qlonglong>(config.hostId);
    if (config.kind != PortKind::Iec104) {
        logInfo(QStringLiteral("调度通道 %1 的规约暂不支持，已跳过").arg(id));
        return false;
    }
    const bool sender = config.iec104.isolation == Isolation::Forward;
    if (config.port.net.PARANETPORT < 0) {
        logError(QStringLiteral("调度通道 %1 没有端口号，已跳过").arg(id));
        return false;
    }
    Iec104ForwardChannel* forward =
        new Iec104ForwardChannel(config, &rtdb::RtdbMng::instance(), this);
    if (m_wf != nullptr) {
        forward->setWf(m_wf->checker(), m_wf->view());
    }
    forward->setAuditLog(&m_auditLog);
    m_monitor->watch(forward);
    QString error;
    if (!forward->start(&error)) {
        logError(QStringLiteral("调度通道 %1：%2").arg(id).arg(error));
        delete forward;
        return false;
    }
    m_forwards.append(forward);
    logInfo(QStringLiteral("调度通道 %1 已启动：%2，转发点 %3 个，遥控 %4 个")
                .arg(id)
                .arg(sender ? QStringLiteral("正向隔离上送 %1:%2")
                                  .arg(config.port.net.PARANETADDR)
                                  .arg(config.port.net.PARANETPORT)
                            : QStringLiteral("监听端口 %1").arg(forward->listenPort()))
                .arg(config.points.size())
                .arg(config.controls.size()));
    return true;
}

void FrontRuntime::stopForward(Iec104ForwardChannel* forward)
{
    forward->setWf(nullptr, nullptr);
    forward->stop();
    m_forwards.removeAll(forward);
    forward->deleteLater();
}

bool FrontRuntime::watchConfiguration(const QString& dbIniPath, QString* error)
{
    const QStringList tables = m_source == nullptr ? QStringList() : m_source->watchedTables();
    if (tables.isEmpty()) {
        *error = QStringLiteral("端口配置不是从数据库装载的，不跟配置版本重装");
        return false;
    }
    std::unique_ptr<db::Database> database(new db::Database);
    if (!database->loadFromIni(dbIniPath, error) || !database->open(error)) {
        return false;
    }
    m_watchDb = std::move(database);
    m_watch.reset(new operate::ConfigWatch(tables));
    // 先记版本：start 读配置到现在之间库又改了的话，段头之后还会变，下一轮会发现。
    const rtdb::ConfigStamp stamp = rtdb::RtdbMng::instance().configStamp();
    qint64 version = 0;
    QString versionError;
    if (!operate::readConfigVersion(m_watchDb.get(), &version, &versionError)) {
        version = stamp.generation != 0 ? stamp.version : -1;
    }
    m_watch->markLoaded(stamp.generation, version);
    return true;
}

bool FrontRuntime::pollConfiguration()
{
    if (!m_started) {
        return false;
    }
    if (m_watchBundle) {
        const rtdb::ConfigStamp stamp = rtdb::RtdbMng::instance().configStamp();
        if (stamp.generation == m_bundleGeneration) {
            return false;
        }
        QString summary;
        QString error;
        if (!reload(&summary, &error)) {
            logError(QStringLiteral("按新前置配置包重装失败（版本 %1），端口照旧运行：%2")
                         .arg(static_cast<qlonglong>(stamp.version))
                         .arg(error));
            return false;
        }
        m_bundleGeneration = stamp.generation;
        m_asyncReload->clearFailure();
        logInfo(QStringLiteral("按新前置配置包热重载完成（版本 %1）：%2")
                    .arg(static_cast<qlonglong>(stamp.version))
                    .arg(summary));
        return true;
    }
    if (m_watch == nullptr) {
        return false;
    }
    const rtdb::ConfigStamp stamp = rtdb::RtdbMng::instance().configStamp();
    if (!m_watch->changed(stamp.generation)) {
        return false;
    }
    QString why;
    QString error;
    if (!m_watch->needsReload(stamp.generation, stamp.version, m_watchDb.get(), &why, &error)) {
        if (!error.isEmpty()) {
            logError(QStringLiteral("配置版本变了，查不到改了哪些表：%1").arg(error));
        }
        return false;
    }
    // 若本次仅改动了五防/挂牌表（如 HISSIGNDATA），只做轻量五防重载，绝不重读全量 29 张点表卡死前置主循环。
    const QStringList changedTables = m_watch->lastChangedTables();
    const QStringList wfTables = m_source != nullptr ? m_source->wfOnlyTables() : QStringList();
    if (isWfOnlyChange(changedTables, wfTables)) {
        if (m_active && !loadWf(m_forwardConfigs)) {
            logError(QStringLiteral("按新配置重载五防失败（%1），保留原版本号待后续重试").arg(why));
            return false;
        }
        ++m_reloads;
        m_asyncReload->clearFailure();
        m_watch->reloaded(stamp.generation, stamp.version);
        logInfo(QStringLiteral("按新配置仅重载五防（%1），采集与转发通道照常运行").arg(why));
        return true;
    }
    QString summary;
    if (!reload(&summary, &error)) {
        // 正在运行的端口不动，且不推进 ConfigWatch 版本号，以便故障恢复后自动重试。
        logError(QStringLiteral("按新配置重装失败（%1），端口照旧运行：%2").arg(why).arg(error));
        return false;
    }
    m_asyncReload->clearFailure();
    m_watch->reloaded(stamp.generation, stamp.version);
    logInfo(QStringLiteral("按新配置重装（%1）：%2").arg(why).arg(summary));
    return true;
}

bool FrontRuntime::isConfigReloading() const
{
    return m_asyncReload && m_asyncReload->worker != nullptr;
}

void FrontRuntime::stopAsyncReload()
{
    if (m_asyncReload && m_asyncReload->worker != nullptr) {
        disconnect(m_asyncReload->worker.get(), SIGNAL(finished()), this,
                   SLOT(onAsyncReloadFinished()));
        m_asyncReload->worker->wait();
        m_asyncReload->worker.reset();
    }
}

bool FrontRuntime::pollConfigurationAsync()
{
    if (!m_started) {
        return false;
    }
    const rtdb::ConfigStamp stamp = rtdb::RtdbMng::instance().configStamp();
    const qint64 nowMono = static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs());
    if (m_asyncReload->inBackoff(stamp.generation, nowMono)) {
        return false;
    }
    if (m_watchBundle) {
        if (stamp.generation == m_bundleGeneration) {
            return false;
        }
        const bool ok = pollConfiguration();
        if (!ok) {
            m_asyncReload->noteFailure(stamp.generation, nowMono);
        }
        return ok;
    }
    if (m_watch == nullptr || m_source == nullptr) {
        return false;
    }
    if (isConfigReloading()) {
        return false;
    }
    if (!m_watch->changed(stamp.generation)) {
        return false;
    }
    QString why;
    QString error;
    if (!m_watch->needsReload(stamp.generation, stamp.version, m_watchDb.get(), &why, &error)) {
        if (!error.isEmpty()) {
            logError(QStringLiteral("配置版本变了，查不到改了哪些表：%1").arg(error));
        }
        return false;
    }
    const bool wfOnly =
        isWfOnlyChange(m_watch->lastChangedTables(), m_source->wfOnlyTables());
    if (m_source->databaseIniPath().isEmpty()) {
        // 非数据库配置源（测试内存源）：直接同步应用。
        const bool ok = pollConfiguration();
        if (!ok && m_watch->changed(stamp.generation)) {
            m_asyncReload->noteFailure(stamp.generation, nowMono);
        }
        return ok;
    }
    if (wfOnly && !m_active) {
        // 备机待命且仅改五防表：不启后台读库，直接推进版本。
        ++m_reloads;
        m_asyncReload->clearFailure();
        m_watch->reloaded(stamp.generation, stamp.version);
        logInfo(QStringLiteral("备机待命跳过仅五防重载（%1），升主后按最新配置激活").arg(why));
        return true;
    }
    std::unique_ptr<FrontReloadThread> worker(new FrontReloadThread(
        m_source, wfOnly, m_wf != nullptr, stamp.generation, stamp.version, why));
    connect(worker.get(), SIGNAL(finished()), this, SLOT(onAsyncReloadFinished()),
            Qt::QueuedConnection);
    m_asyncReload->worker = std::move(worker);
    m_asyncReload->worker->start();
    return true;
}

void FrontRuntime::onAsyncReloadFinished()
{
    if (!m_asyncReload || m_asyncReload->worker == nullptr) {
        return;
    }
    std::unique_ptr<FrontReloadThread> worker = std::move(m_asyncReload->worker);
    worker->wait();
    if (!m_started || m_watch == nullptr) {
        return;
    }
    const qint64 nowMono = static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs());
    if (!worker->ok()) {
        logError(QStringLiteral("后台按新配置重装失败（%1），端口照旧运行并退避重试：%2")
                     .arg(worker->why())
                     .arg(worker->error()));
        m_asyncReload->noteFailure(worker->generation(), nowMono);
    } else if (worker->wfOnly()) {
        if (m_active && worker->wfLoaded()) {
            applyWfTables(m_forwardConfigs, worker->wfTables(), worker->wfOk(), worker->wfError());
        }
        if (m_active && !worker->wfOk()) {
            logError(QStringLiteral("后台重载五防失败（%1），五防置不可用并退避重试：%2")
                         .arg(worker->why())
                         .arg(worker->wfError()));
            m_asyncReload->noteFailure(worker->generation(), nowMono);
        } else {
            ++m_reloads;
            m_asyncReload->clearFailure();
            m_watch->reloaded(worker->generation(), worker->version());
            logInfo(QStringLiteral("后台按新配置仅重载五防（%1），采集与转发通道照常运行")
                        .arg(worker->why()));
        }
    } else {
        if (!m_active) {
            m_ports = worker->ports();
            m_forwardConfigs = worker->forwards();
            ++m_reloads;
            m_asyncReload->clearFailure();
            m_watch->reloaded(worker->generation(), worker->version());
            logInfo(QStringLiteral("备机待命后台缓存最新配置（%1，采集端口 %2，调度通道 %3）")
                        .arg(worker->why())
                        .arg(m_ports.size())
                        .arg(m_forwardConfigs.size()));
        } else {
            const QString portText = reloadPorts(worker->ports());
            bool wfHealthy = true;
            if (worker->wfLoaded()) {
                applyWfTables(worker->forwards(), worker->wfTables(), worker->wfOk(),
                              worker->wfError());
                wfHealthy = worker->wfOk() || worker->forwards().isEmpty();
            } else {
                wfHealthy = loadWf(worker->forwards()) || worker->forwards().isEmpty();
            }
            const QString forwardText = reloadForwards(worker->forwards());
            const QString summary =
                forwardText.isEmpty() ? portText : portText + QStringLiteral("；") + forwardText;
            if (wfHealthy) {
                ++m_reloads;
                m_asyncReload->clearFailure();
                m_watch->reloaded(worker->generation(), worker->version());
                logInfo(QStringLiteral("后台按新配置重装完成（%1）：%2")
                            .arg(worker->why())
                            .arg(summary));
            } else {
                logError(QStringLiteral("后台已按新配置重装端口（%1：%2），但五防表读取失败，将退避重试")
                             .arg(worker->why())
                             .arg(summary));
                m_asyncReload->noteFailure(worker->generation(), nowMono);
            }
        }
    }
    // 后台装载期间若有更新的配置版本到达，立即合并启动下一轮后台重装。
    const rtdb::ConfigStamp latest = rtdb::RtdbMng::instance().configStamp();
    if (m_watch->changed(latest.generation) && !m_asyncReload->inBackoff(latest.generation, nowMono)) {
        pollConfigurationAsync();
    }
}

bool FrontRuntime::reload(QString* summary, QString* error)
{
    if (!m_started || m_source == nullptr) {
        *error = QStringLiteral("前置还没有启动");
        return false;
    }
    QVector<PortConfig> ports;
    QVector<PortConfig> forwards;
    if (!m_source->loadChannels(&ports, &forwards, error)) {
        return false;
    }
    if (!m_active) {
        m_ports = ports;
        m_forwardConfigs = forwards;
        *summary = QStringLiteral("备机待命，已缓存最新配置（采集端口 %1，调度通道 %2）")
                       .arg(ports.size())
                       .arg(forwards.size());
        ++m_reloads;
        return true;
    }
    const QString portText = reloadPorts(ports);
    loadWf(forwards);
    const QString forwardText = reloadForwards(forwards);
    *summary = forwardText.isEmpty() ? portText : portText + QStringLiteral("；") + forwardText;
    ++m_reloads;
    return true;
}

namespace {

QString planText(const PortReloadPlan& plan)
{
    return QStringLiteral("停 %1，重建 %2，新起 %3，照常 %4")
        .arg(plan.removed.size())
        .arg(plan.changed.size())
        .arg(plan.added.size())
        .arg(plan.unchanged.size());
}

QHash<qint64, const PortConfig*> configByKey(const QVector<PortConfig>& configs)
{
    QHash<qint64, const PortConfig*> byKey;
    for (int i = 0; i < configs.size(); ++i) {
        byKey.insert(portKeyOf(configs.at(i)), &configs.at(i));
    }
    return byKey;
}

}  // namespace

QString FrontRuntime::reloadPorts(const QVector<PortConfig>& ports)
{
    const PortReloadPlan plan = planPortReload(m_ports, ports);
    const QVector<qint64> gone = plan.removed + plan.changed;
    for (int i = 0; i < gone.size(); ++i) {
        PortChannel* running = channel(gone.at(i));
        if (running != nullptr) {
            stopChannel(running);
        }
    }
    const QHash<qint64, const PortConfig*> next = configByKey(ports);
    const QVector<qint64> fresh = plan.changed + plan.added;
    for (int i = 0; i < fresh.size(); ++i) {
        startChannel(*next.value(fresh.at(i)));
    }
    // 起不来过的已启用端口配置没改时再试一次。
    for (int i = 0; i < plan.unchanged.size(); ++i) {
        const PortConfig* cfg = next.value(plan.unchanged.at(i));
        if (channel(plan.unchanged.at(i)) == nullptr && cfg != nullptr && cfg->port.IFOPENED != 0) {
            startChannel(*cfg);
        }
    }
    m_ports = ports;
    return QStringLiteral("采集端口 ") + planText(plan);
}

QString FrontRuntime::reloadForwards(const QVector<PortConfig>& forwards)
{
    const PortReloadPlan plan = planPortReload(m_forwardConfigs, forwards);
    m_forwardConfigs = forwards;
    if (forwards.isEmpty() && plan.removed.isEmpty()) {
        return QString();
    }
    const QVector<qint64> gone = plan.removed + plan.changed;
    for (int i = 0; i < gone.size(); ++i) {
        for (int k = m_forwards.size() - 1; k >= 0; --k) {
            if (m_forwards.at(k)->config().hostId == gone.at(i)) {
                stopForward(m_forwards.at(k));
            }
        }
    }
    const QHash<qint64, const PortConfig*> next = configByKey(forwards);
    const QVector<qint64> fresh = plan.changed + plan.added;
    for (int i = 0; i < fresh.size(); ++i) {
        startForward(*next.value(fresh.at(i)));
    }
    return QStringLiteral("调度通道 ") + planText(plan);
}

void FrontRuntime::stop()
{
    // 先停心跳、角色轮询和后台重装线程：各端口停下时把点置无效，人机随后也看到心跳停了。
    m_roleTimer->stop();
    m_beat->stop();
    stopAsyncReload();
    m_started = false;
    m_active = false;
    if (m_dispatcher != nullptr) {
        m_dispatcher->stop();
    }
    for (int i = 0; i < m_forwards.size(); ++i) {
        m_forwards.at(i)->setWf(nullptr, nullptr);
        m_forwards.at(i)->stop();
    }
    m_retiredWf.clear();
    m_wf.reset();
    for (int i = 0; i < m_channels.size(); ++i) {
        m_channels.at(i)->stop();
    }
}

int FrontRuntime::channelCount() const
{
    return m_channels.size();
}

PortChannel* FrontRuntime::channel(qint64 portId) const
{
    for (int i = 0; i < m_channels.size(); ++i) {
        if (m_channels.at(i)->config().port.PORTID == portId) {
            return m_channels.at(i);
        }
    }
    return nullptr;
}

int FrontRuntime::configReloads() const
{
    return m_reloads;
}

const QVector<Iec104ForwardChannel*>& FrontRuntime::forwardChannels() const
{
    return m_forwards;
}

bool FrontRuntime::isActive() const
{
    return m_active;
}

}  // namespace front
}  // namespace arp
