#ifndef ARP_SEQCTRL_SEQ_RUNTIME_H
#define ARP_SEQCTRL_SEQ_RUNTIME_H

#include "arp/db/database.h"
#include "arp/operate/config_watch.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/seqctrl/seq_engine.h"
#include "arp/wf/wf_config.h"

#include <QtCore/QByteArray>
#include <QtCore/QHash>
#include <QtCore/QJsonObject>
#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QVector>
#include <QtGlobal>

#include <memory>
#include <vector>

class QLocalServer;
class QLocalSocket;

namespace arp {

namespace wf {
class Gate;
class IntegratedChecker;
class LuaRuleEvaluator;
class RtdbStateView;
}  // namespace wf

namespace seqctrl {

struct SeqRuntimeConfig {
    QString instanceName;
    QString dbConfigPath;
    QString controlSocketName;  // 为空时缺省 arp3000.<instance>.seqctrl
    bool enableLocalServer;
    bool redundant;
    qint64 controlTimeoutMs;
    int dbRetryPeriodMs;

    // 仅用于进程内单元测试或仿真注入；生产服务插件（arp_mod_seqctrl）留空即可。
    rtdb::RtdbMng *externalRtdb;
    db::Database *externalDb;

    SeqRuntimeConfig()
        : instanceName(),
          dbConfigPath(),
          controlSocketName(),
          enableLocalServer(true),
          redundant(false),
          controlTimeoutMs(30000),
          dbRetryPeriodMs(2000),
          externalRtdb(nullptr),
          externalDb(nullptr) {}
};

struct SeqRuntimeStats {
    quint64 ticks;
    quint64 commandsDispatched;
    quint64 controlResultsHandled;
    quint64 controlResultsLost;
    quint64 virtualCommandsHandled;
    quint64 virtualCommandsAccepted;
    quint64 virtualCommandsRejected;
    quint64 rpcRequestsHandled;
    quint64 configReloads;
    quint64 signReloads;
    quint64 auditLogsWritten;
    quint64 sgLogsWritten;
    quint64 dbErrors;
    QString lastError;

    SeqRuntimeStats()
        : ticks(0),
          commandsDispatched(0),
          controlResultsHandled(0),
          controlResultsLost(0),
          virtualCommandsHandled(0),
          virtualCommandsAccepted(0),
          virtualCommandsRejected(0),
          rpcRequestsHandled(0),
          configReloads(0),
          signReloads(0),
          auditLogsWritten(0),
          sgLogsWritten(0),
          dbErrors(0),
          lastError() {}
};

// 顺控与 IEC 61850 定值区运行时协调器（arp_seqctrl_io）：
//   - 管理配置库连接、实时库附着、挂牌门铃（signGeneration）与配置热重载（执行中延迟）；
//   - 装载一体化五防（WfConfigLoader + LuaRuleEvaluator + IntegratedChecker + Gate）；
//   - 通过 arp_scada 通道（writeCommand + readControlResultSince）执行步骤与 SGCB 定值区切换；
//   - 按目标集合隔离消费虚装置下行命令，与 arp_mod_agvc 无冲突共存；
//   - 暴露本机 QLocalServer JSON 监视与运行控制接口，双机降备立即中止在途顺控。
class SeqRuntime : public QObject {
    Q_OBJECT

public:
    explicit SeqRuntime(QObject *parent = nullptr);
    ~SeqRuntime() override;

    static QString defaultSocketName(const QString &instanceName);

    // 通过本机套接字向运行中的 arp_mod_seqctrl 发送单条 JSON 命令并同步等待应答。
    static bool sendLocalCommand(const QString &socketName, const QJsonObject &request,
                                 QJsonObject *response, QString *error, int timeoutMs = 5000);

    bool start(const SeqRuntimeConfig &config, QString *error);
    void stop();

    // 单拍驱动状态机、结果消费、虚装置命令消费与日志落盘。
    bool tick(qint64 nowUtcMs, qint64 nowMonoMs);

