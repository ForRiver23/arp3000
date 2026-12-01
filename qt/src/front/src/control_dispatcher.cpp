#include "arp/front/control_dispatcher.h"

#include "arp/scada/records.h"
#include "arp/front/front_log.h"
#include "arp/front/port_channel.h"

#include <QtCore/QDateTime>

namespace arp {
namespace front {

namespace {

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
    , m_timer()
    , m_dispatched(0)
{
    m_timer.setInterval(kDefaultPollMs);
    connect(&m_timer, SIGNAL(timeout()), this, SLOT(onPoll()));
}

ControlDispatcher::~ControlDispatcher()
{
    m_timer.stop();
}

void ControlDispatcher::rebuildControlIndex()
{
    m_controlChannels.clear();
    for (int i = 0; i < m_channels.size(); ++i) {
        PortChannel* channel = m_channels.at(i);
        const QVector<ControlBinding>& controls = channel->config().controls;
        for (int c = 0; c < controls.size(); ++c) {
            const qint64 id = controls.at(c).ctrlSignalId;
            if (!m_controlChannels.contains(id)) {
                m_controlChannels.insert(id, channel);
            }
        }
    }
}

void ControlDispatcher::addChannel(PortChannel* channel)
{
    m_channels.append(channel);
    const QVector<ControlBinding>& controls = channel->config().controls;
    for (int c = 0; c < controls.size(); ++c) {
        const qint64 id = controls.at(c).ctrlSignalId;
        if (!m_controlChannels.contains(id)) {
            m_controlChannels.insert(id, channel);
        }
    }
    connect(channel, SIGNAL(controlFinished(qint64, int, int)), this,
            SLOT(onControlFinished(qint64, int, int)));
}

void ControlDispatcher::removeChannel(PortChannel* channel)
{
    m_channels.removeAll(channel);
    disconnect(channel, nullptr, this, nullptr);
    rebuildControlIndex();
}

void ControlDispatcher::start()
{
    if (m_db != nullptr && !m_channels.isEmpty()) {
        // 激活前清掉下行队列里可能残留的历史命令（如主备切换或重连前遗留），防止激活瞬间误下发旧遥控，
        // 同时逐条回写 Rejected 结论，避免 scada 与人机干等到 OPERTIMEOUT。
        rtdb::CommandValue stale = rtdb::CommandValue::empty();
        int dropped = 0;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        while (m_db->popControlDown(&stale)) {
            ++dropped;
            rtdb::ControlResult rejected = rtdb::ControlResult::empty();
            rejected.CTRLSIGNALID = stale.CTRLSIGNALID;
            rejected.controlStep = stale.controlStep;
            rejected.resultCode = arp::scada::control_result::Rejected;
            rejected.CURRENTTIMETAG = now;
            m_db->writeControlResult(rejected);
        }
        if (dropped > 0) {
            logInfo(QStringLiteral("遥控分发启动前已清空并拒绝 %1 条历史残留的下行命令").arg(dropped));
        }
    }
    m_timer.start();
}

void ControlDispatcher::stop()
{
    m_timer.stop();
}

int ControlDispatcher::dispatchedCount() const
{
    return m_dispatched;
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
    while (m_db->popControlDown(&command)) {
        if (m_db->redundantMode() && m_db->effectiveNodeRole() != rtdb::NodeRoleMaster) {
            rtdb::ControlResult rejected = rtdb::ControlResult::empty();
            rejected.CTRLSIGNALID = command.CTRLSIGNALID;
            rejected.controlStep = command.controlStep;
            rejected.resultCode = arp::scada::control_result::Rejected;
            rejected.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
            m_db->writeControlResult(rejected);
            break;
        }
        dispatch(command);
    }
}

void ControlDispatcher::dispatch(const rtdb::CommandValue& command)
{
    PortChannel* channel = m_controlChannels.value(command.CTRLSIGNALID, nullptr);
    const ControlBinding* binding =
        channel != nullptr ? channel->findControl(command.CTRLSIGNALID) : nullptr;
    if (channel != nullptr && binding != nullptr) {
        ++m_dispatched;
        if (!channel->handleCommand(*binding, command)) {
            logError(QStringLiteral("遥控 %1 的端口不支持该控制类型")
                         .arg(static_cast<qlonglong>(command.CTRLSIGNALID)));
            rtdb::ControlResult rejected = rtdb::ControlResult();
            rejected.CTRLSIGNALID = command.CTRLSIGNALID;
            rejected.controlStep = command.controlStep;
            rejected.resultCode = arp::scada::control_result::Rejected;
            rejected.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
            m_db->writeControlResult(rejected);
        }
        return;
    }
    logError(QStringLiteral("遥控 %1 没有对应的端口，已拒绝")
                 .arg(static_cast<qlonglong>(command.CTRLSIGNALID)));
    rtdb::ControlResult rejected = rtdb::ControlResult();
    rejected.CTRLSIGNALID = command.CTRLSIGNALID;
    rejected.controlStep = command.controlStep;
    rejected.resultCode = arp::scada::control_result::Rejected;
    rejected.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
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
