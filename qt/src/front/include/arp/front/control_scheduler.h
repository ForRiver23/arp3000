#ifndef ARP_FRONT_CONTROL_SCHEDULER_H
#define ARP_FRONT_CONTROL_SCHEDULER_H

#include "arp/front/export.h"
#include "arp/front/port_config.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QtCore/QHash>
#include <QtCore/QVector>

#include <deque>

namespace arp {
namespace front {

// 端口级控制调度器配置（取自 PortConfig 的 CTRLBURST / POLLGUARDMS / MANUALHOLDMS / CTRLQUEUE）。
struct ControlSchedulerConfig {
    int ctrlBurst;
    int pollGuardMs;
    int manualHoldMs;
    int ctrlQueueLimit;

    ControlSchedulerConfig()
        : ctrlBurst(kDefaultCtrlBurst)
        , pollGuardMs(kDefaultPollGuardMs)
        , manualHoldMs(kDefaultManualHoldMs)
        , ctrlQueueLimit(kDefaultCtrlQueueLimit)
    {
    }
};

// 调度器出队交付通道执行的单条控制命令（统一承接 Lane M 离散控制与 Lane A 自动遥调）。
struct ScheduledCommand {
    bool isAuto;
    int mailboxSlot;
    quint64 autoReqSeq;
    quint32 autoIssuerEpoch;
    qint64 autoValidUntilMs;
    int priority;  // 0=Lane M (P0), 1=Fast (P1), 2=Normal (P2)
    ControlBinding binding;
    rtdb::CommandValue command;

    ScheduledCommand()
        : isAuto(false)
        , mailboxSlot(-1)
        , autoReqSeq(0)
        , autoIssuerEpoch(0)
        , autoValidUntilMs(0)
        , priority(0)
        , binding()
        , command(rtdb::CommandValue::empty())
    {
    }
};

// 调度器产生的自动遥调邮箱即时回执（不走 kQueueControlResult，仅写邮箱响应半区）。
struct AutoAckNotice {
    int mailboxSlot;
    ControlKey key;
    rtdb::AutoSetpointResponse response;

    AutoAckNotice()
        : mailboxSlot(-1)
        , key()
        , response(rtdb::AutoSetpointResponse::empty())
    {
    }
};

// 端口级双轨控制调度器（每条采集通道独享，无锁纯事件循环状态机，方便确定性单测）：
//   - Lane M（P0 最高优先）：人工遥控/遥调、调度控制与自动离散动作，严格 FIFO 不合并，上限 ctrlQueueLimit；
//   - Lane A（P1 快环 / P2 常规）：自动遥调邮箱，按 (targetKind, targetId) 最新值覆盖，
//     硬禁止单双点/线圈/单寄存器开关字/升降步/YK/YKB 进入，按 unitId 轮询公平出队（P1 抢占 P2）；
//   - 人工让权窗口：同目标最近 manualHoldMs 内被人工操作过，自动遥调直接回 AutoHeldByManual；
//   - 轮询公平：连续发满 ctrlBurst 条或距上次轮询超 pollGuardMs 时让出 1 轮遥测/遥信轮询；
//   - RMW 寄存器区间锁：保护 Modbus YKB/YTB 读-改-写事务，防止同寄存器并发覆盖。
class ARP_FRONT_IO_EXPORT ControlScheduler {
public:
    explicit ControlScheduler(const ControlSchedulerConfig& config = ControlSchedulerConfig());

    void setConfig(const ControlSchedulerConfig& config);
    const ControlSchedulerConfig& config() const;

    // 合并禁区硬校验：判断该绑定与控制类型是否允许进入 Lane A 自动覆写通道。
    static bool isAutoMergeEligible(const ControlBinding& binding, int requestControlType);

    // 压入 Lane M（人工/调度/离散自动控制）。队满返回 false（调用方回报 Rejected）。
    // 若同目标存在排队中的 Lane A 自动遥调且本次为非自动源操作，则驱逐该自动遥调并填入 evictedAuto。
    bool enqueueManual(const ControlBinding& binding,
                       const rtdb::CommandValue& command,
                       qint64 nowMonoMs,
                       AutoAckNotice* evictedAuto = nullptr,
                       bool* hasEvictedAuto = nullptr);

