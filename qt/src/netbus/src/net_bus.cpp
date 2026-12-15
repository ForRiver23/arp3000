#include "arp/netbus/net_bus.h"

#include "dedup_window.h"
#include "dual_net.h"
#include "frame_codec.h"
#include "memory_bus.h"
#include "net_transport.h"

#include <QDateTime>
#include <QHostAddress>
#include <QMutex>
#include <QMutexLocker>
#include <QPointer>
#include <QThread>
#include <QTimer>

namespace arp {
namespace netbus {

namespace {

const int kProcessNameLimit = 128;
// 发送序号以启动时刻（毫秒）为基数，左移 16 位，给每毫秒留出 65536 个序号。
// 发送端重启后新序号整体大于旧序号，接收端去重窗口不会把新报文当成重复。
const int kSequenceEpochShift = 16;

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

// 地址必须能解析，端口必须在有效范围内，否则这个平面打不开。
bool addressUsable(const PlaneAddress& address) {
    QHostAddress local;
    QHostAddress peer;
    if (!local.setAddress(address.localAddress) || !peer.setAddress(address.peerAddress)) {
        return false;
    }
    return address.localPort > 0 && address.localPort <= 65535 && address.peerPort > 0 &&
           address.peerPort <= 65535;
}

int busSlotOf(BusKind kind) {
    if (kind == kBusTcp) {
        return 0;
    }
    if (kind == kBusUdp) {
        return 1;
    }
    return -1;
}

int planeSlotOf(NetPlane plane) {
    if (plane == kNetA) {
        return 0;
    }
    if (plane == kNetB) {
        return 1;
    }
    return -1;
}

NetPlane planeOfSlot(int slot) {
    return slot == 0 ? kNetA : kNetB;
}

bool layoutEnablesPlane(NetLayout layout, NetPlane plane) {
    if (plane == kNetA) {
        return layout != kNetLayoutSingleB;
    }
    if (plane == kNetB) {
        return layout != kNetLayoutSingleA;
    }
    return false;
}

}  // namespace

class NetBus::Impl : public TransportListener {
public:
    // 互斥锁用递归锁：套接字回调可能在持锁的 NetBus 调用里同步触发（例如拔出平面）。
    Impl()
        : mutex(QMutex::Recursive)
        , management(kBusManagement)
        , tcp(kBusTcp)
        , udp(kBusUdp)
        , transport(0)
        , transportThread(0) {
        tcp.bind(&dual);
        udp.bind(&dual);
        planeOpen[0] = false;
        planeOpen[1] = false;
        nextSeq[0] = 0;
        nextSeq[1] = 0;
    }

    ~Impl() {
        teardownTransport();
    }

    mutable QMutex mutex;
    DualNetPath dual;
    MemoryBus management;
    MemoryBus tcp;
    MemoryBus udp;
    NetTransport* transport;
    QThread* transportThread;
    TransportParams params;
    bool planeOpen[2];
    quint64 nextSeq[2];
    DedupWindow dedup[2];
    LinkCounters counters[2][2];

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

    // 平面故障的唯一入口。超时、套接字断开、人工切网都走这里：更新链路状态，
    // 再把排队在故障平面上的报文搬到存活平面。
    bool faultLink(BusKind kind, NetPlane plane, bool pinned) {
        if (!dual.faultLink(kind, plane, pinned)) {
            return false;
        }
        MemoryBus* channel = bus(kind);
        if (channel != 0) {
            channel->migrateOff(plane);
        }
        return true;
    }

    // 推进一次保活计数。超时的平面走 faultLink，与人工切网同一条路径。
    int keepaliveTick(BusKind kind) {
        const NetPlane planes[2] = {kNetA, kNetB};
        int failed = 0;
        for (int i = 0; i < 2; ++i) {
            if (dual.missTick(kind, planes[i]) && faultLink(kind, planes[i], false)) {
                ++failed;
            }
        }
        return failed;
    }

    // 平面是否应当打开：单双网布局允许，且配置了地址。
    bool planeWanted(NetPlane plane) const {
        const int index = planeSlotOf(plane);
        return index >= 0 && dual.layoutEnables(plane) && params.planes[index].configured;
    }

