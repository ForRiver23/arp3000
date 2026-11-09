#include "arp/netbus/net_bus.h"

#include "dual_net.h"
#include "memory_bus.h"

#include <QMutex>
#include <QMutexLocker>

namespace arp {
namespace netbus {

namespace {

const int kProcessNameLimit = 128;

const char* kRequiredFields[] = {
    "NODEIP1",
    "NODEIP2",
    "PARANETADDR",
    "PARANETADDRB",
    "BOUNDNET",
    "IFUSEFLOATIP",
    "PARANETMASK",
    "PARANETGATE",
    "PARANETPORT",
    "IPA",
    "IPB",
    "PORTA",
    "PORTB",
    "BDOUBLENET",
    "DOUBLENET",
    "CARD1STATUS",
    "CARD2STATUS",
    "ACHANNELUSINGYXID",
    "BCHANNELUSINGYXID",
    "NETMODE",
    "ANETYXID",
    "BNETYXID",
    "HOSTSLAVEPROP",
    "MAINSLAVESTATUS",
    0
};

bool isProcessName(const QString& name) {
    if (name.isEmpty() || name.size() > kProcessNameLimit) {
        return false;
    }
    for (int i = 0; i < name.size(); ++i) {
        const QChar ch = name.at(i);
        if (ch.unicode() > 127) {
            return false;
        }
        const char ascii = static_cast<char>(ch.unicode());
        const bool letter = (ascii >= 'A' && ascii <= 'Z') || (ascii >= 'a' && ascii <= 'z');
        const bool digit = ascii >= '0' && ascii <= '9';
        const bool mark = ascii == '_' || ascii == '-';
        if (!letter && !digit && !mark) {
            return false;
        }
    }
    return true;
}

bool endpointUsable(const NodeEndpoint& endpoint) {
    const QStringList names = endpoint.fieldNames();
    if (names.isEmpty()) {
        return false;
    }
    for (int i = 0; i < names.size(); ++i) {
        const QString name = names.at(i);
        if (!NodeEndpoint::isKnownField(name)) {
            return false;
        }
        if (endpoint.token(name) != name) {
            return false;
        }
    }
    for (int i = 0; kRequiredFields[i] != 0; ++i) {
        const QString required = QString::fromLatin1(kRequiredFields[i]);
        if (!endpoint.contains(required) || endpoint.token(required) != required) {
            return false;
        }
    }
    return true;
}

}  // namespace

class NetBus::Impl {
public:
    mutable QMutex mutex;
    DualNetPath dual;
    MemoryBus management;
    MemoryBus tcp;
    MemoryBus udp;

    Impl()
        : management(kBusManagement)
        , tcp(kBusTcp)
        , udp(kBusUdp) {
        tcp.bind(&dual);
        udp.bind(&dual);
    }

    MemoryBus* bus(BusKind kind) {
        if (kind == kBusManagement) {
            return &management;
        }
        if (kind == kBusTcp) {
            return &tcp;
        }
        if (kind == kBusUdp) {
            return &udp;
        }
        return 0;
    }

    const MemoryBus* bus(BusKind kind) const {
        if (kind == kBusManagement) {
            return &management;
        }
        if (kind == kBusTcp) {
            return &tcp;
        }
        if (kind == kBusUdp) {
            return &udp;
        }
        return 0;
    }