    // 接收一条来自自动遥调邮箱的请求。若被即时判定（拒收/过期/旧任期/人工让权/同值跳过），
    // 返回 false 并在 immediateAck 填入回执；若成功进入/覆写 Lane A 队列则返回 true。
    bool offerAuto(int mailboxSlot,
                   const ControlBinding& binding,
                   const rtdb::AutoSetpointRequest& req,
                   quint32 activeEpoch,
                   qint64 nowMonoMs,
                   AutoAckNotice* immediateAck = nullptr,
                   bool* hasImmediateAck = nullptr);

    // 轮询公平判定：当前是否应让出 1 次轮询（仅当 pollDue 为真且已连续发令达到退让门限时为真）。
    bool shouldYieldToPoll(bool pollDue, qint64 nowMonoMs) const;
    void notePollExecuted(qint64 nowMonoMs);

    // 取出下一条待下发的命令（P0 Manual -> P1 AutoFast -> P2 AutoNormal）。
    // 扫描途中遇到已过期、旧任期或落入人工让权窗口的自动条目会自动剔除并追加到 expiredAcks。
    bool takeNext(qint64 nowMonoMs,
                  quint32 activeEpoch,
                  ScheduledCommand* out,
                  QVector<AutoAckNotice>* expiredAcks = nullptr);

    // 记录自动遥调成功送达现场的值（用于无变化静默跳过及响应半区 lastSentValue 填充）。
    void recordAutoSentResult(const ControlKey& key, double value, bool success);
    void clearLastAutoSent(const ControlKey& key);
    void clearLastAutoSent();
    double lastSentAutoValue(const ControlKey& key) const;
    bool hasLastSentAutoValue(const ControlKey& key) const;

    // Modbus YKB/YTB 读-改-写寄存器区间互斥锁。
    bool tryLockRegisterRange(quint8 slave, quint16 startAddr, quint16 regCount,
                              const ControlKey& owner);
    void unlockRegisterRange(const ControlKey& owner);
    bool isRegisterRangeLockedByOther(quint8 slave, quint16 startAddr, quint16 regCount,
                                      const ControlKey& owner) const;

    // 降备或会话重建时清空待发队列，返回被清退的手控命令与自动遥调回执列表。
    void clearQueued(int autoClearState,
                     qint64 nowMonoMs,
                     QVector<rtdb::CommandValue>* droppedManual,
                     QVector<AutoAckNotice>* droppedAuto);

    int manualQueuedCount() const;
    int autoQueuedCount() const;
    int totalQueuedCount() const;
    int burstCount() const;
    int supersededCount() const;

private:
    struct AutoEntry {
        int mailboxSlot;
        ControlBinding binding;
        rtdb::AutoSetpointRequest request;
        int effectiveControlType;

        AutoEntry()
            : mailboxSlot(-1)
            , binding()
            , request(rtdb::AutoSetpointRequest::empty())
            , effectiveControlType(6)
        {
        }
    };

    struct RegisterLock {
        quint8 slave;
        quint16 startAddr;
        quint16 regCount;
        ControlKey owner;

        RegisterLock() : slave(0), startAddr(0), regCount(0), owner() {}
    };

    void enqueueUnitKey(std::deque<qint64>* unitRing,
                        QHash<qint64, std::deque<ControlKey> >* keysByUnit,
                        qint64 unitId,
                        const ControlKey& key);
    void removeKeyFromRings(const ControlKey& key);
    bool popAutoFromRing(std::deque<qint64>* unitRing,
                         QHash<qint64, std::deque<ControlKey> >* keysByUnit,
                         qint64 nowMonoMs,
                         quint32 activeEpoch,
                         ScheduledCommand* out,
                         QVector<AutoAckNotice>* expiredAcks);
    AutoAckNotice makeAutoAck(int mailboxSlot,
                              quint64 reqSeq,
                              int state,
                              qint64 resultCode,
                              const ControlKey& key,
                              qint64 nowMonoMs) const;

    ControlSchedulerConfig m_config;
    std::deque<ScheduledCommand> m_manualQueue;
    QHash<ControlKey, AutoEntry> m_autoEntries;
    std::deque<qint64> m_fastUnitRing;
    QHash<qint64, std::deque<ControlKey> > m_fastKeysByUnit;
    std::deque<qint64> m_normalUnitRing;
    QHash<qint64, std::deque<ControlKey> > m_normalKeysByUnit;
    QHash<ControlKey, qint64> m_manualHoldUntil;
    QHash<ControlKey, double> m_lastAutoSent;
    QVector<RegisterLock> m_registerLocks;
    int m_burstCount;
    qint64 m_lastPollMs;
    int m_supersededCount;
};

}  // namespace front
}  // namespace arp

#endif
