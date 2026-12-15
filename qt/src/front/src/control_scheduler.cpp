#include "arp/front/control_scheduler.h"

#include "arp/scada/records.h"

#include <cmath>

namespace arp {
namespace front {

namespace {

const double kAutoSameValueEps = 1e-9;

int resolveAutoControlType(const ControlBinding& binding, int requestControlType)
{
    if (requestControlType >= 0) {
        return requestControlType;
    }
    if (binding.targetKind == rtdb::SetpointTargetArpSet) {
        return binding.setpointType > 0 ? binding.setpointType
                                        : arp::scada::control_type::SetpointFloat;
    }
    if (arp::scada::control_type::isAutoMergeAllowed(binding.controlType)) {
        return binding.controlType;
    }
    // Modbus YT/YTB 规则若挂在 CONTROLTYPE=3 的 RTCONTROL 行上，缺省按短浮点工程值流转。
    return arp::scada::control_type::SetpointFloat;
}

bool rangesOverlap(quint16 aStart, quint16 aCount, quint16 bStart, quint16 bCount)
{
    const quint32 aEnd = static_cast<quint32>(aStart) + static_cast<quint32>(aCount);
    const quint32 bEnd = static_cast<quint32>(bStart) + static_cast<quint32>(bCount);
    return static_cast<quint32>(aStart) < bEnd && static_cast<quint32>(bStart) < aEnd;
}

}  // namespace

ControlScheduler::ControlScheduler(const ControlSchedulerConfig& config)
    : m_config(config)
    , m_manualQueue()
    , m_autoEntries()
    , m_fastUnitRing()
    , m_fastKeysByUnit()
    , m_normalUnitRing()
    , m_normalKeysByUnit()
    , m_manualHoldUntil()
    , m_lastAutoSent()
    , m_registerLocks()
    , m_burstCount(0)
    , m_lastPollMs(0)
    , m_supersededCount(0)
{
}

void ControlScheduler::setConfig(const ControlSchedulerConfig& config)
{
    m_config = config;
}

const ControlSchedulerConfig& ControlScheduler::config() const
{
    return m_config;
}

bool ControlScheduler::isAutoMergeEligible(const ControlBinding& binding, int requestControlType)
{
    // 硬拦截：Modbus YK / YKB 永远禁止进入可覆写的 Lane A 自动遥调通道。
    if (binding.modbusKind == ModbusControlKind::Yk
        || binding.modbusKind == ModbusControlKind::Ykb) {
        return false;
    }
    // 若请求显式给出了控制类型（!= -1），必须属于设点类（4/5/6），严禁单双点(0/1)/线圈(2)/单寄存器(3)/升降步(7)。
    if (requestControlType != -1
        && !arp::scada::control_type::isAutoMergeAllowed(requestControlType)) {
        return false;
    }
    if (binding.targetKind == rtdb::SetpointTargetArpSet) {
        return true;
    }
    // RTCONTROL：仅当显式为 Modbus YT/YTB 规则，或自身 CONTROLTYPE 属于设点类（4/5/6）时允许合并覆写。
    if (binding.modbusKind == ModbusControlKind::Yt
        || binding.modbusKind == ModbusControlKind::Ytb) {
        return true;
    }
    return arp::scada::control_type::isAutoMergeAllowed(binding.controlType);
}

AutoAckNotice ControlScheduler::makeAutoAck(int mailboxSlot,
                                            quint64 reqSeq,
                                            int state,
                                            qint64 resultCode,
                                            const ControlKey& key,
                                            qint64 nowMonoMs) const
{
    AutoAckNotice notice;
    notice.mailboxSlot = mailboxSlot;
    notice.key = key;
    notice.response.ackReqSeq = reqSeq;
    notice.response.state = state;
    notice.response.resultCode = resultCode;
    notice.response.lastSentValue = m_lastAutoSent.value(key, 0.0);
    notice.response.ackMonoMs = nowMonoMs;
    return notice;
}

void ControlScheduler::enqueueUnitKey(std::deque<qint64>* unitRing,
                                      QHash<qint64, std::deque<ControlKey> >* keysByUnit,
                                      qint64 unitId,
                                      const ControlKey& key)
{
    std::deque<ControlKey>& unitKeys = (*keysByUnit)[unitId];
    const bool wasEmpty = unitKeys.empty();
    bool exists = false;
    for (std::size_t i = 0; i < unitKeys.size(); ++i) {
        if (unitKeys[i] == key) {
            exists = true;
            break;
        }
    }
    if (!exists) {
        unitKeys.push_back(key);
    }
    if (wasEmpty) {
        bool inRing = false;
        for (std::size_t i = 0; i < unitRing->size(); ++i) {
            if ((*unitRing)[i] == unitId) {
                inRing = true;
                break;
            }
        }
        if (!inRing) {
            unitRing->push_back(unitId);
        }
    }
}

void ControlScheduler::removeKeyFromRings(const ControlKey& key)
{
    const QHash<ControlKey, AutoEntry>::const_iterator it = m_autoEntries.constFind(key);
    if (it == m_autoEntries.constEnd()) {
        return;
    }
    const qint64 unitId = it.value().binding.unitId;
    const auto removeFrom = [&](QHash<qint64, std::deque<ControlKey> >* map) {
        const QHash<qint64, std::deque<ControlKey> >::iterator uIt = map->find(unitId);
        if (uIt == map->end()) {
            return;
        }
        std::deque<ControlKey>& q = uIt.value();
        for (std::deque<ControlKey>::iterator kIt = q.begin(); kIt != q.end(); ++kIt) {
            if (*kIt == key) {
                q.erase(kIt);
                break;
            }
        }
    };
    removeFrom(&m_fastKeysByUnit);
    removeFrom(&m_normalKeysByUnit);
}

bool ControlScheduler::enqueueManual(const ControlBinding& binding,
                                     const rtdb::CommandValue& command,
                                     qint64 nowMonoMs,
                                     AutoAckNotice* evictedAuto,
                                     bool* hasEvictedAuto)
{
    if (hasEvictedAuto != nullptr) {
        *hasEvictedAuto = false;
    }
    const int limit = m_config.ctrlQueueLimit > 0 ? m_config.ctrlQueueLimit : kDefaultCtrlQueueLimit;
    if (static_cast<int>(m_manualQueue.size()) >= limit) {
        return false;
    }
    const ControlKey key(static_cast<int>(command.targetKind), command.CTRLSIGNALID);
    // 人工/操作票/调度或离散命令操作该点后，现场设定值可能已被改写，同步清除自动遥调同值去重缓存。
    m_lastAutoSent.remove(key);
    // 非自动来源（人机/操作票/调度）操作该点时，打开 manualHoldMs 人工让权窗口，并驱逐排队中的自动遥调。
    if (command.source != rtdb::CommandSourceAuto && m_config.manualHoldMs > 0) {
        m_manualHoldUntil.insert(key, nowMonoMs + m_config.manualHoldMs);
        const QHash<ControlKey, AutoEntry>::iterator autoIt = m_autoEntries.find(key);
        if (autoIt != m_autoEntries.end()) {
            if (evictedAuto != nullptr) {
                *evictedAuto = makeAutoAck(autoIt.value().mailboxSlot,
                                           autoIt.value().request.reqSeq,
                                           rtdb::AutoHeldByManual,
                                           arp::scada::control_result::Rejected,
                                           key,
                                           nowMonoMs);
            }
            if (hasEvictedAuto != nullptr) {
                *hasEvictedAuto = true;
            }
            removeKeyFromRings(key);
            m_autoEntries.erase(autoIt);
        }
    }
    ScheduledCommand item;
    item.isAuto = false;
    item.mailboxSlot = -1;
    item.priority = 0;
    item.binding = binding;
    item.command = command;
    m_manualQueue.push_back(item);
    return true;
}

bool ControlScheduler::offerAuto(int mailboxSlot,
                                 const ControlBinding& binding,
                                 const rtdb::AutoSetpointRequest& req,
                                 quint32 activeEpoch,
                                 qint64 nowMonoMs,
                                 AutoAckNotice* immediateAck,
                                 bool* hasImmediateAck)
{
    if (hasImmediateAck != nullptr) {
        *hasImmediateAck = false;
    }
    const ControlKey key(static_cast<int>(req.targetKind), req.targetId);
    const auto rejectWith = [&](int state, qint64 resultCode) -> bool {
        if (immediateAck != nullptr) {
            *immediateAck = makeAutoAck(mailboxSlot, req.reqSeq, state, resultCode, key, nowMonoMs);
        }
        if (hasImmediateAck != nullptr) {
            *hasImmediateAck = true;
        }
        return false;
    };

    if (!isAutoMergeEligible(binding, req.CONTROLTYPE) || !std::isfinite(req.value)) {
        return rejectWith(rtdb::AutoFailed, arp::scada::control_result::Rejected);
    }
    if (activeEpoch != 0u && req.issuerEpoch != 0u && req.issuerEpoch != activeEpoch) {
        return rejectWith(rtdb::AutoStaleEpoch, arp::scada::control_result::Rejected);
    }
    if (req.validUntilMonoMs > 0 && nowMonoMs >= req.validUntilMonoMs) {
        return rejectWith(rtdb::AutoExpired, arp::scada::control_result::Timeout);
    }
    const qint64 holdUntil = m_manualHoldUntil.value(key, 0);
    if (holdUntil > 0 && nowMonoMs < holdUntil) {
        return rejectWith(rtdb::AutoHeldByManual, arp::scada::control_result::Rejected);
    }

    const bool periodicRefresh = (req.flags & rtdb::AutoFlagPeriodicRefresh) != 0;
    const QHash<ControlKey, AutoEntry>::iterator existing = m_autoEntries.find(key);
    if (!periodicRefresh && existing == m_autoEntries.end()) {
        const QHash<ControlKey, double>::const_iterator sentIt = m_lastAutoSent.constFind(key);
        if (sentIt != m_lastAutoSent.constEnd()
            && std::fabs(sentIt.value() - req.value) <= kAutoSameValueEps) {
            return rejectWith(rtdb::AutoDone, arp::scada::control_result::Success);
        }
    }

    const bool isFast = (req.priority == rtdb::AutoPriorityFast)
                        || ((req.flags & rtdb::AutoFlagFast) != 0);
    if (existing != m_autoEntries.end()) {
        m_supersededCount += 1;
        // 若优先级在快环与常规环之间变动，迁移队列归属。
        const bool wasFast = (existing.value().request.priority == rtdb::AutoPriorityFast)
                             || ((existing.value().request.flags & rtdb::AutoFlagFast) != 0);
        if (wasFast != isFast) {
            removeKeyFromRings(key);
        }
    }

    AutoEntry entry;
    entry.mailboxSlot = mailboxSlot;
    entry.binding = binding;
    entry.request = req;
    entry.effectiveControlType = resolveAutoControlType(binding, req.CONTROLTYPE);
    m_autoEntries.insert(key, entry);

    if (isFast) {
        enqueueUnitKey(&m_fastUnitRing, &m_fastKeysByUnit, binding.unitId, key);
    } else {
        enqueueUnitKey(&m_normalUnitRing, &m_normalKeysByUnit, binding.unitId, key);
    }
    return true;
}

bool ControlScheduler::shouldYieldToPoll(bool pollDue, qint64 nowMonoMs) const
{
    if (!pollDue || m_burstCount <= 0) {
        return false;
    }
    const int burstLimit = m_config.ctrlBurst > 0 ? m_config.ctrlBurst : kDefaultCtrlBurst;
    if (m_burstCount >= burstLimit) {
        return true;
    }
    if (m_config.pollGuardMs > 0 && m_lastPollMs > 0
        && nowMonoMs - m_lastPollMs >= m_config.pollGuardMs) {
        return true;
    }
    return false;
}

void ControlScheduler::notePollExecuted(qint64 nowMonoMs)
{
    m_burstCount = 0;
    m_lastPollMs = nowMonoMs;
}

bool ControlScheduler::popAutoFromRing(std::deque<qint64>* unitRing,
                                       QHash<qint64, std::deque<ControlKey> >* keysByUnit,
                                       qint64 nowMonoMs,
                                       quint32 activeEpoch,
                                       ScheduledCommand* out,
                                       QVector<AutoAckNotice>* expiredAcks)
{
    while (!unitRing->empty()) {
        const qint64 unitId = unitRing->front();
        unitRing->pop_front();
        const QHash<qint64, std::deque<ControlKey> >::iterator mapIt = keysByUnit->find(unitId);
        if (mapIt == keysByUnit->end() || mapIt.value().empty()) {
            continue;
        }
        std::deque<ControlKey>& unitKeys = mapIt.value();
        while (!unitKeys.empty()) {
            const ControlKey key = unitKeys.front();
            unitKeys.pop_front();
            const QHash<ControlKey, AutoEntry>::iterator entryIt = m_autoEntries.find(key);
            if (entryIt == m_autoEntries.end()) {
                continue;
            }
            const AutoEntry entry = entryIt.value();
            m_autoEntries.erase(entryIt);
            if (!unitKeys.empty()) {
                // 该装置还有更多待发目标，轮转排到装置环尾部，保证多机公平。
                unitRing->push_back(unitId);
            }
            // 出队时复核任期、过期时刻与人工让权窗口。
            if (activeEpoch != 0u && entry.request.issuerEpoch != 0u
                && entry.request.issuerEpoch != activeEpoch) {
                if (expiredAcks != nullptr) {
                    expiredAcks->append(makeAutoAck(entry.mailboxSlot,
                                                    entry.request.reqSeq,
                                                    rtdb::AutoStaleEpoch,
                                                    arp::scada::control_result::Rejected,
                                                    key,
                                                    nowMonoMs));
                }
                break;
            }
            if (entry.request.validUntilMonoMs > 0 && nowMonoMs >= entry.request.validUntilMonoMs) {
                if (expiredAcks != nullptr) {
                    expiredAcks->append(makeAutoAck(entry.mailboxSlot,
                                                    entry.request.reqSeq,
                                                    rtdb::AutoExpired,
                                                    arp::scada::control_result::Timeout,
                                                    key,
                                                    nowMonoMs));
                }
                break;
            }
            const qint64 holdUntil = m_manualHoldUntil.value(key, 0);
            if (holdUntil > 0 && nowMonoMs < holdUntil) {
                if (expiredAcks != nullptr) {
                    expiredAcks->append(makeAutoAck(entry.mailboxSlot,
                                                    entry.request.reqSeq,
                                                    rtdb::AutoHeldByManual,
                                                    arp::scada::control_result::Rejected,
                                                    key,
                                                    nowMonoMs));
                }
                break;
            }

            ScheduledCommand item;
            item.isAuto = true;
            item.mailboxSlot = entry.mailboxSlot;
            item.autoReqSeq = entry.request.reqSeq;
            item.autoIssuerEpoch = entry.request.issuerEpoch;
            item.autoValidUntilMs = entry.request.validUntilMonoMs;
            item.priority = (entry.request.priority == rtdb::AutoPriorityFast
                             || ((entry.request.flags & rtdb::AutoFlagFast) != 0))
                                ? rtdb::AutoPriorityFast
                                : rtdb::AutoPriorityNormal;
            item.binding = entry.binding;
            item.command = rtdb::CommandValue::empty();
            item.command.targetKind = entry.request.targetKind;
            item.command.CTRLSIGNALID = entry.request.targetId;
            item.command.CONTROLTYPE = entry.effectiveControlType;
            item.command.OPERTYPE = arp::scada::oper_type::Close;
            item.command.SETTINGVALUE = entry.request.value;
            item.command.controlStep = entry.binding.setpointSbo
                                           ? arp::scada::control_phase::Selected
                                           : arp::scada::control_phase::Idle;
            item.command.source = rtdb::CommandSourceAuto;
            *out = item;
            m_burstCount += 1;
            return true;
        }
    }
    return false;
}

bool ControlScheduler::takeNext(qint64 nowMonoMs,
                                quint32 activeEpoch,
                                ScheduledCommand* out,
                                QVector<AutoAckNotice>* expiredAcks)
{
    if (out == nullptr) {
        return false;
    }
    if (!m_manualQueue.empty()) {
        *out = m_manualQueue.front();
        m_manualQueue.pop_front();
        m_burstCount += 1;
        return true;
    }
    if (popAutoFromRing(&m_fastUnitRing, &m_fastKeysByUnit, nowMonoMs, activeEpoch, out,
                        expiredAcks)) {
        return true;
    }
    return popAutoFromRing(&m_normalUnitRing, &m_normalKeysByUnit, nowMonoMs, activeEpoch, out,
                           expiredAcks);
}

void ControlScheduler::recordAutoSentResult(const ControlKey& key, double value, bool success)
{
    if (success) {
        m_lastAutoSent.insert(key, value);
    }
}

void ControlScheduler::clearLastAutoSent(const ControlKey& key)
{
    m_lastAutoSent.remove(key);
}

void ControlScheduler::clearLastAutoSent()
{
    m_lastAutoSent.clear();
}

double ControlScheduler::lastSentAutoValue(const ControlKey& key) const
{
    return m_lastAutoSent.value(key, 0.0);
}

bool ControlScheduler::hasLastSentAutoValue(const ControlKey& key) const
{
    return m_lastAutoSent.contains(key);
}

bool ControlScheduler::tryLockRegisterRange(quint8 slave, quint16 startAddr, quint16 regCount,
                                            const ControlKey& owner)
{
    if (regCount == 0) {
        return true;
    }
    for (int i = 0; i < m_registerLocks.size(); ++i) {
        const RegisterLock& lock = m_registerLocks.at(i);
        if (lock.slave == slave
            && rangesOverlap(lock.startAddr, lock.regCount, startAddr, regCount)) {
            if (lock.owner == owner) {
                return true;
            }
            return false;
        }
    }
    RegisterLock lock;
    lock.slave = slave;
    lock.startAddr = startAddr;
    lock.regCount = regCount;
    lock.owner = owner;
    m_registerLocks.append(lock);
    return true;
}

void ControlScheduler::unlockRegisterRange(const ControlKey& owner)
{
    for (int i = m_registerLocks.size() - 1; i >= 0; --i) {
        if (m_registerLocks.at(i).owner == owner) {
            m_registerLocks.remove(i);
        }
    }
}

bool ControlScheduler::isRegisterRangeLockedByOther(quint8 slave, quint16 startAddr,
                                                    quint16 regCount,
                                                    const ControlKey& owner) const
{
    if (regCount == 0) {
        return false;
    }
    for (int i = 0; i < m_registerLocks.size(); ++i) {
        const RegisterLock& lock = m_registerLocks.at(i);
        if (lock.slave == slave && !(lock.owner == owner)
            && rangesOverlap(lock.startAddr, lock.regCount, startAddr, regCount)) {
            return true;
        }
    }
    return false;
}

void ControlScheduler::clearQueued(int autoClearState,
                                   qint64 nowMonoMs,
                                   QVector<rtdb::CommandValue>* droppedManual,
                                   QVector<AutoAckNotice>* droppedAuto)
{
    while (!m_manualQueue.empty()) {
        if (droppedManual != nullptr) {
            droppedManual->append(m_manualQueue.front().command);
        }
        m_manualQueue.pop_front();
    }
    if (droppedAuto != nullptr) {
        for (QHash<ControlKey, AutoEntry>::const_iterator it = m_autoEntries.constBegin();
             it != m_autoEntries.constEnd(); ++it) {
            droppedAuto->append(makeAutoAck(it.value().mailboxSlot,
                                            it.value().request.reqSeq,
                                            autoClearState,
                                            arp::scada::control_result::Rejected,
                                            it.key(),
                                            nowMonoMs));
        }
    }
    m_autoEntries.clear();
    m_fastUnitRing.clear();
    m_fastKeysByUnit.clear();
    m_normalUnitRing.clear();
    m_normalKeysByUnit.clear();
    m_lastAutoSent.clear();
    m_registerLocks.clear();
    m_burstCount = 0;
}

int ControlScheduler::manualQueuedCount() const
{
    return static_cast<int>(m_manualQueue.size());
}

int ControlScheduler::autoQueuedCount() const
{
    return m_autoEntries.size();
}

int ControlScheduler::totalQueuedCount() const
{
    return manualQueuedCount() + autoQueuedCount();
}

int ControlScheduler::burstCount() const
{
    return m_burstCount;
}

int ControlScheduler::supersededCount() const
{
    return m_supersededCount;
}

}  // namespace front
}  // namespace arp