    void migrateDownPlanes() {
        tcp.migrateOff(kNetA);
        tcp.migrateOff(kNetB);
        udp.migrateOff(kNetA);
        udp.migrateOff(kNetB);
    }
};

NetBus::NetBus()
    : impl_(new Impl) {
    // 启动关系：先 netbusmng、nb_tcp、nb_udp，再由实时库拉起业务。
    // DualNetPath 构造时已经让 nb_tcp、nb_udp 的 A/B 双通道建连。
    registerProcess(QString::fromLatin1(busOwnerProcess(kBusManagement)), kBusManagement);
    registerProcess(QString::fromLatin1(busOwnerProcess(kBusTcp)), kBusTcp);
    registerProcess(QString::fromLatin1(busOwnerProcess(kBusUdp)), kBusUdp);
}

NetBus::~NetBus() {
    delete impl_;
    impl_ = 0;
}

int NetBus::keepaliveMissLimit() {
    return DualNetPath::keepaliveMissLimit();
}

bool NetBus::registerProcess(const QString& processName, BusKind bus) {
    if (impl_ == 0 || !isProcessName(processName)) {
        return false;
    }
    QMutexLocker locker(&impl_->mutex);
    MemoryBus* channel = impl_->bus(bus);
    if (channel == 0) {
        return false;
    }
    return channel->registerProcess(processName);
}

bool NetBus::unregisterProcess(const QString& processName, BusKind bus) {
    if (impl_ == 0 || !isProcessName(processName)) {
        return false;
    }
    QMutexLocker locker(&impl_->mutex);
    MemoryBus* channel = impl_->bus(bus);
    if (channel == 0) {
        return false;
    }
    return channel->unregisterProcess(processName);
}

bool NetBus::isRegistered(const QString& processName, BusKind bus) const {
    if (impl_ == 0 || !isProcessName(processName)) {
        return false;
    }
    QMutexLocker locker(&impl_->mutex);
    const MemoryBus* channel = impl_->bus(bus);
    if (channel == 0) {
        return false;
    }
    return channel->isRegistered(processName);
}

void NetBus::setStandbyRole(int hostSlaveProp, int mainSlaveStatus) {
    if (impl_ == 0) {
        return;
    }
    QMutexLocker locker(&impl_->mutex);
    impl_->dual.setRole(hostSlaveProp, mainSlaveStatus);
}

NetLayout NetBus::layout() const {
    if (impl_ == 0) {
        return kNetLayoutDual;
    }
    QMutexLocker locker(&impl_->mutex);
    return impl_->dual.layout();
}

bool NetBus::setLayout(NetLayout layout) {
    if (impl_ == 0) {
        return false;
    }
    QMutexLocker locker(&impl_->mutex);
    if (!impl_->dual.setLayout(layout)) {
        return false;
    }
    impl_->migrateDownPlanes();
    return true;
}

bool NetBus::setUseFloatIp(int value) {
    if (impl_ == 0) {
        return false;
    }
    QMutexLocker locker(&impl_->mutex);
    return impl_->dual.setUseFloatIp(value);
}

bool NetBus::keepalive(BusKind bus, NetPlane plane) {
    if (impl_ == 0) {
        return false;
    }
    QMutexLocker locker(&impl_->mutex);
    return impl_->dual.keepalive(bus, plane);
}

int NetBus::tickKeepalive(BusKind bus) {
    if (impl_ == 0) {
        return 0;
    }
    QMutexLocker locker(&impl_->mutex);
    const int failed = impl_->dual.tick(bus);
    MemoryBus* channel = impl_->bus(bus);
    if (channel != 0) {
        channel->migrateOff(kNetA);
        channel->migrateOff(kNetB);
    }
    return failed;
}

bool NetBus::failNet(NetPlane plane) {
    if (impl_ == 0) {
        return false;
    }
    QMutexLocker locker(&impl_->mutex);
    if (!impl_->dual.failPlane(plane)) {
        return false;
    }
    impl_->migrateDownPlanes();
    return true;
}

bool NetBus::recoverNet(NetPlane plane) {
    if (impl_ == 0) {
        return false;
    }
    QMutexLocker locker(&impl_->mutex);
    return impl_->dual.recoverPlane(plane);
}

bool NetBus::planeUp(BusKind bus, NetPlane plane) const {
    if (impl_ == 0) {
        return false;
    }
    QMutexLocker locker(&impl_->mutex);
    return impl_->dual.busPlaneUp(bus, plane);
}

bool NetBus::linkUp(BusKind bus) const {
    if (impl_ == 0) {
        return false;
    }
    QMutexLocker locker(&impl_->mutex);
    return impl_->dual.linkUp(bus);
}

DualNetStatus NetBus::status() const {
    if (impl_ == 0) {
        return DualNetStatus();
    }
    QMutexLocker locker(&impl_->mutex);
    return impl_->dual.status();
}

bool NetBus::roleAgreesWithDualNet() const {
    if (impl_ == 0) {
        return false;
    }
    QMutexLocker locker(&impl_->mutex);
    return impl_->dual.agrees();
}

bool NetBus::send(const QString& fromProcess,
                  const QString& toProcess,
                  BusKind bus,
                  const NodeEndpoint& endpoint,
                  const QByteArray& payload) {
    if (impl_ == 0 || !isProcessName(fromProcess) || !isProcessName(toProcess)) {
        return false;
    }
    if (!endpointUsable(endpoint)) {
        return false;
    }
    QMutexLocker locker(&impl_->mutex);
    MemoryBus* channel = impl_->bus(bus);
    if (channel == 0) {
        return false;
    }
    Message message;
    message.fromProcess = fromProcess;
    message.toProcess = toProcess;
    message.bus = bus;
    message.endpoint = endpoint;
    message.payload = payload;
    return channel->send(message);
}

bool NetBus::receive(const QString& processName, BusKind bus, Message* message) {
    if (impl_ == 0 || message == 0 || !isProcessName(processName)) {
        return false;
    }
    QMutexLocker locker(&impl_->mutex);
    MemoryBus* channel = impl_->bus(bus);
    if (channel == 0) {
        return false;
    }
    return channel->receive(processName, message);
}

bool NetBus::receive(const QString& processName, Message* message) {
    if (impl_ == 0 || message == 0 || !isProcessName(processName)) {
        return false;
    }
    QMutexLocker locker(&impl_->mutex);
    MemoryBus* management = impl_->bus(kBusManagement);
    if (management != 0 && management->receive(processName, message)) {
        return true;
    }
    MemoryBus* tcp = impl_->bus(kBusTcp);
    if (tcp != 0 && tcp->receive(processName, message)) {
        return true;
    }
    MemoryBus* udp = impl_->bus(kBusUdp);
    if (udp != 0 && udp->receive(processName, message)) {
        return true;
    }
    return false;
}

int NetBus::pending(BusKind bus, NetPlane plane, const QString& processName) const {
    if (impl_ == 0 || !isProcessName(processName)) {
        return 0;
    }
    QMutexLocker locker(&impl_->mutex);
    const MemoryBus* channel = impl_->bus(bus);
    if (channel == 0) {
        return 0;
    }
    return channel->pending(plane, processName);
}

}  // namespace netbus
}  // namespace arp
