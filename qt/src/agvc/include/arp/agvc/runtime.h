#ifndef ARP_AGVC_RUNTIME_H
#define ARP_AGVC_RUNTIME_H

#include "arp/agvc/engine.h"
#include "arp/agvc/store.h"
#include "arp/db/database.h"
#include "arp/operate/config_watch.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QtCore/QHash>
#include <QtCore/QString>
#include <QtCore/QVector>
#include <QtGlobal>

#include <memory>
#include <vector>

namespace arp {
namespace agvc {

struct RuntimeConfig {
    QString instanceName;
    QString dbConfigPath;
    bool redundant;
    bool requireFrontBeat;
    int snapshotSavePeriodMs;
    int dbRetryPeriodMs;

    // 仅用于进程内单元测试或仿真注入；生产服务插件（arp_mod_agvc）留空即可。
    rtdb::RtdbMng* externalRtdb;
    db::Database* externalDb;

    RuntimeConfig()
        : instanceName()
        , dbConfigPath()
        , redundant(false)
        , requireFrontBeat(true)
        , snapshotSavePeriodMs(60000)
        , dbRetryPeriodMs(2000)
        , externalRtdb(nullptr)
        , externalDb(nullptr)
    {
    }
};

struct RuntimeStats {
    quint64 ticks;
    quint64 setpointsWritten;
    quint64 virtualCommandsHandled;
    quint64 virtualCommandsAccepted;
    quint64 virtualCommandsRejected;
    quint64 configReloads;
    quint64 signReloads;
    quint64 logsWritten;
    quint64 snapshotsSaved;
    quint64 dbErrors;
    QString lastError;

    RuntimeStats()
        : ticks(0)
        , setpointsWritten(0)
        , virtualCommandsHandled(0)
        , virtualCommandsAccepted(0)
        , virtualCommandsRejected(0)
        , configReloads(0)
        , signReloads(0)
        , logsWritten(0)
        , snapshotsSaved(0)
        , dbErrors(0)
        , lastError()
    {
    }
};

// AGVC/EMS 运行时协调器（arp_agvc_io）：
//   - 管理配置库连接、实时库附着、挂牌门铃（signGeneration）与配置热重载（configStamp）；
//   - 消费虚装置下行队列（kQueueVirtualDown）并回写 ControlResultSourceFront 真实裁决；
//   - 批量读取无死区原始遥测（readYcRawBatch）、遥信、自动遥调响应与备机镜像，驱动各调节对象引擎；
//   - 批量下发车道 A 自动遥调邮箱（writeAutoSetpoints）、回写虚装置返送点与控制引擎心跳；
//   - 边沿写 HTVQCLOG（单列递增 HTLOCALID.VQCID），定时保存冷启动快照至 FILECONF(22)。
class Runtime {
public:
    Runtime();
    ~Runtime();

    bool start(const RuntimeConfig& config, QString* error);
    void stop();

    // 单拍推进；返回 false 表示尚未启动或实时库不可用。
    bool tick(qint64 nowUtcMs, qint64 nowMonoMs);

    // 根据已加载对象的一调模式推荐周期（常规 200ms，存在软件 PFR 快环对象时自动降至 <=50ms）。
    int recommendedTickMs(int defaultTickMs = 200) const;

    bool systemAgvcOn() const { return m_systemAgvcOn; }
    int objectCount() const { return static_cast<int>(m_engines.size()); }
    const Engine* findEngine(qint64 objectId) const;
    const RuntimeStats& stats() const { return m_stats; }
    const ActiveSignBlocks& signBlocks() const { return m_signBlocks; }

    // 主动触发冷启动快照保存（正常停机收尾或测试调用）。
    bool flushRuntimeSnapshots(qint64 nowUtcMs, QString* error = nullptr);

private:
    struct AsyncReloadState;

    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;

    db::Database* activeDb();
    bool ensureDbOpen(qint64 nowMonoMs, QString* error);
    bool reloadFromDatabase(qint64 nowUtcMs, bool initial, QString* error);
    void applyLoadedState(bool sysOn, const QVector<LoadedObject>& loaded,
                          const ActiveSignBlocks& signs, qint64 nowUtcMs, bool initial);
    void handleConfigWatch(qint64 nowUtcMs, qint64 nowMonoMs);
    void joinAsyncReload();
    bool reloadSigns(qint64 nowMonoMs);
    void drainVirtualCommands(int effectiveRole, qint64 nowUtcMs, qint64 nowMonoMs,
                              QVector<VqcLogEntry>* pendingLogs);
    void buildTickInput(const Engine& engine, int effectiveRole, quint32 roleEpoch,
                        qint64 frontBeatUtcMs, qint64 nowUtcMs, qint64 nowMonoMs,
                        TickInput* out) const;
    void flushVqcLogs(const QVector<VqcLogEntry>& logs, qint64 nowMonoMs);
    void recordDbError(const QString& err, qint64 nowMonoMs);

    RuntimeConfig m_config;
    db::Database m_ownedDb;
    rtdb::RtdbMng* m_rtdb;
    bool m_ownsRtdb;
    bool m_started;

    bool m_systemAgvcOn;
    std::vector<std::unique_ptr<Engine> > m_engines;
    ActiveSignBlocks m_signBlocks;

    operate::ConfigWatch m_configWatch;
    quint32 m_lastSignGen;
    qint64 m_lastSnapshotSaveMonoMs;
    qint64 m_dbRetryAfterMonoMs;
    std::unique_ptr<AsyncReloadState> m_asyncReload;
    QVector<VqcLogEntry> m_pendingLogs;
    RuntimeStats m_stats;
};

}  // namespace agvc
}  // namespace arp

#endif  // ARP_AGVC_RUNTIME_H