    // 处理本机 JSON 命令（status/list/rehearse/start/start_state/switch_sg/
    // proceed/confirm/pause/resume/abort）。
    QJsonObject handleLocalJson(const QJsonObject &request, qint64 nowUtcMs, qint64 nowMonoMs);

    QString controlSocketName() const { return m_activeSocketName; }
    int groupCount() const { return m_engine.catalog().groups.size(); }
    int ticketCount() const { return m_engine.catalog().tickets.size(); }
    const SeqRuntimeStats &stats() const { return m_stats; }

private slots:
    void onNewLocalConnection();
    void onClientReadyRead();
    void onClientDisconnected();

private:
    SeqRuntime(const SeqRuntime &) = delete;
    SeqRuntime &operator=(const SeqRuntime &) = delete;

    db::Database *activeDb();
    bool ensureDbOpen(qint64 nowMonoMs, QString *error);
    bool reloadFromDatabase(bool initial, QString *error);
    bool reloadSigns(qint64 nowMonoMs);
    int currentEffectiveRole(qint64 nowMonoMs) const;
    SeqCallbacks makeCallbacks();
    void drainControlResults(qint64 nowUtcMs, qint64 nowMonoMs);
    void collectOwnedVirtualTargets(std::vector<rtdb::ControlTargetKey> *out) const;
    bool handleVirtualControlCmd(const rtdb::CommandValue &cmd, qint64 nowUtcMs, qint64 nowMonoMs,
                                 calc::PointSource *livePoints, const SeqCallbacks &cb,
                                 QString *reason);
    bool handleVirtualStateCmd(const rtdb::CommandValue &cmd, qint64 nowUtcMs, qint64 nowMonoMs,
                               calc::PointSource *livePoints, const SeqCallbacks &cb,
                               QString *reason);
    void drainVirtualCommands(int effectiveRole, qint64 nowUtcMs, qint64 nowMonoMs);
    void flushPendingLogs(int effectiveRole, qint64 nowMonoMs);
    void recordDbError(const QString &err, qint64 nowMonoMs);
    QJsonObject buildSnapshotJson() const;
    QJsonObject handleStatusCommand(int effectiveRole) const;
    QJsonObject handleListCommand(calc::PointSource *livePoints) const;
    QJsonObject handleRehearseCommand(const QJsonObject &request,
                                      calc::PointSource *livePoints) const;
    QJsonObject handleStartCommand(const QJsonObject &request, bool byState, int effectiveRole,
                                   qint64 nowUtcMs, qint64 nowMonoMs, calc::PointSource *livePoints,
                                   const SeqCallbacks &cb);
    QJsonObject handleSwitchSgCommand(const QJsonObject &request, int effectiveRole,
                                      qint64 nowUtcMs, qint64 nowMonoMs, const SeqCallbacks &cb);

    SeqRuntimeConfig m_config;
    db::Database m_ownedDb;
    rtdb::RtdbMng *m_rtdb;
    bool m_ownsRtdb;
    bool m_started;

    wf::WfConfig m_wfConfig;
    std::unique_ptr<wf::LuaRuleEvaluator> m_wfRuleEval;
    std::unique_ptr<wf::IntegratedChecker> m_wfIntegrated;
    std::unique_ptr<wf::Gate> m_wfGate;
    std::unique_ptr<wf::RtdbStateView> m_liveView;
    SeqEngine m_engine;

    rtdb::QueueCursor m_resultCursor;
    operate::ConfigWatch m_configWatch;
    quint32 m_lastSignGen;
    qint64 m_dbRetryAfterMonoMs;

    QVector<SeqAuditLogEntry> m_pendingAuditLogs;
    QVector<RelaySettingLogEntry> m_pendingSgLogs;
    SeqRuntimeStats m_stats;

    QString m_activeSocketName;
    QLocalServer *m_server;
    QHash<QLocalSocket *, QByteArray> m_clientBuffers;
};

}  // namespace seqctrl
}  // namespace arp

#endif  // ARP_SEQCTRL_SEQ_RUNTIME_H
