#include "memory_bus.h"

#include "dual_net.h"

#include <QList>

namespace arp {
namespace netbus {

namespace {

const int kInboxCapacity = 4096;

void tagPlane(Message* message, NetPlane plane) {
    message->dataPlane = true;
    message->plane = plane;
    message->addressField = QString::fromLatin1(nodeAddressField(plane));
    message->portAddressField = QString::fromLatin1(portAddressField(plane));
    message->unitAddressField = QString::fromLatin1(unitAddressField(plane));
    message->unitPortFieldName = QString::fromLatin1(unitPortField(plane));
    message->unitInsectFieldName = QString::fromLatin1(unitInsectField(plane));
    message->commInsectFieldName = QString::fromLatin1(commInsectField(plane));
    message->bindField = QString::fromLatin1(boundNetFieldName());
}

}  // namespace

MemoryBus::MemoryBus(BusKind kind)
    : kind_(kind)
    , dual_(0)
    , nextSeq_(0) {
}

void MemoryBus::bind(const DualNetPath* dual) {
    dual_ = dual;
}

bool MemoryBus::registerProcess(const QString& processName) {
    if (processName.isEmpty()) {
        return false;
    }
    processes_.insert(processName);
    return true;
}

bool MemoryBus::unregisterProcess(const QString& processName) {
    if (!processes_.contains(processName)) {
        return false;
    }
    processes_.remove(processName);
    queue_[0].remove(processName);
    queue_[1].remove(processName);
    return true;
}

bool MemoryBus::isRegistered(const QString& processName) const {
    return processes_.contains(processName);
}

int MemoryBus::planeSlot(NetPlane plane) const {
    if (plane == kNetA) {
        return 0;
    }
    if (plane == kNetB) {
        return 1;
    }
    return -1;
}

int MemoryBus::depth(int slot, const QString& processName) const {
    return queue_[slot].value(processName).size();
}

bool MemoryBus::containsSeq(int slot,
                            const QString& processName,
                            unsigned long long sequence) const {
    const QQueue<Message> pending = queue_[slot].value(processName);
    for (int i = 0; i < pending.size(); ++i) {
        if (pending.at(i).sequence == sequence) {
            return true;
        }
    }
    return false;
}

void MemoryBus::enqueueExisting(int slot, const QString& processName, const Message& message) {
    QHash<QString, QQueue<Message>>::iterator it = queue_[slot].find(processName);
    if (it == queue_[slot].end()) {
        QQueue<Message> created;
        created.enqueue(message);
        queue_[slot].insert(processName, created);
        return;
    }
    it.value().enqueue(message);
}

void MemoryBus::enqueueCopy(int slot,
                            NetPlane plane,
                            const Message& message,
                            unsigned long long sequence) {
    Message copy = message;
    copy.sequence = sequence;
    tagPlane(&copy, plane);
    enqueueExisting(slot, copy.toProcess, copy);
}

bool MemoryBus::dequeue(int slot, const QString& processName, Message* message) {
    QHash<QString, QQueue<Message>>::iterator it = queue_[slot].find(processName);
    if (it == queue_[slot].end() || it.value().isEmpty()) {
        return false;
    }
    *message = it.value().dequeue();
    return true;
}

void MemoryBus::dropSeq(int slot, const QString& processName, unsigned long long sequence) {
    QHash<QString, QQueue<Message>>::iterator it = queue_[slot].find(processName);
    if (it == queue_[slot].end()) {
        return;
    }
    QQueue<Message>& pending = it.value();
    for (int i = 0; i < pending.size(); ++i) {
        if (pending.at(i).sequence == sequence) {
            pending.removeAt(i);
            return;
        }
    }
}

bool MemoryBus::send(const Message& message) {
    if (message.bus != kind_) {
        return false;
    }
    if (message.fromProcess.isEmpty() || message.toProcess.isEmpty()) {
        return false;
    }
    if (!processes_.contains(message.fromProcess) || !processes_.contains(message.toProcess)) {
        return false;
    }

    if (kind_ == kBusManagement) {
        if (depth(0, message.toProcess) >= kInboxCapacity) {
            return false;
        }
        Message copy = message;
        copy.dataPlane = false;
        copy.plane = kNetA;
        copy.addressField.clear();
        copy.portAddressField.clear();
        copy.unitAddressField.clear();
        copy.unitPortFieldName.clear();
        copy.unitInsectFieldName.clear();
        copy.commInsectFieldName.clear();
        copy.bindField.clear();
        ++nextSeq_;
        copy.sequence = nextSeq_;
        enqueueExisting(0, copy.toProcess, copy);
        return true;
    }

    if (dual_ == 0) {
        return false;
    }
    bool useA = false;
    bool useB = false;
    dual_->sendMask(kind_, &useA, &useB);
    if (!useA && !useB) {
        return false;
    }
    if (useA && depth(0, message.toProcess) >= kInboxCapacity) {
        return false;
    }
    if (useB && depth(1, message.toProcess) >= kInboxCapacity) {
        return false;
    }
    ++nextSeq_;
    if (useA) {
        enqueueCopy(0, kNetA, message, nextSeq_);
    }
    if (useB) {
        enqueueCopy(1, kNetB, message, nextSeq_);
    }
    return true;
}

bool MemoryBus::canDeliverWire(NetPlane plane, const QString& toProcess) const {
    const int slot = planeSlot(plane);
    if (slot < 0 || toProcess.isEmpty()) {
        return false;
    }
    if (!processes_.contains(toProcess)) {
        return false;
    }
    return depth(slot, toProcess) < kInboxCapacity;
}

bool MemoryBus::deliverWire(NetPlane plane, const Message& message) {
    const int slot = planeSlot(plane);
    if (slot < 0 || message.toProcess.isEmpty()) {
        return false;
    }
    // 接收端只投递给本机已登记的进程，未登记的报文直接丢弃。
    if (!processes_.contains(message.toProcess)) {
        return false;
    }
    if (depth(slot, message.toProcess) >= kInboxCapacity) {
        return false;
    }
    enqueueCopy(slot, plane, message, message.sequence);
    return true;
}

bool MemoryBus::receive(const QString& processName, Message* message) {
    if (message == 0 || processName.isEmpty()) {
        return false;
    }
    if (kind_ == kBusManagement) {
        return dequeue(0, processName, message);
    }
    if (dual_ == 0) {
        return false;
    }
    // 接收优先看逻辑健康平面；双平面均因出站断开或保活超时判故障时，允许取出未人工钉住且
    // 当前布局启用的平面收件箱里已交付的入站报文（例如单向链路阻断下的防脑裂主备心跳）。
    bool useA = dual_->busPlaneUp(kind_, kNetA);
    bool useB = dual_->busPlaneUp(kind_, kNetB);
    if (!useA && !useB) {
        useA = dual_->layoutEnables(kNetA) && !dual_->isPinned(kind_, kNetA);
        useB = dual_->layoutEnables(kNetB) && !dual_->isPinned(kind_, kNetB);
    }
    const bool hasA = useA && depth(0, processName) > 0;
    const bool hasB = useB && depth(1, processName) > 0;
    if (hasA && hasB) {
        const unsigned long long seqA = queue_[0].value(processName).head().sequence;
        const unsigned long long seqB = queue_[1].value(processName).head().sequence;
        const int first = (seqB < seqA) ? 1 : 0;
        const int second = 1 - first;
        if (dequeue(first, processName, message)) {
            dropSeq(second, processName, message->sequence);
            return true;
        }
    }
    if (hasA && dequeue(0, processName, message)) {
        dropSeq(1, processName, message->sequence);
        return true;
    }
    if (hasB && dequeue(1, processName, message)) {
        dropSeq(0, processName, message->sequence);
        return true;
    }
    return false;
}

void MemoryBus::migrateOff(NetPlane plane) {
    if (kind_ != kBusTcp && kind_ != kBusUdp) {
        return;
    }
    if (dual_ == 0) {
        return;
    }
    const int from = planeSlot(plane);
    if (from < 0) {
        return;
    }
    if (dual_->busPlaneUp(kind_, plane)) {
        return;
    }
    const NetPlane other = (plane == kNetA) ? kNetB : kNetA;
    if (!dual_->busPlaneUp(kind_, other)) {
        return;
    }
    const int to = planeSlot(other);
    const QList<QString> names = queue_[from].keys();
    for (int nameIndex = 0; nameIndex < names.size(); ++nameIndex) {
        const QString name = names.at(nameIndex);
        const QQueue<Message> moving = queue_[from].value(name);
        QQueue<Message> kept;
        for (int i = 0; i < moving.size(); ++i) {
            const Message item = moving.at(i);
            if (containsSeq(to, name, item.sequence)) {
                continue;
            }
            if (depth(to, name) >= kInboxCapacity) {
                kept.enqueue(item);
                continue;
            }
            Message copy = item;
            tagPlane(&copy, other);
            enqueueExisting(to, name, copy);
        }
        if (kept.isEmpty()) {
            queue_[from].remove(name);
        } else {
            queue_[from].insert(name, kept);
        }
    }
}

int MemoryBus::pending(NetPlane plane, const QString& processName) const {
    if (kind_ == kBusManagement) {
        if (plane != kNetA) {
            return 0;
        }
        return depth(0, processName);
    }
    const int slot = planeSlot(plane);
    if (slot < 0) {
        return 0;
    }
    return depth(slot, processName);
}

}  // namespace netbus
}  // namespace arp
