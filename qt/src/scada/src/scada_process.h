#ifndef ARP_SCADA_SCADA_PROCESS_H
#define ARP_SCADA_SCADA_PROCESS_H

#include "control_condition_checker.h"
#include "scada_event_store.h"
#include "wf_rule_hint.h"

#include "arp/rtdb/capacity_warning.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/manual_overrides.h"
#include "arp/scada/records.h"
#include "arp/scada/runtime.h"

#include "arp/db/database.h"
#include "arp/operate/config_watch.h"

#include <QElapsedTimer>
#include <QHash>
#include <QString>
#include <QVector>

#include <memory>

namespace arp {
namespace scada {

struct ScadaOptions {
    QString instance;
    QString dbConfigPath;
    // 未写入库的缓冲落地到这个文件。进程被强制结束后，下次启动先从它补写。
    QString spoolPath;
    // 人工置数与封锁的本机配置（--local-config 的 [manual] 节，库里没有对应的列）：
    //   manualAlarm  置数是否产生变位、SOE、越限告警（产生时事件名前加置数标记），缺省不产生；
    //   manualKeep   重启后是否保持置数、封锁（缺省保持，直到人工取消）；
    //   manualPath   全部人工点的本机记录（JSON），缺省放在数据库配置文件旁边。
    bool manualAlarm = false;
    bool manualKeep = true;
    bool redundant = false;
    // SEAM-01：具备本地一体化五防配置（WFTYPE==1）时开启服务端独立五防复核，默认开启。
    bool serverWfVerify = true;
    QString manualPath;
    qint64 runForMs = 0;
};

// arp_scada 进程：附着实时库，消费遥测、遥信、SOE 队列，交给 ScadaRuntime 判断，
// 结果回写断面；事件入库；遥控命令经运行库的状态机后下发给前置，前置的结果回来后确认。
class ScadaProcess {
public:
    explicit ScadaProcess(const ScadaOptions &options);
    ~ScadaProcess();

    // 返回进程退出码。启动失败时退出码非 0，并在标准错误说明原因。
    int run();

    // 请求停止。信号处理函数调用它，主循环看到后收尾退出。
    static void requestStop();

private:
    bool attachRealtime(QString *error);
    bool connectDb(QString *error);
    bool seedSequences(QString *error);
    void tick();
    // 跟随实时库段头里的节点角色（主备节点写）：备机只取空队列、处理确认，不产生事件；
    // 由备变主时 promote。
    void followRole();
    void drainAsStandby();
    // 记下装配置时的版本（先记再装：装的过程中库又改了，段头之后还会变）。
    void markConfigLoaded();
    // 段头里的配置版本变了、改的表本进程用到时重装（小批记录级增量重装；大批量/全量后台装载后原子切换）。
    void followConfig();
    void consumeAsyncReload();
    void stopAsyncReload();
    // 运行库里的越限状态与断面不同的遥测，把断面的越限状态改成运行库的（重装改了限值后）。
    void syncLimitImages();
    void syncLimitImages(const QVector<qint64> &analogIds);
    // 把 m_runtime.poll() 延时结算出的防抖遥信、延时 COS 未确认标志与延时越限同步回写到实时库断面。
    void syncPolledImages(const ScadaEvents &events);
    // 运行库里这些点的值、品质、越限状态和未确认标志取断面上的当前值（启动、升主、重装后新加的点）。
    void adoptImages(const QVector<qint64> &analogIds, const QVector<qint64> &digitalIds);
    // 队列溢出代次推进后的断面补对账：与运行库旧值逐点比对，补生变位（置未确认）并重判越限，不静默吞掉变位。
    void reconcileOverflowImages();
    // 库里还没确认的变位（HTCOSLOG 本机行，FLAGACK 为 0 或空）的遥信补上未确认标志：段是新建的时候（后台全部重启过）
    // 断面上没有这个标志，变位还没确认，接线图却不闪了。
    void restoreUnacked();
    void promote();
    void pumpDigital();
    void pumpAnalog();
    void pumpPower();
    void pumpCommands();
    void pumpResults();
    void pumpAcks();
    void pumpManual();
    bool handleManual(const arp::rtdb::ManualCommand &command);
    // 把人工操作的结果写进断面并设人工状态。恢复（取消、解除）时把恢复的值交给运行库，
    // 断面取运行库的结果；置数且开了告警时把置数值交给运行库，事件名加置数标记。
    void writeManualImage(qint64 pointType, qint64 pointId, const ManualResult &result,
                          bool alarm);
    // 写断面因容量被拒（置数、封锁的点从没写过、点数已到上限）时在标准错误说明。
    void noteCapacity(arp::rtdb::CapacityWarning::Target target, arp::rtdb::WriteStatus status,
                      qint64 pointId);
    // 当前断面上的值。extra 是遥测的 BREAKLIMIT 或遥信的未确认标志。
    ManualImage readImage(qint64 pointType, qint64 pointId, qint64 *extra) const;
    bool loadManual(QString *error);
    void releaseStaleHolds();
    void saveManual();
    void recordManualOperation(qint64 action, qint64 pointType, qint64 pointId, double value,
                               qint64 when, const QString &operatorName,
                               const ManualResult &result);
    bool loadSpool(QString *error);
    void writeSpool();
    void removeSpool();
    void recordEvents(const ScadaEvents &events);
    void recordOperation(const HtOperationLog &log);
    void flushEvents(bool forceSpool = false);
    void handleCommand(const arp::rtdb::CommandValue &command);
    void handleResult(const arp::rtdb::ControlResult &result);
    // 刷新在线挂牌缓存：forceSync=true 同步直查（开关遥控零窗口）；false 走 250ms 单调 TTL 缓存（遥设）。
    void refreshSignsIfNeeded(bool forceSync);
    // 遥控结论写进实时库结果队列（source 为 scada，带请求编号），给人机、操作票和调度转发用只读游标读。
    void publishLog(const HtOperationLog &log, qint64 step);
    void trackSequence(qint64 localId, qint64 *current);

