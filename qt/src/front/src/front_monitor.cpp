#include "arp/front/front_monitor.h"

#include <QtCore/QDateTime>
#include <QtCore/QVector>

#include "arp/front/frame_note.h"
#include "arp/front/iec104_forward_channel.h"
#include "arp/front/port_channel.h"
#include "arp/proto_debug/monitor_publisher.h"

namespace arp {
namespace front {

namespace {

// 收发计数推送的周期：一秒一次够看，不随每帧推，免得端口状态比报文还多。
const int kCountPublishMs = 1000;

}  // namespace

FrontMonitor::FrontMonitor(QObject* parent)
    : QObject(parent),
      m_publisher(new proto_debug::MonitorPublisher(this)),
      m_ports(),
      m_countTimer()
{
    m_countTimer.setInterval(kCountPublishMs);
    connect(&m_countTimer, &QTimer::timeout, this, [this]() { publishPortChanges(); });
}

bool FrontMonitor::listen(const QString& channelName, QString* error)
{
    return m_publisher->listen(channelName, error);
}

int FrontMonitor::clientCount() const
{
    return m_publisher->clientCount();
}

void FrontMonitor::watch(PortChannel* channel)
{
    const qint64 portId = channel->config().port.PORTID;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    m_ports.addPort(portId, now);
    m_ports.noteLinkState(portId, channel->linkState(), now);
    publishPortChanges();
    if (!m_countTimer.isActive()) {
        m_countTimer.start();
    }
    connect(channel, &PortChannel::trafficObserved, this,
            [this, channel](bool sent, int netSide, const QByteArray& bytes) {
                publish(channel, sent, netSide, bytes);
            });
    connect(channel, &PortChannel::linkStateChanged, this,
            [this, portId](int state) { noteLinkState(portId, state); });
    // 通道起不来被删掉：端口还在配置里，按断开记，报文监视页照样列出它。
    connect(channel, &QObject::destroyed, this,
            [this, portId]() { noteLinkState(portId, protocol::LinkStateDown); });
}

void FrontMonitor::watch(Iec104ForwardChannel* channel)
{
    if (channel == nullptr) {
        return;
    }
    const qint64 portId = channel->config().port.PORTID;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    m_ports.addPort(portId, now);
    m_ports.noteLinkState(portId, channel->linkState(), now);
    publishPortChanges();
    if (!m_countTimer.isActive()) {
        m_countTimer.start();
    }
    connect(channel, &Iec104ForwardChannel::peerTrafficObserved, this,
            [this, channel](bool sent, int netSide, const QByteArray& bytes,
                            const QString& peerEndpoint) {
                const int linkUp = channel->linkState() == protocol::LinkStateUp ? 1 : 0;
                publishBytes(channel->config(), linkUp, -1, sent, netSide, bytes, peerEndpoint);
            });
    connect(channel, &Iec104ForwardChannel::linkStateChanged, this,
            [this, portId](int state) { noteLinkState(portId, state); });
    connect(channel, &QObject::destroyed, this,
            [this, portId]() { noteLinkState(portId, protocol::LinkStateDown); });
}

bool FrontMonitor::portStatus(qint64 portId, proto_debug::PortStatus* status) const
{
    return m_ports.status(portId, status);
}

void FrontMonitor::noteLinkState(qint64 portId, int linkState)
{
    if (m_ports.noteLinkState(portId, linkState, QDateTime::currentDateTimeUtc())) {
        publishPortChanges();
    }
}

// 没有订阅方也交给发布方：它记下每个端口最新的一份，订阅方连上时补发。
void FrontMonitor::publishPortChanges()
{
    const QVector<proto_debug::PortStatus> changed =
        m_ports.takeChanged(QDateTime::currentDateTimeUtc());
    for (int i = 0; i < changed.size(); ++i) {
        m_publisher->publishPortStatus(changed.at(i));
    }
}

void FrontMonitor::publish(const PortChannel* channel, bool sent, int netSide,
                           const QByteArray& bytes)
{
    publishBytes(channel->config(), channel->netSideState(protocol::NetSideA),
                 channel->netSideState(protocol::NetSideB), sent, netSide, bytes,
                 channel->peerEndpointForSide(netSide));
}

void FrontMonitor::publishBytes(const PortConfig& config, int card1State, int card2State,
                                bool sent, int netSide, const QByteArray& bytes,
                                const QString& peerEndpoint)
{
    // 无订阅方或全部订阅方均已积压超限时，跳过切帧解析与记录拼装，只维护收发帧计数。
    if (!m_publisher->hasWritableSubscriber()) {
        m_ports.addFrames(config.port.PORTID, sent, countFrames(config.kind, bytes));
        return;
    }
    const bool sideB = netSide == protocol::NetSideB;
    proto_debug::ObservedDraft draft;
    draft.time = QDateTime::currentDateTimeUtc();
    draft.direction = sent ? proto_debug::kDirSend : proto_debug::kDirReceive;
    draft.module = proto_debug::kModuleFrontProtocol;
    draft.endpoint.portId = config.port.PORTID;
    draft.endpoint.portLogicId = config.port.PORTLOGICID;
    // B 侧的板内端口号是 SLAVEPORTINSECTID，与 netbus 的 commInsectField 一致。
    draft.endpoint.portInSectId = sideB ? config.port.SLAVEPORTINSECTID : config.port.PORTINSECTID;
    draft.endpoint.nodeAliaId = config.port.NODEALIAID;
    draft.endpoint.protocolId = config.port.PORTPROTOCOLID;
    draft.dualNet.bDoubleNet = config.binding.bDoubleNet;
    draft.dualNet.abFlag = config.nodeAbFlag;
    draft.dualNet.card1Status = card1State;
    draft.dualNet.card2Status = card2State;
    draft.dualNet.boundNet = sideB ? 2 : 1;
    draft.dualNet.ifOpened = config.port.IFOPENED;
    draft.peerEndpoint = peerEndpoint;

    const QVector<QByteArray> frames = splitFrames(config.kind, bytes);
    m_ports.addFrames(config.port.PORTID, sent, frames.size());
    for (int i = 0; i < frames.size(); ++i) {
        const FrameNote note = describeFrame(config.kind, frames.at(i), sent);
        draft.raw = frames.at(i);
        draft.category = note.category;
        draft.briefParse = note.brief;
        draft.parseOk = note.parsed;
        m_publisher->publish(proto_debug::sealObserved(draft));
    }
}

}  // namespace front
}  // namespace arp