    void setOutboundOf(NetPlane plane, bool up) {
        dual.setOutbound(kBusTcp, plane, up);
        dual.setOutbound(kBusUdp, plane, up);
    }

    bool startTransport(const TransportParams& config) {
        if (transport != 0) {
            return false;
        }
        if (config.heartbeatMs < kHeartbeatMsMin || config.heartbeatMs > kHeartbeatMsMax) {
            return false;
        }
        // 布局要求的平面必须配了可用地址，否则整体拒绝启动，不留半开的链路。
        for (int i = 0; i < 2; ++i) {
            const NetPlane plane = planeOfSlot(i);
            if (dual.layoutEnables(plane) &&
                (!config.planes[i].configured || !addressUsable(config.planes[i]))) {
                return false;
            }
        }
        params = config;
        if (params.authSecret.isEmpty()) {
            params.authSecret = qgetenv("ARP_NETBUS_SECRET");
        }
        transport = new NetTransport(this);
        transport->setAuthSecret(params.authSecret);
        transportThread = QThread::currentThread();
        bool opened = true;
        for (int i = 0; i < 2; ++i) {
            const NetPlane plane = planeOfSlot(i);
            if (!planeWanted(plane)) {
                continue;
            }
            // 出站未连通前不发报文。连通之后由传输层回调把状态改成可用。
            setOutboundOf(plane, false);
            planeOpen[i] = transport->openPlane(plane, params.planes[i]);
            if (!planeOpen[i]) {
                opened = false;
            }
        }
        if (!opened) {
            teardownTransport();
            return false;
        }
        transport->startTimer(params.heartbeatMs);
        const quint64 epoch = static_cast<quint64>(QDateTime::currentMSecsSinceEpoch())
                              << kSequenceEpochShift;
        nextSeq[0] = epoch;
        nextSeq[1] = epoch;
        return true;
    }

    void teardownTransport() {
        if (transport == 0) {
            return;
        }
        transport->stop();
        delete transport;
        transport = 0;
        transportThread = 0;
        planeOpen[0] = false;
        planeOpen[1] = false;
        dual.clearOutbound();
    }

    // 物理拔插一个平面。拔出时链路立即故障，并把排队报文搬走；插回后等连通与对端帧再恢复。
    bool setPlaneOpen(NetPlane plane, bool on) {
        const int index = planeSlotOf(plane);
        if (transport == 0 || index < 0) {
            return false;
        }
        if (!on) {
            transport->closePlane(plane);
            planeOpen[index] = false;
            setOutboundOf(plane, false);
            faultLink(kBusTcp, plane, false);
            faultLink(kBusUdp, plane, false);
            return true;
        }
        if (!planeWanted(plane)) {
            return false;
        }
        setOutboundOf(plane, false);
        if (!transport->openPlane(plane, params.planes[index])) {
            return false;
        }
        planeOpen[index] = true;
        return true;
    }

    // 单双网布局改动后，同步打开或关闭对应平面的套接字。
    bool applyLayoutToTransport() {
        if (transport == 0) {
            return true;
        }
        bool ok = true;
        for (int i = 0; i < 2; ++i) {
            const NetPlane plane = planeOfSlot(i);
            const bool want = planeWanted(plane);
            if (want == planeOpen[i]) {
                continue;
            }
            if (!setPlaneOpen(plane, want)) {
                ok = false;
            }
        }
        return ok;
    }

