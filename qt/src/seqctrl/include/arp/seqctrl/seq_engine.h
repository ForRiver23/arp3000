#ifndef ARP_SEQCTRL_SEQ_ENGINE_H
#define ARP_SEQCTRL_SEQ_ENGINE_H

#include "arp/seqctrl/condition_evaluator.h"
#include "arp/seqctrl/seq_types.h"
#include "arp/wf/checker.h"
#include "arp/wf/state_view.h"

#include <QtCore/QString>
#include <QtGlobal>

#include <functional>

namespace arp {
namespace seqctrl {

// 顺控步骤向 arp_scada 发起控制命令的请求载体。
struct SeqCommandRequest {
    qint64 targetKind;    // rtdb::SetpointTargetKind (0=RTCONTROL, 1=ARPSET)
    qint64 signalId;      // CTRLSIGNALID 或 YSSIGNALID
    qint64 controlType;   // -1 表示沿用库表默认，否则 scada::control_type
    qint64 operType;      // scada::oper_type (0=分, 1=合, 2=急停)
    double settingValue;  // 遥设/定值区号
    qint64 controlStep;   // scada::control_phase (0=直控, 1=选择, 2=执行, 3=撤销)
    qint64 wfResult;      // arp::wf::WfResult
    qint64 wfRuleId;      // 违反的五防规则号（通过时为 0）
    qint64 ticketId;      // SEQCTRLTICKETID
    qint64 ticketItem;    // SEQCTRLTICKETITEMNO
    QString operatorName;
    QString supervisorName;
    QString sourceName;
    qint64 commandSource;  // rtdb::CommandSource（默认 CommandSourceTicket）
    qint64 sourceChannel;  // 调度通道号 CFGDIAODU.DIAODUID
    QString peerEndpoint;  // 原始发令网络端点/OA 溯源

    SeqCommandRequest()
        : targetKind(rtdb::SetpointTargetControl),
          signalId(0),
          controlType(-1),
          operType(0),
          settingValue(0.0),
          controlStep(0),
          wfResult(wf::WfResultNotChecked),
          wfRuleId(0),
          ticketId(0),
          ticketItem(0),
          commandSource(rtdb::CommandSourceTicket),
          sourceChannel(0),
          peerEndpoint() {}
};

// 顺控引擎外部动作回调（由 SeqRuntime 绑定到 RtdbMng 与数据库落盘，单测可注入桩实现）。
struct SeqCallbacks {
    // 下发命令至 arp_scada，成功返回 >0 的 requestId，失败返回 0 并填 *error。
    std::function<qint64(const SeqCommandRequest &, QString *)> dispatchCommand;
    std::function<void(const SeqAuditLogEntry &)> emitAuditLog;
    std::function<void(const RelaySettingLogEntry &)> emitRelaySettingLog;
};

// 顺控核心状态机（纯内存无 I/O）：
//   - 设备态实时识别（SEQDEVSTATUS.DEVSTATUSFORMULAID）与一键顺控票自动匹配；
//   - 模拟预演（拷贝断面 -> 逐项前置条件 + arp_wf 一体化五防 -> 推演终态）；
//   - 逐项 / 连续执行（前置条件 -> 五防硬校验 -> SBO/直控发令 -> 双确认公式/位置 -> 延时）；
//   - 每拍守护异常中止公式（ERROREXPID）与整票超时（OVERTIME），中止时自动撤销在途选择；
//   - IEC 61850 保护定值区切换（Select NumOfSG -> Execute ActSG + 读回返校 -> HTRLYSETTINGLOG）。
class SeqEngine {
public:
    SeqEngine();

    void setCatalog(const SeqCatalog &catalog);
    const SeqCatalog &catalog() const { return m_catalog; }

    void setControlTimeoutMs(qint64 ms) { m_controlTimeoutMs = ms; }

    bool busy() const;
    bool hasPendingControl() const { return m_pendingRequestId > 0; }
    RunState state() const { return m_snapshot.state; }
    const ExecutionSnapshot &snapshot() const { return m_snapshot; }

    // 实时识别设备态组当前处于哪个设备态（按 DEVSTATUSINGROUPNO 升序求值 DEVSTATUSFORMULAID）。
    bool evaluateGroupState(qint64 groupId, calc::PointSource *source, DevStatus *out) const;

    // 按 (组号, 当前源态ID, 目标态序号) 匹配对应顺控票。
    bool findTicketForTransition(qint64 groupId, qint64 sourceStateId, qint64 targetStateNo,
                                 qint64 *ticketIdOut, QString *error) const;

    // 模拟预演：不改现场、不下发命令，逐项核验前置条件、五防与目标设备态。
    RehearsalReport rehearse(qint64 ticketId, const wf::StateView &liveView,
                             calc::PointSource *livePoints, wf::Checker *wfChecker,
                             const QString &operatorName, const QString &supervisorName) const;