    ScadaOptions m_options;
    arp::db::Database m_db;
    ScadaRuntime m_runtime;
    ScadaEventStore m_store;
    // 事件序号的当前最大值，与 HTLOCALID 的四列一一对应。
    qint64 m_seqCos;
    qint64 m_seqSoe;
    qint64 m_seqLimit;
    qint64 m_seqOper;
    qint64 m_seqSavedCos;
    qint64 m_seqSavedSoe;
    qint64 m_seqSavedLimit;
    qint64 m_seqSavedOper;
    // 启动或升主时库里四张事件表已有的最大 LOCALID，供落地文件去重。
    qint64 m_dbMaxCos;
    qint64 m_dbMaxSoe;
    qint64 m_dbMaxLimit;
    qint64 m_dbMaxOper;
    qint64 m_lastRetryMs;
    bool m_dbOk;
    // 待写缓冲自上次落盘以来有改动时才重写落地文件，持续风暴与断库期间均按 500ms 节流，退出时强制落盘。
    bool m_spoolDirty;
    bool m_spoolFilePresent;
    qint64 m_lastSpoolWriteMs;
    // 未确认的变位：遥信点 YXSIGNALID 到它最近一条 HTCOSLOG 行的 LOCALID。
    QHash<qint64, qint64> m_unacked;
    // 人工置数与封锁的点。人工期间收到的现场值只记在这里。
    ManualOverrides m_manual;
    // 只有现场值变了时，本机记录隔几秒才重写一次；命令改了状态立即重写。
    bool m_manualDirty;
    qint64 m_manualSavedMs;
    // 实时库段头里的节点角色（rtdb::NodeRole）；-1 表示还没读到。
    int m_nodeRole;
    // 上一次已核对过的队列溢出代次（rtdb::RtdbMng::overflowGeneration）。
    quint32 m_lastOverflowGen;
    // 五防不通过时按规则号取提示文字。
    WfRuleHint m_wfHint;
    // RTCONTROL.CONDITIONEXPID 闭锁条件实时求值器。
    ControlConditionChecker m_conditionChecker;
    // 实时库容量不够的提示，同一种问题每分钟最多一条。
    arp::rtdb::CapacityWarning m_capacityWarning;
    // 在线改了配置（改库）：段头的版本变了，改的表本进程用到时重装。
    arp::operate::ConfigWatch m_configWatch;
    // 全量重装后台任务（不阻塞 20ms 主循环）。
    struct AsyncReloadState;
    std::unique_ptr<AsyncReloadState> m_asyncReload;
    // 单调时钟：驱动挂牌 250ms TTL 缓存与调度相同遥设 60s 日志去重。
    QElapsedTimer m_monoClock;
    qint64 m_signCacheMs;
    bool m_signCacheValid;
    bool m_signFingerprintValid;
    quint64 m_signFingerprint;
    struct DispatchDedup;
    std::unique_ptr<DispatchDedup> m_dispatchDedup;
};

}  // namespace scada
}  // namespace arp

#endif
