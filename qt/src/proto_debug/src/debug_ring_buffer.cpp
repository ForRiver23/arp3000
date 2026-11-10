#include "arp/proto_debug/debug_ring_buffer.h"

#include <QMutexLocker>

#include <new>

namespace arp {
namespace proto_debug {

DebugRingBuffer::DebugRingBuffer(int capacity)
    : m_slots(),
      m_start(0),
      m_size(0) {
    if (capacity < kMinRingCapacity) {
        capacity = kMinRingCapacity;
    }
    if (capacity > kMaxRingCapacity) {
        capacity = kMaxRingCapacity;
    }
    m_slots = QVector<DebugRecord>(capacity);
}

int DebugRingBuffer::slotIndex(int logical) const {
    const int capacity = m_slots.size();
    if (capacity <= 0) {
        return 0;
    }
    int index = m_start + logical;
    if (index >= capacity) {
        index = index % capacity;
    }
    return index;
}

int DebugRingBuffer::capacity() const {
    QMutexLocker locker(&m_mutex);
    return m_slots.size();
}

bool DebugRingBuffer::setCapacity(int capacity) {
    if (capacity < kMinRingCapacity || capacity > kMaxRingCapacity) {
        return false;
    }
    QMutexLocker locker(&m_mutex);
    if (capacity == m_slots.size()) {
        return true;
    }
    const int keep = (m_size < capacity) ? m_size : capacity;
    const int drop = m_size - keep;
    try {
        QVector<DebugRecord> ordered;
        ordered.reserve(keep);
        for (int i = 0; i < keep; ++i) {
            ordered.append(m_slots.at(slotIndex(drop + i)));
        }
        QVector<DebugRecord> slots(capacity);
        for (int i = 0; i < ordered.size(); ++i) {
            slots[i] = ordered.at(i);
        }
        m_slots = slots;
        m_start = 0;
        m_size = keep;
    } catch (const std::bad_alloc&) {
        return false;
    }
    return true;
}

int DebugRingBuffer::size() const {
    QMutexLocker locker(&m_mutex);
    return m_size;
}

bool DebugRingBuffer::empty() const {
    QMutexLocker locker(&m_mutex);
    return m_size == 0;
}

void DebugRingBuffer::clear() {
    QMutexLocker locker(&m_mutex);
    m_start = 0;
    m_size = 0;
}

void DebugRingBuffer::push(const DebugRecord& record) {
    DebugRecord stored = record;
    retainOriginal(&stored);
    QMutexLocker locker(&m_mutex);
    const int capacity = m_slots.size();
    if (capacity <= 0) {
        return;
    }
    if (m_size < capacity) {
        m_slots[slotIndex(m_size)] = stored;
        ++m_size;
        return;
    }
    m_slots[m_start] = stored;
    ++m_start;
    if (m_start >= capacity) {
        m_start = 0;
    }
}

QVector<DebugRecord> DebugRingBuffer::snapshot() const {
    QMutexLocker locker(&m_mutex);
    QVector<DebugRecord> out;
    out.reserve(m_size);
    for (int i = 0; i < m_size; ++i) {
        out.append(m_slots.at(slotIndex(i)));
    }
    return out;
}

QVector<DebugRecord> DebugRingBuffer::snapshot(const DebugFilter& filter) const {
    QMutexLocker locker(&m_mutex);
    QVector<DebugRecord> out;
    out.reserve(m_size);
    for (int i = 0; i < m_size; ++i) {
        const DebugRecord& record = m_slots.at(slotIndex(i));
        if (filter.accept(record)) {
            out.append(record);
        }
    }
    return out;
}

}  // namespace proto_debug
}  // namespace arp