    // 启动顺控票执行。
    bool startTicket(const StartTicketRequest &req, calc::PointSource *livePoints, qint64 nowUtcMs,
                     qint64 nowMonoMs, const SeqCallbacks &cb, QString *error);

    // 独立启动单次 IEC 61850 保护定值区切换（经同一五防/SCADA/SGCB 返校与审计流水线）。
    bool startSettingGroupSwitch(const SettingGroupRequest &req, qint64 nowUtcMs,
                                 qint64 nowMonoMs, const SeqCallbacks &cb, QString *error);

    // 单拍驱动状态机（须按固定节拍调用，每拍复核 ERROREXPID 与超时）。
    void tick(qint64 nowUtcMs, qint64 nowMonoMs, calc::PointSource *livePoints,
              const wf::StateView &liveView, wf::Checker *wfChecker, const SeqCallbacks &cb);

    // 接收来自 arp_scada 的遥控/遥设结论（按 requestId 精确匹配）。
    void onControlResult(qint64 requestId, bool success, const QString &detail, qint64 nowUtcMs,
                         qint64 nowMonoMs, calc::PointSource *livePoints, const SeqCallbacks &cb);

    // 人工运行控制接口。
    bool proceed(qint64 nowMonoMs, QString *error);
    bool confirm(qint64 nowUtcMs, qint64 nowMonoMs, calc::PointSource *livePoints,
                 const SeqCallbacks &cb, QString *error);
    bool pause(QString *error);
    bool resume(qint64 nowMonoMs, QString *error);
    void abort(const QString &reason, qint64 nowUtcMs, const SeqCallbacks &cb);

private:
    const ControlMeta *resolveControlMeta(const SeqTicketItem &item, qint64 *targetKindOut) const;
    ConditionOutcome evalScriptId(qint64 scriptId, calc::PointSource *source) const;
    wf::CheckResult runWfCheck(const SeqTicketItem &item, const ControlMeta *meta,
                               qint64 fallbackBayId, qint64 fallbackSiteId,
                               const wf::StateView &view, wf::Checker *wfChecker, bool rehearsal,
                               const QString &opName, const QString &supName) const;
    bool rehearseStep(const SeqTicketItem &item, qint64 fallbackBayId, qint64 fallbackSiteId,
                      wf::SimulatedStateView *simView, SimulatedPointSource *simPoints,
                      wf::Checker *wfChecker, const QString &opName, const QString &supName,
                      RehearsalItemResult *out) const;
    void beginCurrentStep(qint64 nowUtcMs, qint64 nowMonoMs, calc::PointSource *livePoints,
                          const wf::StateView &liveView, wf::Checker *wfChecker,
                          const SeqCallbacks &cb);
    bool dispatchStepCommand(const SeqTicketItem &item, const ControlMeta *meta, qint64 targetKind,
                             qint64 controlStep, const wf::CheckResult &wfRes, qint64 nowMonoMs,
                             const SeqCallbacks &cb, QString *error);
    void sendCancelIfSelected(const SeqCallbacks &cb);
    void completeCurrentStep(const QString &stepMessage, qint64 nowUtcMs, qint64 nowMonoMs,
                             calc::PointSource *livePoints, const SeqCallbacks &cb);
    void advanceAfterStep(qint64 nowUtcMs, qint64 nowMonoMs, calc::PointSource *livePoints,
                          const SeqCallbacks &cb);
    void handleStepFailure(const QString &reason, bool allowSkipPolicy, qint64 nowUtcMs,
                           qint64 nowMonoMs, calc::PointSource *livePoints,
                           const SeqCallbacks &cb);
    void finishExecution(RunState finalState, const QString &message, qint64 nowUtcMs,
                         const SeqCallbacks &cb);
    void recordAudit(qint64 recType, qint64 tactic, const QString &result, const QString &actSet,
                     const QString &before, const QString &after, qint64 utcMs,
                     const SeqCallbacks &cb) const;
    bool checkConfirmationReached(const SeqTicketItem &item, const ControlMeta *meta,
                                  calc::PointSource *livePoints, QString *detailOut) const;

    SeqCatalog m_catalog;
    mutable ConditionEvaluator m_evaluator;
    qint64 m_controlTimeoutMs;

    SeqTicket m_activeTicket;
    bool m_stepByStep;
    bool m_useSbo;
    QString m_origin;
    qint64 m_commandSource;
    qint64 m_sourceChannel;
    QString m_peerEndpoint;
    qint64 m_ticketStartMonoMs;
    qint64 m_stepPhaseStartMonoMs;
    qint64 m_pendingRequestId;
    bool m_hasActiveSelection;
    bool m_waitingFailureRetry;
    SeqCommandRequest m_lastDispatchedCmd;
    wf::CheckResult m_currentWfResult;
    quint32 m_standaloneOldSg;
    qint64 m_standaloneTargetKind;
    ExecutionSnapshot m_snapshot;
};

}  // namespace seqctrl
}  // namespace arp

#endif  // ARP_SEQCTRL_SEQ_ENGINE_H
