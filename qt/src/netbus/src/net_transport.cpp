#include "net_transport.h"

#include <QTimer>

namespace arp {
namespace netbus {

NetTransport::NetTransport(TransportListener* listener)
    : QObject(0)
    , m_listener(listener)
    , m_timer(new QTimer(this))
    , m_stopped(false) {
    for (int bus = 0; bus < 2; ++bus) {
        for (int plane = 0; plane < 2; ++plane) {
            const BusKind kind = (bus == 0) ? kBusTcp : kBusUdp;
            const NetPlane current = (plane == 0) ? kNetA : kNetB;
            m_links[bus][plane] = new PlaneLink(kind, current, this);
        }
    }
    QObject::connect(m_timer, &QTimer::timeout, m_timer, [this]() { onTick(); });
}

NetTransport::~NetTransport() {
    stop();
    delete m_timer;
    m_timer = 0;
    for (int bus = 0; bus < 2; ++bus) {
        for (int plane = 0; plane < 2; ++plane) {
            delete m_links[bus][plane];
            m_links[bus][plane] = 0;
        }
    }
}

int NetTransport::busIndex(BusKind bus) {
    if (bus == kBusTcp) {
        return 0;
    }
    if (bus == kBusUdp) {
        return 1;
    }
    return -1;
}

int NetTransport::planeIndex(NetPlane plane) {
    if (plane == kNetA) {
        return 0;
    }
    if (plane == kNetB) {
        return 1;
    }
    return -1;
}

PlaneLink* NetTransport::linkAt(BusKind bus, NetPlane plane) const {
    const int busSlot = busIndex(bus);
    const int planeSlot = planeIndex(plane);
    if (busSlot < 0 || planeSlot < 0) {
        return 0;
    }
    return m_links[busSlot][planeSlot];
}

bool NetTransport::openPlane(NetPlane plane, const PlaneAddress& address) {
    const int planeSlot = planeIndex(plane);
    if (planeSlot < 0) {
        return false;
    }
    bool ok = true;
    for (int bus = 0; bus < 2; ++bus) {
        m_links[bus][planeSlot]->setAuthSecret(m_authSecret);
        if (!m_links[bus][planeSlot]->open(address)) {
            ok = false;
        }
    }
    if (!ok) {
        closePlane(plane);
    }
    return ok;
}

void NetTransport::setAuthSecret(const QByteArray& secret) {
    m_authSecret = secret;
    for (int bus = 0; bus < 2; ++bus) {
        for (int plane = 0; plane < 2; ++plane) {
            if (m_links[bus][plane] != 0) {
                m_links[bus][plane]->setAuthSecret(secret);
            }
        }
    }
}

void NetTransport::closePlane(NetPlane plane) {
    const int planeSlot = planeIndex(plane);
    if (planeSlot < 0) {
        return;
    }
    for (int bus = 0; bus < 2; ++bus) {
        m_links[bus][planeSlot]->close();
    }
}

void NetTransport::startTimer(int heartbeatMs) {
    for (int bus = 0; bus < 2; ++bus) {
        for (int plane = 0; plane < 2; ++plane) {
            if (m_links[bus][plane] != 0) {
                m_links[bus][plane]->setHeartbeatMs(heartbeatMs);
            }
        }
    }
    m_timer->setInterval(heartbeatMs);
    m_timer->start();
}

void NetTransport::stop() {
    m_stopped = true;
    if (m_timer != 0) {
        m_timer->stop();
    }
    for (int bus = 0; bus < 2; ++bus) {
        for (int plane = 0; plane < 2; ++plane) {
            if (m_links[bus][plane] != 0) {
                m_links[bus][plane]->close();
            }
        }
    }
}

bool NetTransport::send(BusKind bus, NetPlane plane, const QByteArray& frame, bool highPriority) {
    PlaneLink* link = linkAt(bus, plane);
    return link != 0 && link->send(frame, highPriority);
}

bool NetTransport::outboundUp(BusKind bus, NetPlane plane) const {
    const PlaneLink* link = linkAt(bus, plane);
    return link != 0 && link->outboundUp();
}

void NetTransport::onLinkFrame(BusKind bus, NetPlane plane, const Frame& frame) {
    if (!m_stopped) {
        m_listener->onTransportFrame(bus, plane, frame);
    }
}

void NetTransport::onLinkOutbound(BusKind bus, NetPlane plane, bool up) {
    if (!m_stopped) {
        m_listener->onTransportOutbound(bus, plane, up);
    }
}

void NetTransport::onTick() {
    if (m_stopped) {
        return;
    }
    const BusKind buses[2] = {kBusTcp, kBusUdp};
    for (int i = 0; i < 2; ++i) {
        m_listener->onKeepaliveTick(buses[i]);
    }
    for (int bus = 0; bus < 2; ++bus) {
        for (int plane = 0; plane < 2; ++plane) {
            PlaneLink* link = m_links[bus][plane];
            if (!link->isOpen()) {
                continue;
            }
            link->retry();
            if (link->outboundUp()) {
                const NetPlane current = (plane == 0) ? kNetA : kNetB;
                link->send(FrameCodec::encodeFrame(current, true, 0, QByteArray(), m_authSecret),
                           true);
            }
        }
    }
}

}  // namespace netbus
}  // namespace arp
