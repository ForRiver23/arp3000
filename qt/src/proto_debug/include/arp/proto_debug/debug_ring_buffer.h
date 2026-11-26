#ifndef ARP_PROTO_DEBUG_DEBUG_RING_BUFFER_H
#define ARP_PROTO_DEBUG_DEBUG_RING_BUFFER_H

#include "arp/proto_debug/export.h"

#include "arp/proto_debug/debug_filter.h"

#include <QMutex>
#include <QVector>

namespace arp {
namespace proto_debug {

const int kMinRingCapacity = 1;
const int kMaxRingCapacity = 1000000;

// 内存环形缓冲。容量可配置，满了覆盖最旧的一条。
// 解析失败的记录同样保留。
class ARP_PROTO_DEBUG_EXPORT DebugRingBuffer {
public:
    explicit DebugRingBuffer(int capacity);
    DebugRingBuffer(const DebugRingBuffer&) = delete;
    DebugRingBuffer& operator=(const DebugRingBuffer&) = delete;

    int capacity() const;
    // 超出 1..1000000 时拒绝，原容量不变。缩小容量时丢掉最旧的记录。
    bool setCapacity(int capacity);
    int size() const;
    bool empty() const;
    void clear();

    void push(const DebugRecord& record);
    QVector<DebugRecord> snapshot() const;
    QVector<DebugRecord> snapshot(const DebugFilter& filter) const;

private:
    int slotIndex(int logical) const;

    QVector<DebugRecord> m_slots;
    int m_start;
    int m_size;
    mutable QMutex m_mutex;
};

}  // namespace proto_debug
}  // namespace arp

#endif