    // 真实传输下的发送：每个存活平面各写一份，序号相同，接收端去重。
    // 非传输线程调用时通过事件队列切回传输线程操作底层套接字，遵守 Qt 套接字线程亲和性契约。
    bool wireSend(BusKind kind, const Message& message, bool highPriority) {
        const int busSlot = busSlotOf(kind);
        MemoryBus* channel = bus(kind);
        if (transport == 0 || busSlot < 0 || channel == 0) {
            return false;
        }
        if (!channel->isRegistered(message.fromProcess) ||
            !channel->isRegistered(message.toProcess)) {
            return false;
        }
        QByteArray body;
        if (!FrameCodec::encodeBody(message, &body)) {
            return false;
        }
        const quint64 sequence = ++nextSeq[busSlot];
        bool useA = false;
        bool useB = false;
        dual.sendMask(kind, &useA, &useB, highPriority);
        const bool use[2] = {useA, useB};
        const bool sameThread = (transportThread == 0 || QThread::currentThread() == transportThread);
        bool sent = false;
        for (int i = 0; i < 2; ++i) {
            if (!use[i]) {
                continue;
            }
            const NetPlane plane = planeOfSlot(i);
            const QByteArray frame =
                FrameCodec::encodeFrame(plane, false, sequence, body, params.authSecret);
            if (sameThread) {
                if (transport->send(kind, plane, frame, highPriority)) {
                    counters[busSlot][i].sent += 1;
                    sent = true;
                }
            } else {
                QPointer<NetTransport> target(transport);
                QTimer::singleShot(0, transport, [this, target, kind, plane, busSlot, i, frame, highPriority]() {
                    QMutexLocker locker(&mutex);
                    if (target.isNull() || transport != target.data()) {
                        return;
                    }
                    if (target->send(kind, plane, frame, highPriority)) {
                        counters[busSlot][i].sent += 1;
                    }
                });
                sent = true;
            }
        }
        return sent;
    }

    // TransportListener
    void onTransportFrame(BusKind kind, NetPlane plane, const Frame& frame) override {
        QMutexLocker locker(&mutex);
        const int busSlot = busSlotOf(kind);
        const int planeSlot = planeSlotOf(plane);
        if (busSlot < 0 || planeSlot < 0) {
            return;
        }
        // 收到任何帧（含心跳）都算对端在该平面上活着；若因此从双面故障恢复，把另一故障面残留报文迁来。
        if (dual.noteHeard(kind, plane)) {
            MemoryBus* recoveredChannel = bus(kind);
            if (recoveredChannel != 0) {
                recoveredChannel->migrateOff((plane == kNetA) ? kNetB : kNetA);
            }
        }
        if (frame.heartbeat) {
            return;
        }
        // 若该总线仍有其他健康平面，或本平面被人工切网钉住，则禁止本平面写入去重窗与收件箱，
        // 防止故障平面抢先污染去重窗口而把健康平面后到的合法副本吞掉；
        // 若双平面均因出站受阻而无健康平面（例如单向阻断），允许非人工钉住的入站帧继续上交，
        // 以便上层主备心跳持续识别单向链路并主动降备防脑裂。
        if (!dual.busPlaneUp(kind, plane) && (dual.linkUp(kind) || dual.isPinned(kind, plane))) {
            return;
        }
        counters[busSlot][planeSlot].received += 1;
        Message message;
        if (!FrameCodec::decodeBody(frame.body, &message) || !endpointUsable(message.endpoint)) {
            return;
        }
        MemoryBus* channel = bus(kind);
        if (channel == 0 || !channel->canDeliverWire(plane, message.toProcess)) {
            return;
        }
        // 确认目标已登记且收件箱可投递后再记入去重窗口：A、B 两份中先到的交付，后到的丢弃。
        if (!dedup[busSlot].accept(frame.sequence)) {
            counters[busSlot][planeSlot].duplicates += 1;
            return;
        }
        message.bus = kind;
        message.sequence = frame.sequence;
        channel->deliverWire(plane, message);
    }

    void onTransportOutbound(BusKind kind, NetPlane plane, bool up) override {
        QMutexLocker locker(&mutex);
        if (up) {
            if (dual.setOutbound(kind, plane, true)) {
                MemoryBus* recoveredChannel = bus(kind);
                if (recoveredChannel != 0) {
                    recoveredChannel->migrateOff((plane == kNetA) ? kNetB : kNetA);
                }
            }
            return;
        }
        dual.setOutbound(kind, plane, false);
        faultLink(kind, plane, false);
    }

