#include "arp/front/control_dispatcher.h"

#include "arp/front/control_scheduler.h"
#include "arp/front/front_log.h"
#include "arp/front/port_channel.h"
#include "arp/scada/records.h"

#include <QtCore/QDateTime>

#include <algorithm>

namespace arp {
namespace front {

namespace {

bool targetKeyLess(const rtdb::ControlTargetKey& a, const rtdb::ControlTargetKey& b)
{
    if (a.targetKind != b.targetKind) {
        return a.targetKind < b.targetKind;
    }
    return a.targetId < b.targetId;
}

QString resultName(int result)
{
    switch (result) {
    case arp::scada::control_result::Success:
        return QStringLiteral("成功");
    case arp::scada::control_result::Rejected:
        return QStringLiteral("被拒绝");
    case arp::scada::control_result::Timeout:
        return QStringLiteral("超时");
    case arp::scada::control_result::NotSelected:
        return QStringLiteral("未选择或选择已过期");
    default:
        return QStringLiteral("未知");
    }
}

}  // namespace

ControlDispatcher::ControlDispatcher(rtdb::RtdbMng* db, QObject* parent)
    : QObject(parent)
    , m_db(db)
    , m_channels()
    , m_controlChannels()
    , m_sortedTargets()
    , m_autoTargets()
    , m_timer()
    , m_autoTimer()
    , m_filterOwnedTargets(false)
    , m_autoSeqSeeded(false)
    , m_lastAutoSeq(0)
    , m_dispatched(0)
    , m_autoOffered(0)
{
    m_timer.setInterval(kDefaultPollMs);
    connect(&m_timer, SIGNAL(timeout()), this, SLOT(onPoll()));
    m_autoTimer.setInterval(kAutoPollMs);
    connect(&m_autoTimer, SIGNAL(timeout()), this, SLOT(onAutoPoll()));
}

ControlDispatcher::~ControlDispatcher()
{
    m_timer.stop();
    m_autoTimer.stop();
}

void ControlDispatcher::setFilterOwnedTargets(bool enabled)
{
    m_filterOwnedTargets = enabled;
}

bool ControlDispatcher::filterOwnedTargets() const
{
    return m_filterOwnedTargets;
}

void ControlDispatcher::rebuildControlIndex()
{
    QHash<ControlKey, AutoTargetEntry> previousAuto;
    previousAuto.reserve(m_autoTargets.size());
    for (int i = 0; i < m_autoTargets.size(); ++i) {
        previousAuto.insert(m_autoTargets.at(i).key, m_autoTargets.at(i));
    }
    m_controlChannels.clear();
    m_sortedTargets.clear();
    m_autoTargets.clear();
    for (int i = 0; i < m_channels.size(); ++i) {
        PortChannel* channel = m_channels.at(i);
        const QVector<ControlBinding>& controls = channel->config().controls;
        for (int c = 0; c < controls.size(); ++c) {
            const ControlBinding& cb = controls.at(c);
            const ControlKey key = cb.key();
            if (!m_controlChannels.contains(key)) {
                m_controlChannels.insert(key, channel);
                rtdb::ControlTargetKey tk;
                tk.targetKind = key.targetKind;
                tk.targetId = key.id;
                m_sortedTargets.push_back(tk);
                if (ControlScheduler::isAutoMergeEligible(cb, -1)) {
                    AutoTargetEntry entry;
                    entry.key = key;
                    entry.channel = channel;
                    entry.slotIndex = -1;
                    entry.lastOfferedReqSeq = 0;
                    const QHash<ControlKey, AutoTargetEntry>::const_iterator prev =
                        previousAuto.constFind(key);
                    if (prev != previousAuto.constEnd() && prev.value().channel == channel) {
                        entry.slotIndex = prev.value().slotIndex;
                        entry.lastOfferedReqSeq = prev.value().lastOfferedReqSeq;
                    }
                    m_autoTargets.append(entry);
                }
            }
        }
    }
    std::sort(m_sortedTargets.begin(), m_sortedTargets.end(), &targetKeyLess);
}

void ControlDispatcher::addChannel(PortChannel* channel)
{
    m_channels.append(channel);
    rebuildControlIndex();
    connect(channel, SIGNAL(controlFinished(qint64, int, int)), this,
            SLOT(onControlFinished(qint64, int, int)));
}

void ControlDispatcher::removeChannel(PortChannel* channel)
{
    m_channels.removeAll(channel);
    disconnect(channel, nullptr, this, nullptr);
    rebuildControlIndex();
}

bool ControlDispatcher::popNextControlDown(rtdb::CommandValue* out)
{
    if (m_filterOwnedTargets) {
        if (m_sortedTargets.empty()) {
            return false;
        }
        return m_db->popControlDownForTargets(m_sortedTargets.data(), m_sortedTargets.size(), out);
    }
    return m_db->popControlDown(out);
}

void ControlDispatcher::start()
{
    if (m_db != nullptr && !m_channels.isEmpty()) {
        // 激活前清理旧任期残留自动遥调槽，防止升主瞬间误下发切换前的自动设点。
        const int staleAuto = m_db->invalidateAutoSetpointsForEpoch(m_db->roleEpoch());
        if (staleAuto > 0) {
            logInfo(QStringLiteral("遥控分发启动前已将 %1 条旧任期自动遥调标为失效")
                        .arg(staleAuto));
        }
        // 激活前清掉下行队列里可能残留的历史命令（如主备切换或重连前遗留），防止激活瞬间误下发旧遥控，
        // 同时逐条回写 Rejected 结论，避免 scada 与人机干等到 OPERTIMEOUT。
        rtdb::CommandValue stale = rtdb::CommandValue::empty();
        int dropped = 0;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        while (popNextControlDown(&stale)) {
            ++dropped;
            rtdb::ControlResult rejected = rtdb::ControlResult::empty();
            rejected.CTRLSIGNALID = stale.CTRLSIGNALID;
            rejected.targetKind = stale.targetKind;
            rejected.controlStep = stale.controlStep;
            rejected.resultCode = arp::scada::control_result::Rejected;
            rejected.CURRENTTIMETAG = now;
            rejected.requestId = stale.requestId;
            m_db->writeControlResult(rejected);
        }
        if (dropped > 0) {
            logInfo(QStringLiteral("遥控分发启动前已清空并拒绝 %1 条历史残留的下行命令").arg(dropped));
        }
    }
    m_autoSeqSeeded = false;
    m_lastAutoSeq = 0;
    for (int i = 0; i < m_autoTargets.size(); ++i) {
        m_autoTargets[i].slotIndex = -1;
        m_autoTargets[i].lastOfferedReqSeq = 0;
    }
    m_timer.start();
    m_autoTimer.start();
}

void ControlDispatcher::stop()
{
    m_timer.stop();
    m_autoTimer.stop();
}

int ControlDispatcher::dispatchedCount() const
{
    return m_dispatched;
}

int ControlDispatcher::autoOfferedCount() const
{
    return m_autoOffered;
}

void ControlDispatcher::onPoll()
{
    // 只有挂了采集端口的前置才消费下行遥控队列；纯转发前置不能截走命令或伪造装置拒绝。
    if (m_db == nullptr || m_channels.isEmpty()) {
        return;
    }
    // 双机冗余模式下发前即时复核有效角色与租约，消除 200ms 角色轮询窗口内的备机误下发风险。
    if (m_db->redundantMode() && m_db->effectiveNodeRole() != rtdb::NodeRoleMaster) {
        return;
    }
    // 只取遥控下行队列：scada 把通过状态机的阶段写在这里。命令队列是操作员请求，归 scada 取。
    rtdb::CommandValue command;
    while (popNextControlDown(&command)) {
        if (m_db->redundantMode() && m_db->effectiveNodeRole() != rtdb::NodeRoleMaster) {
            rtdb::ControlResult rejected = rtdb::ControlResult::empty();
            rejected.CTRLSIGNALID = command.CTRLSIGNALID;
            rejected.targetKind = command.targetKind;
            rejected.controlStep = command.controlStep;
            rejected.resultCode = arp::scada::control_result::Rejected;
            rejected.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
            rejected.requestId = command.requestId;
            m_db->writeControlResult(rejected);
            break;
        }
        dispatch(command);
    }
}

void ControlDispatcher::onAutoPoll()
{
    if (m_db == nullptr || m_channels.isEmpty() || m_autoTargets.isEmpty()) {
        return;
    }
    if (m_db->redundantMode() && m_db->effectiveNodeRole() != rtdb::NodeRoleMaster) {
        return;
    }
    const quint32 seq = static_cast<quint32>(m_db->autoSetpointSeq());
    if (m_autoSeqSeeded && seq == m_lastAutoSeq) {
        return;
    }
    m_lastAutoSeq = seq;
    m_autoSeqSeeded = true;
    const quint32 epoch = static_cast<quint32>(m_db->roleEpoch());
    for (int i = 0; i < m_autoTargets.size(); ++i) {
        AutoTargetEntry& entry = m_autoTargets[i];
        if (entry.slotIndex < 0) {
            entry.slotIndex = m_db->findAutoSetpointSlot(entry.key.targetKind, entry.key.id);
            if (entry.slotIndex < 0) {
                continue;
            }
        }
        rtdb::AutoSetpointRequest req = rtdb::AutoSetpointRequest::empty();
        rtdb::AutoSetpointResponse resp = rtdb::AutoSetpointResponse::empty();
        if (!m_db->readAutoSetpointAt(entry.slotIndex, &req, &resp)) {
            entry.slotIndex = -1;
            entry.lastOfferedReqSeq = 0;
            const int reSlot = m_db->findAutoSetpointSlot(entry.key.targetKind, entry.key.id);
            if (reSlot >= 0) {
                entry.slotIndex = reSlot;
                m_autoSeqSeeded = false;
            }
            continue;
        }
        if (static_cast<int>(req.targetKind) != entry.key.targetKind
            || req.targetId != entry.key.id) {
            // 实时库重建/槽位重排后缓存槽位已指向其他目标：立即作废缓存、重新定位并跳过本次误控。
            logError(QStringLiteral("自动遥调邮箱槽位 %1 目标失配（期望 %2:%3，实际 %4:%5），已作废缓存并重查")
                         .arg(entry.slotIndex)
                         .arg(entry.key.targetKind)
                         .arg(static_cast<qlonglong>(entry.key.id))
                         .arg(static_cast<qlonglong>(req.targetKind))
                         .arg(static_cast<qlonglong>(req.targetId)));
            entry.slotIndex = -1;
            entry.lastOfferedReqSeq = 0;
            const int reSlot = m_db->findAutoSetpointSlot(entry.key.targetKind, entry.key.id);
            if (reSlot >= 0) {
                entry.slotIndex = reSlot;
                m_autoSeqSeeded = false;
            }
            continue;
        }
        if (req.reqSeq == 0 || req.reqSeq <= entry.lastOfferedReqSeq
            || req.reqSeq <= resp.ackReqSeq) {
            continue;
        }
        entry.lastOfferedReqSeq = req.reqSeq;
        const ControlBinding* binding = entry.channel->findControl(entry.key.targetKind, entry.key.id);
        if (binding == nullptr) {
            continue;
        }
        ++m_autoOffered;
        entry.channel->offerAutoSetpoint(entry.slotIndex, *binding, req, epoch);
    }
}

void ControlDispatcher::dispatch(const rtdb::CommandValue& command)
{
    const ControlKey key(static_cast<int>(command.targetKind), command.CTRLSIGNALID);
    PortChannel* channel = m_controlChannels.value(key, nullptr);
    const ControlBinding* binding =
        channel != nullptr ? channel->findControl(key.targetKind, key.id) : nullptr;
    if (channel != nullptr && binding != nullptr) {
        ++m_dispatched;
        if (!channel->handleCommand(*binding, command)) {
            logError(QStringLiteral("遥控 %1 的端口不支持该控制类型")
                         .arg(static_cast<qlonglong>(command.CTRLSIGNALID)));
            rtdb::ControlResult rejected = rtdb::ControlResult();
            rejected.CTRLSIGNALID = command.CTRLSIGNALID;
            rejected.targetKind = command.targetKind;
            rejected.controlStep = command.controlStep;
            rejected.resultCode = arp::scada::control_result::Rejected;
            rejected.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
            rejected.requestId = command.requestId;
            m_db->writeControlResult(rejected);
        }
        return;
    }
    logError(QStringLiteral("遥控 %1 没有对应的端口，已拒绝")
                 .arg(static_cast<qlonglong>(command.CTRLSIGNALID)));
    rtdb::ControlResult rejected = rtdb::ControlResult();
    rejected.CTRLSIGNALID = command.CTRLSIGNALID;
    rejected.targetKind = command.targetKind;
    rejected.controlStep = command.controlStep;
    rejected.resultCode = arp::scada::control_result::Rejected;
    rejected.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    rejected.requestId = command.requestId;
    m_db->writeControlResult(rejected);
}

void ControlDispatcher::onControlFinished(qint64 ctrlSignalId, int controlStep, int result)
{
    logInfo(QStringLiteral("遥控 %1 操作 %2 结果：%3")
                .arg(static_cast<qlonglong>(ctrlSignalId))
                .arg(controlStep)
                .arg(resultName(result)));
}

}  // namespace front
}  // namespace arp
