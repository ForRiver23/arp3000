#ifndef ARP_NETBUS_MEMORY_BUS_H
#define ARP_NETBUS_MEMORY_BUS_H

#include "arp/netbus/net_bus.h"

#include <QHash>
#include <QQueue>
#include <QSet>
#include <QString>

namespace arp {
namespace netbus {

class DualNetPath;

class MemoryBus {
public:
    explicit MemoryBus(BusKind kind);

    MemoryBus(const MemoryBus&) = delete;
    MemoryBus& operator=(const MemoryBus&) = delete;

    void bind(const DualNetPath* dual);

    bool registerProcess(const QString& processName);
    bool unregisterProcess(const QString& processName);
    bool isRegistered(const QString& processName) const;
    bool send(const Message& message);
    // 检查目标进程已登记且该平面收件箱仍有空位（投递前判定，避免无法投递的帧污染去重窗口）。
    bool canDeliverWire(NetPlane plane, const QString& toProcess) const;
    // 真实传输收到的报文（已去重）放进对应平面的收件箱。message.sequence 已由调用方填好。
    bool deliverWire(NetPlane plane, const Message& message);
    bool receive(const QString& processName, Message* message);
    void migrateOff(NetPlane plane);
    int pending(NetPlane plane, const QString& processName) const;

private:
    int planeSlot(NetPlane plane) const;
    int depth(int slot, const QString& processName) const;
    bool containsSeq(int slot, const QString& processName, unsigned long long sequence) const;
    void enqueueExisting(int slot, const QString& processName, const Message& message);
    void enqueueCopy(int slot, NetPlane plane, const Message& message, unsigned long long sequence);
    bool dequeue(int slot, const QString& processName, Message* message);
    void dropSeq(int slot, const QString& processName, unsigned long long sequence);

    BusKind kind_;
    const DualNetPath* dual_;
    QSet<QString> processes_;
    QHash<QString, QQueue<Message>> queue_[2];
    unsigned long long nextSeq_;
};

}  // namespace netbus
}  // namespace arp

#endif