    void onKeepaliveTick(BusKind kind) override {
        QMutexLocker locker(&mutex);
        keepaliveTick(kind);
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
    // 传输已启动时，布局要打开的平面必须已有可用地址。先查后改，不留布局与套接字不一致的状态。
    if (impl_->transport != 0) {
        for (int i = 0; i < 2; ++i) {
            const NetPlane plane = planeOfSlot(i);
            const PlaneAddress& address = impl_->params.planes[i];
            if (layoutEnablesPlane(layout, plane) &&
                (!address.configured || !addressUsable(address))) {
                return false;
            }
        }
    }
    if (!impl_->dual.setLayout(layout)) {
        return false;
    }
    impl_->migrateDownPlanes();
    return impl_->applyLayoutToTransport();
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
    if (impl_->dual.noteHeard(bus, plane)) {
        MemoryBus* channel = impl_->bus(bus);
        if (channel != 0) {
            channel->migrateOff((plane == kNetA) ? kNetB : kNetA);
        }
    }
    return impl_->dual.busPlaneUp(bus, plane);
}

int NetBus::tickKeepalive(BusKind bus) {
    if (impl_ == 0) {
        return 0;
    }
    QMutexLocker locker(&impl_->mutex);
    if (impl_->transport != 0) {
        return 0;
    }
    return impl_->keepaliveTick(bus);
}

bool NetBus::failNet(NetPlane plane) {
    if (impl_ == 0) {
        return false;
    }
    QMutexLocker locker(&impl_->mutex);
    const bool tcpChanged = impl_->faultLink(kBusTcp, plane, true);
    const bool udpChanged = impl_->faultLink(kBusUdp, plane, true);
    // 即使该平面先前已因传输故障置 fault，也确保残留队列搬迁到存活平面。
    impl_->tcp.migrateOff(plane);
    impl_->udp.migrateOff(plane);
    return tcpChanged || udpChanged;
}

bool NetBus::recoverNet(NetPlane plane) {
    if (impl_ == 0) {
        return false;
    }
    QMutexLocker locker(&impl_->mutex);
    const bool changed = impl_->dual.recoverPlane(plane);
    if (changed) {
        impl_->migrateDownPlanes();
    }
    return changed;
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

bool NetBus::startTransport(const TransportParams& params) {
    if (impl_ == 0) {
        return false;
    }
    QMutexLocker locker(&impl_->mutex);
    return impl_->startTransport(params);
}

void NetBus::stopTransport() {
    if (impl_ == 0) {
        return;
    }
    QMutexLocker locker(&impl_->mutex);
    impl_->teardownTransport();
}

bool NetBus::transportRunning() const {
    if (impl_ == 0) {
        return false;
    }
    QMutexLocker locker(&impl_->mutex);
    return impl_->transport != 0;
}

bool NetBus::disconnectPlane(NetPlane plane) {
    if (impl_ == 0) {
        return false;
    }
    QMutexLocker locker(&impl_->mutex);
    return impl_->setPlaneOpen(plane, false);
}

bool NetBus::connectPlane(NetPlane plane) {
    if (impl_ == 0) {
        return false;
    }
    QMutexLocker locker(&impl_->mutex);
    return impl_->setPlaneOpen(plane, true);
}

bool NetBus::transportConnected(BusKind bus, NetPlane plane) const {
    if (impl_ == 0) {
        return false;
    }
    QMutexLocker locker(&impl_->mutex);
    return impl_->transport != 0 && impl_->transport->outboundUp(bus, plane);
}

LinkCounters NetBus::linkCounters(BusKind bus, NetPlane plane) const {
    LinkCounters out;
    const int busSlot = busSlotOf(bus);
    const int planeSlot = planeSlotOf(plane);
    if (impl_ == 0 || busSlot < 0 || planeSlot < 0) {
        return out;
    }
    QMutexLocker locker(&impl_->mutex);
    return impl_->counters[busSlot][planeSlot];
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
    // 管理总线不走网络；TCP、UDP 在传输启动后走真实套接字。
    if (bus == kBusManagement || impl_->transport == 0) {
        return channel->send(message);
    }
    return impl_->wireSend(bus, message, false);
}

bool NetBus::sendPriority(const QString& fromProcess,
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
    if (bus == kBusManagement || impl_->transport == 0) {
        return channel->send(message);
    }
    return impl_->wireSend(bus, message, true);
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
