#include "arp/front/front_monitor.h"

#include <QtCore/QDateTime>
#include <QtCore/QVector>

#include "arp/front/frame_note.h"
#include "arp/front/port_channel.h"
#include "arp/proto_debug/monitor_publisher.h"

namespace arp {
namespace front {

FrontMonitor::FrontMonitor(QObject* parent)
    : QObject(parent), m_publisher(new proto_debug::MonitorPublisher(this))
{}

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
    connect(channel, &PortChannel::trafficObserved, this,
            [this, channel](bool sent, int netSide, const QByteArray& bytes) {
                publish(channel, sent, netSide, bytes);
            });
}

void FrontMonitor::publish(const PortChannel* channel, bool sent, int netSide,
                           const QByteArray& bytes)
{
    if (m_publisher->clientCount() == 0) {
        return;
    }
    const PortConfig& config = channel->config();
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
    draft.dualNet.card1Status = channel->netSideState(protocol::NetSideA);
    draft.dualNet.card2Status = channel->netSideState(protocol::NetSideB);
    draft.dualNet.boundNet = sideB ? 2 : 1;
    draft.dualNet.ifOpened = config.port.IFOPENED;

    const QVector<QByteArray> frames = splitFrames(config.kind, bytes);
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
