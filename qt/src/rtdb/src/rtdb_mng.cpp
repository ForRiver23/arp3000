#include "arp/rtdb/rtdb_mng.h"
#include "rtdb_shm_layout.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QMutex>
#include <QMutexLocker>
#include <QRandomGenerator>
#include <QReadLocker>
#include <QReadWriteLock>
#include <QSharedMemory>
#include <QString>
#include <QThread>
#include <QWriteLocker>
#include <QtDebug>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <signal.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <sys/types.h>
#include <time.h>
#endif

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
#include <type_traits>

namespace arp {
namespace rtdb {
namespace {

using shm::AnalogSlot;
using shm::AutoSetpointSlot;
using shm::DigitalSlot;
using shm::PowerSlot;
using shm::QueueHeader;
using shm::ShmHeader;
using shm::kMagic;
using shm::kVersion;

const std::size_t kMaxInstanceName = 64;
// 持锁等待：持锁者超过 kLockStaleMs 心跳不动，且进程已经不在，才接管。
// 总等待超过 kLockWaitMs 仍拿不到锁，就放弃，写入返回 kSystemError。
const qint64 kLockStaleMs = 200;
const qint64 kLockWaitMs = 3000;
// 心跳停滞后查询持锁进程是否存活的最小间隔，避免慢持锁期间每 200 微秒发一次系统调用。
const qint64 kAliveCheckMs = 20;
// 抢不到锁时先让出处理器重试这么久，再退到每次睡 200 微秒。持锁的临界区一般只有几百纳秒，
// 直接去睡要多等两三百微秒（前置、scada、历史存储同时读写时 p99.9 都是这个数）。
const qint64 kLockSpinNs = 50000;
// 段内队列的条数：遥测、遥信、SOE、命令、遥控结果、遥控下行、确认、遥脉、人工操作、虚装置下行。
const int kQueueCount = 10;
// 无锁读一个槽（或配置版本）时最多重读几次。写者改一个槽只要几十纳秒，正常一两次就读齐；
// 前 kSeqSpinTries 次直接重读，之后每次先让出处理器。还读不齐（写者崩在半路，序号一直是奇数）
// 就改为持段锁读：持段锁会接管死掉的持锁者并修复序号。
const int kSeqReadTries = 64;
const int kSeqSpinTries = 16;

struct Layout {
    std::uint32_t total;
    std::uint32_t analogOffset;
    std::uint32_t digitalOffset;
    std::uint32_t powerOffset;
    std::uint32_t autoSetpointOffset;
    std::uint32_t ycOffset;
    std::uint32_t yxOffset;
    std::uint32_t soeOffset;
    std::uint32_t cmdOffset;
    std::uint32_t controlResultOffset;
    std::uint32_t controlDownOffset;
    std::uint32_t virtualDownOffset;
    std::uint32_t ackOffset;
    std::uint32_t ymOffset;
    std::uint32_t manualOffset;
};

static_assert(std::is_trivial<QueueHeader>::value, "QueueHeader");
static_assert(std::is_trivial<AnalogValue>::value, "AnalogValue");
static_assert(std::is_standard_layout<AnalogValue>::value, "AnalogValue layout");
static_assert(sizeof(AnalogValue) % 8 == 0, "AnalogValue size");
static_assert(std::is_trivial<AnalogRawValue>::value, "AnalogRawValue");
static_assert(sizeof(AnalogRawValue) % 8 == 0, "AnalogRawValue size");
static_assert(std::is_trivial<DigitalValue>::value, "DigitalValue");
static_assert(sizeof(DigitalValue) % 8 == 0, "DigitalValue size");
static_assert(std::is_trivial<SoeValue>::value, "SoeValue");
static_assert(sizeof(SoeValue) % 8 == 0, "SoeValue size");
static_assert(std::is_trivial<CommandValue>::value, "CommandValue");
static_assert(sizeof(CommandValue) == 448, "CommandValue size is part of layout 19");
static_assert(sizeof(CommandValue) % 8 == 0, "CommandValue size");
static_assert(sizeof(PowerValue) % 8 == 0, "PowerValue size");
static_assert(std::is_trivial<PowerValue>::value, "PowerValue");
static_assert(std::is_trivial<ControlResult>::value, "ControlResult");
static_assert(sizeof(ControlResult) == 336, "ControlResult size is part of layout 19");
static_assert(sizeof(ControlResult) % 8 == 0, "ControlResult size");
static_assert(sizeof(AckValue) % 8 == 0, "AckValue size");
static_assert(std::is_trivial<ManualCommand>::value, "ManualCommand");
static_assert(sizeof(ManualCommand) % 8 == 0, "ManualCommand size");
static_assert(std::is_trivial<AutoSetpointRequest>::value, "AutoSetpointRequest");
static_assert(std::is_trivial<AutoSetpointResponse>::value, "AutoSetpointResponse");
static_assert(alignof(AnalogSlot) <= 8, "AnalogSlot align");
static_assert(alignof(DigitalSlot) <= 8, "DigitalSlot align");
static_assert(alignof(PowerSlot) <= 8, "PowerSlot align");
static_assert(alignof(AutoSetpointSlot) <= 8, "AutoSetpointSlot align");

qint64 doubleToBits(double value)
{
    qint64 bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

double bitsToDouble(qint64 bits)
{
    double value = 0.0;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

ShmHeader *shmHeader(unsigned char *base)
{
    return reinterpret_cast<ShmHeader *>(base);
}

QueueHeader *queueAt(unsigned char *base, std::uint32_t offset)
{
    return reinterpret_cast<QueueHeader *>(base + offset);
}

AnalogSlot *analogSlots(ShmHeader *header)
{
    unsigned char *base = reinterpret_cast<unsigned char *>(header);
    return reinterpret_cast<AnalogSlot *>(base + header->analogOffset);
}

DigitalSlot *digitalSlots(ShmHeader *header)
{
    unsigned char *base = reinterpret_cast<unsigned char *>(header);
    return reinterpret_cast<DigitalSlot *>(base + header->digitalOffset);
}

PowerSlot *powerSlots(ShmHeader *header)
{
    unsigned char *base = reinterpret_cast<unsigned char *>(header);
    return reinterpret_cast<PowerSlot *>(base + header->powerOffset);
}

AutoSetpointSlot *autoSetpointSlots(ShmHeader *header)
{
    unsigned char *base = reinterpret_cast<unsigned char *>(header);
    return reinterpret_cast<AutoSetpointSlot *>(base + header->autoSetpointOffset);
}

template <typename T>
T *recordsAt(unsigned char *base, std::uint32_t offset)
{
    return reinterpret_cast<T *>(base + offset + sizeof(QueueHeader));
}

bool queueFull(const QueueHeader *queue)
{
    return queue->capacity == 0 || queue->count >= queue->capacity;
}

inline void orderedWriteU32(std::uint32_t *target, std::uint32_t value)
{
    std::atomic_thread_fence(std::memory_order_release);
    *static_cast<volatile std::uint32_t *>(target) = value;
}

inline void orderedWriteU64(std::uint64_t *target, std::uint64_t value)
{
    std::atomic_thread_fence(std::memory_order_release);
    *static_cast<volatile std::uint64_t *>(target) = value;
}

template <typename T>
void queuePush(QueueHeader *queue, T *records, const T &item)
{
    // 严格按 records[tail] -> tail -> count -> pushed 顺序落内存，防止 -O2 重排破坏 queueConsistent()
    // 的崩溃自洽判据，避免写者中途崩溃后消费者读出半截撕裂记录。
    records[queue->tail] = item;
    std::uint32_t nextTail = queue->tail + 1;
    if (nextTail == queue->capacity) {
        nextTail = 0;
    }
    orderedWriteU32(&queue->tail, nextTail);
    orderedWriteU32(&queue->count, queue->count + 1);
    orderedWriteU64(&queue->pushed, queue->pushed + 1);
    std::atomic_thread_fence(std::memory_order_release);
}

template <typename T>
bool queuePop(unsigned char *base, std::uint32_t offset, T *out)
{
    if (out == nullptr) {
        return false;
    }
    QueueHeader *queue = queueAt(base, offset);
    if (queue->count == 0) {
        return false;
    }
    T *records = recordsAt<T>(base, offset);
    *out = records[queue->head];
    std::uint32_t nextHead = queue->head + 1;
    if (nextHead == queue->capacity) {
        nextHead = 0;
    }
    orderedWriteU32(&queue->head, nextHead);
    orderedWriteU32(&queue->count, queue->count - 1);
    std::atomic_thread_fence(std::memory_order_release);
    return true;
}

std::uint32_t slotIndex(std::int64_t id, std::uint32_t capacity)
{
    std::uint64_t mixed = static_cast<std::uint64_t>(id);
    mixed ^= mixed >> 30;
    mixed *= 0xbf58476d1ce4e5b9ULL;
    mixed ^= mixed >> 27;
    mixed *= 0x94d049bb133111ebULL;
    mixed ^= mixed >> 31;
    // 槽数是 2 的幂（tableSlots），取低位即可，不做 64 位取模。
    return static_cast<std::uint32_t>(mixed) & (capacity - 1u);
}

// 无删除。遇到空槽即可确定主键不在表中。
template <typename Slot, typename Bare = typename std::remove_const<Slot>::type>
Slot *probe(Slot *table,
            std::uint32_t capacity,
            std::int64_t id,
            std::int64_t Bare::*key,
            bool *found)
{
    *found = false;
    if (capacity == 0 || table == nullptr) {
        return nullptr;
    }
    std::uint32_t index = slotIndex(id, capacity);
    for (std::uint32_t n = 0; n < capacity; ++n) {
        Slot *slot = &table[index];
        // acquire：读到 1 时，建槽写下的主键一定已经可见（无锁读者靠这一点）。
        if (slot->occupied.loadAcquire() == 0u) {
            return slot;
        }
        if (slot->*key == id) {
            *found = true;
            return slot;
        }
        index = (index + 1u) & (capacity - 1u);
    }
    return nullptr;
}

std::uint32_t autoSlotHashIndex(std::int64_t targetKind,
                                std::int64_t targetId,
                                std::uint32_t capacity)
{
    std::uint64_t mixed = static_cast<std::uint64_t>(targetId)
        ^ (static_cast<std::uint64_t>(targetKind) * 0x9e3779b97f4a7c15ULL);
    mixed ^= mixed >> 30;
    mixed *= 0xbf58476d1ce4e5b9ULL;
    mixed ^= mixed >> 27;
    mixed *= 0x94d049bb133111ebULL;
    mixed ^= mixed >> 31;
    return static_cast<std::uint32_t>(mixed) & (capacity - 1u);
}

template <typename Slot>
Slot *probeAutoSlot(Slot *table,
                    std::uint32_t capacity,
                    std::int64_t targetKind,
                    std::int64_t targetId,
                    bool *found,
                    std::uint32_t *indexOut = nullptr)
{
    *found = false;
    if (capacity == 0 || table == nullptr) {
        return nullptr;
    }
    std::uint32_t index = autoSlotHashIndex(targetKind, targetId, capacity);
    for (std::uint32_t n = 0; n < capacity; ++n) {
        Slot *slot = &table[index];
        if (slot->occupied.loadAcquire() == 0u) {
            if (indexOut != nullptr) {
                *indexOut = index;
            }
            return slot;
        }
        if (slot->targetKind == targetKind && slot->targetId == targetId) {
            *found = true;
            if (indexOut != nullptr) {
                *indexOut = index;
            }
            return slot;
        }
        index = (index + 1u) & (capacity - 1u);
    }
    return nullptr;
}

// 槽数的上限：2^31。再大的表段长早已超过 4 GB，plan 会拒绝；这里先拦住，免得槽号溢出 uint32。
const std::uint64_t kMaxTableSlots = 0x80000000ULL;

// 断面槽表的实际槽数：不小于点数上限两倍的 2 的幂。开放寻址的表装满时探测链很长（10 万点、
// 槽数等于点数时，一次查找最坏要扫几万个槽，p99.9 上百微秒），留至少一半空槽后平均一两次探测就找到；
// 取 2 的幂让定位用位与（slotIndex）。点数上限仍是容量头里的值：已占用槽数到了上限，新点照旧返回 kNoSlot。
// 按 64 位算，点数到 int 的最大值也不会溢出；超过 kMaxTableSlots 时返回 0，由 tableBytes 拒绝。
std::uint64_t tableSlots64(std::uint32_t points)
{
    if (points == 0) {
        return 0;
    }
    const std::uint64_t want = static_cast<std::uint64_t>(points) * 2u;
    std::uint64_t slotCount = 1;
    while (slotCount < want) {
        slotCount <<= 1;
    }
    return slotCount <= kMaxTableSlots ? slotCount : 0;
}

// 已经过 plan 检查（附着时 layoutOffsetsMatch 重算过）的点数上限对应的槽数，一定放得进 uint32。
std::uint32_t tableSlots(std::uint32_t points)
{
    return static_cast<std::uint32_t>(tableSlots64(points));
}

bool tableBytes(int count, std::uint64_t stride, std::uint64_t *out)
{
    if (count < 0 || out == nullptr) {
        return false;
    }
    const std::uint64_t limit = ~static_cast<std::uint64_t>(0);
    const std::uint64_t n = tableSlots64(static_cast<std::uint32_t>(count));
    if (count > 0 && n == 0) {
        return false;
    }
    if (stride != 0 && n > limit / stride) {
        return false;
    }
    *out = n * stride;
    return true;
}

template <typename T>
bool queueBytes(int count, std::uint64_t *out)
{
    if (count < 0 || out == nullptr) {
        return false;
    }
    const std::uint64_t limit = ~static_cast<std::uint64_t>(0);
    const std::uint64_t n = static_cast<std::uint64_t>(count);
    const std::uint64_t stride = sizeof(T);
    if (n > limit / stride) {
        return false;
    }
    const std::uint64_t body = n * stride;
    const std::uint64_t headerBytes = sizeof(QueueHeader);
    if (body > limit - headerBytes) {
        return false;
    }
    *out = headerBytes + body;
    return true;
}

// 每块（槽表、队列）的起点按缓存行对齐：队列头每次出入队都写，不和前一块末尾被无锁读的槽挤在一行。
bool place(std::uint64_t *cursor, std::uint64_t size, std::uint32_t *offset)
{
    if (cursor == nullptr || offset == nullptr) {
        return false;
    }
    *cursor = (*cursor + shm::kCacheLine - 1u) & ~static_cast<std::uint64_t>(shm::kCacheLine - 1u);
    if (*cursor > 0xffffffffULL) {
        return false;
    }
    if (size > 0xffffffffULL - *cursor) {
        return false;
    }
    *offset = static_cast<std::uint32_t>(*cursor);
    *cursor += size;
    return true;
}

bool plan(const Capacity &capacity, Layout *layout)
{
    if (layout == nullptr) {
        return false;
    }
    std::uint64_t analogBytes = 0;
    std::uint64_t digitalBytes = 0;
    std::uint64_t ycBytes = 0;
    std::uint64_t yxBytes = 0;
    std::uint64_t soeBytes = 0;
    std::uint64_t cmdBytes = 0;
    std::uint64_t powerBytes = 0;
    std::uint64_t controlResultBytes = 0;
    std::uint64_t controlDownBytes = 0;
    std::uint64_t ackBytes = 0;
    std::uint64_t ymBytes = 0;
    std::uint64_t manualBytes = 0;
    std::uint64_t autoSetpointBytes = 0;
    std::uint64_t virtualDownBytes = 0;
    if (!tableBytes(capacity.analogPoints, sizeof(AnalogSlot), &analogBytes)
        || !tableBytes(capacity.digitalPoints, sizeof(DigitalSlot), &digitalBytes)
        || !tableBytes(capacity.powerPoints, sizeof(PowerSlot), &powerBytes)
        || !tableBytes(capacity.autoSetpointSlots, sizeof(AutoSetpointSlot), &autoSetpointBytes)
        || !queueBytes<AnalogValue>(capacity.ycQueue, &ycBytes)
        || !queueBytes<DigitalValue>(capacity.yxQueue, &yxBytes)
        || !queueBytes<SoeValue>(capacity.soeQueue, &soeBytes)
        || !queueBytes<CommandValue>(capacity.commandQueue, &cmdBytes)
        || !queueBytes<ControlResult>(capacity.controlResultQueue, &controlResultBytes)
        || !queueBytes<CommandValue>(capacity.controlDownQueue, &controlDownBytes)
        || !queueBytes<AckValue>(capacity.ackQueue, &ackBytes)
        || !queueBytes<PowerValue>(capacity.ymQueue, &ymBytes)
        || !queueBytes<ManualCommand>(capacity.manualQueue, &manualBytes)
        || !queueBytes<CommandValue>(capacity.virtualDownQueue, &virtualDownBytes)) {
        return false;
    }
    std::uint64_t cursor = sizeof(ShmHeader);
    if (!place(&cursor, analogBytes, &layout->analogOffset)
        || !place(&cursor, digitalBytes, &layout->digitalOffset)
        || !place(&cursor, powerBytes, &layout->powerOffset)
        || !place(&cursor, ycBytes, &layout->ycOffset)
        || !place(&cursor, yxBytes, &layout->yxOffset)
        || !place(&cursor, soeBytes, &layout->soeOffset)
        || !place(&cursor, cmdBytes, &layout->cmdOffset)
        || !place(&cursor, controlResultBytes, &layout->controlResultOffset)
        || !place(&cursor, controlDownBytes, &layout->controlDownOffset)
        || !place(&cursor, ackBytes, &layout->ackOffset)
        || !place(&cursor, ymBytes, &layout->ymOffset)
        || !place(&cursor, manualBytes, &layout->manualOffset)
        || !place(&cursor, autoSetpointBytes, &layout->autoSetpointOffset)
        || !place(&cursor, virtualDownBytes, &layout->virtualDownOffset)) {
        return false;
    }
    layout->total = static_cast<std::uint32_t>(cursor);
    return true;
}

void initQueue(unsigned char *base, std::uint32_t offset, int capacity)
{
    QueueHeader *queue = queueAt(base, offset);
    queue->capacity = static_cast<std::uint32_t>(capacity);
    queue->head = 0;
    queue->tail = 0;
    queue->count = 0;
    queue->pushed = 0;
}

bool isDownCommandTombstone(const CommandValue &cmd);

int depthOf(unsigned char *block, QueueKind kind)
{
    const ShmHeader *header = shmHeader(block);
    std::uint32_t offset = 0;
    bool hasTombstones = false;
    switch (kind) {
    case kQueueYc:
        offset = header->ycOffset;
        break;
    case kQueueYx:
        offset = header->yxOffset;
        break;
    case kQueueSoe:
        offset = header->soeOffset;
        break;
    case kQueueCommand:
        offset = header->cmdOffset;
        break;
    case kQueueControlResult:
        offset = header->controlResultOffset;
        break;
    case kQueueControlDown:
        offset = header->controlDownOffset;
        hasTombstones = true;
        break;
    case kQueueAck:
        offset = header->ackOffset;
        break;
    case kQueueYm:
        offset = header->ymOffset;
        break;
    case kQueueManual:
        offset = header->manualOffset;
        break;
    case kQueueVirtualDown:
        offset = header->virtualDownOffset;
        hasTombstones = true;
        break;
    default:
        return 0;
    }
    const QueueHeader *queue = queueAt(block, offset);
    if (!hasTombstones || queue->capacity == 0u || queue->count == 0u) {
        return static_cast<int>(queue->count);
    }
    const CommandValue *records = recordsAt<CommandValue>(block, offset);
    int live = 0;
    for (std::uint32_t i = 0u; i < queue->count; ++i) {
        const std::uint32_t slot = (queue->head + i) % queue->capacity;
        if (!isDownCommandTombstone(records[slot])) {
            live += 1;
        }
    }
    return live;
}

// 按布局写入头并清空队列。调用方须已持有锁（共享段）或独占这块内存（进程内块）。
// 锁字和接管字段不在这里写，共享段创建时它们已经是零。
// magic 最后写入：未写完前其他进程即使窥视头也不会把它当成已发布段。
void publish(unsigned char *block, const Capacity &capacity, const Layout &layout)
{
    ShmHeader *header = shmHeader(block);
    header->version = kVersion;
    header->headerBytes = static_cast<std::uint32_t>(sizeof(ShmHeader));
    header->totalBytes = layout.total;
    header->analogCapacity = static_cast<std::uint32_t>(capacity.analogPoints);
    header->digitalCapacity = static_cast<std::uint32_t>(capacity.digitalPoints);
    header->ycCapacity = static_cast<std::uint32_t>(capacity.ycQueue);
    header->yxCapacity = static_cast<std::uint32_t>(capacity.yxQueue);
    header->soeCapacity = static_cast<std::uint32_t>(capacity.soeQueue);
    header->commandCapacity = static_cast<std::uint32_t>(capacity.commandQueue);
    header->analogCount.storeRelaxed(0u);
    header->digitalCount.storeRelaxed(0u);
    header->analogOffset = layout.analogOffset;
    header->digitalOffset = layout.digitalOffset;
    header->ycOffset = layout.ycOffset;
    header->yxOffset = layout.yxOffset;
    header->soeOffset = layout.soeOffset;
    header->cmdOffset = layout.cmdOffset;
    initQueue(block, layout.ycOffset, capacity.ycQueue);
    initQueue(block, layout.yxOffset, capacity.yxQueue);
    initQueue(block, layout.soeOffset, capacity.soeQueue);
    initQueue(block, layout.cmdOffset, capacity.commandQueue);
    header->powerCapacity = static_cast<std::uint32_t>(capacity.powerPoints);
    header->powerCount.storeRelaxed(0u);
    header->powerOffset = layout.powerOffset;
    header->controlResultCapacity = static_cast<std::uint32_t>(capacity.controlResultQueue);
    header->controlResultOffset = layout.controlResultOffset;
    initQueue(block, layout.controlResultOffset, capacity.controlResultQueue);
    header->controlDownCapacity = static_cast<std::uint32_t>(capacity.controlDownQueue);
    header->controlDownOffset = layout.controlDownOffset;
    initQueue(block, layout.controlDownOffset, capacity.controlDownQueue);
    header->ackCapacity = static_cast<std::uint32_t>(capacity.ackQueue);
    header->ackOffset = layout.ackOffset;
    initQueue(block, layout.ackOffset, capacity.ackQueue);
    header->ymCapacity = static_cast<std::uint32_t>(capacity.ymQueue);
    header->ymOffset = layout.ymOffset;
    initQueue(block, layout.ymOffset, capacity.ymQueue);
    header->manualCapacity = static_cast<std::uint32_t>(capacity.manualQueue);
    header->manualOffset = layout.manualOffset;
    initQueue(block, layout.manualOffset, capacity.manualQueue);
    header->autoSetpointCapacity = static_cast<std::uint32_t>(capacity.autoSetpointSlots);
    header->autoSetpointOffset = layout.autoSetpointOffset;
    header->virtualDownCapacity = static_cast<std::uint32_t>(capacity.virtualDownQueue);
    header->virtualDownOffset = layout.virtualDownOffset;
    initQueue(block, layout.virtualDownOffset, capacity.virtualDownQueue);
    header->nodeRole.storeRelaxed(0);
    header->configSeq.storeRelaxed(0u);
    header->configGeneration.storeRelaxed(0u);
    header->configVersion.storeRelaxed(0);
    header->dataBeatMs.storeRelaxed(0);
    header->roleLeaseMs.storeRelaxed(0);
    header->roleMeta.storeRelaxed(0u);
    header->overflowGen.storeRelaxed(0u);
    header->autoSetpointCount.storeRelaxed(0u);
    header->autoSetpointSeq.storeRelaxed(0u);
    header->signGeneration.storeRelaxed(0u);
    header->reservedState2Pad = 0u;
    header->controlBeatMs.storeRelaxed(0);
    std::atomic_thread_fence(std::memory_order_release);
    header->magic = kMagic;
}

bool fitsInt(std::uint32_t value)
{
    return value <= static_cast<std::uint32_t>(std::numeric_limits<int>::max());
}

// 容量头读成 Capacity。调用方须已确认各项都不超过 int（layoutMatches 检查过）。
Capacity capacityOf(const ShmHeader *header)
{
    Capacity capacity;
    capacity.analogPoints = static_cast<int>(header->analogCapacity);
    capacity.digitalPoints = static_cast<int>(header->digitalCapacity);
    capacity.ycQueue = static_cast<int>(header->ycCapacity);
    capacity.yxQueue = static_cast<int>(header->yxCapacity);
    capacity.soeQueue = static_cast<int>(header->soeCapacity);
    capacity.commandQueue = static_cast<int>(header->commandCapacity);
    capacity.powerPoints = static_cast<int>(header->powerCapacity);
    capacity.controlResultQueue = static_cast<int>(header->controlResultCapacity);
    capacity.controlDownQueue = static_cast<int>(header->controlDownCapacity);
    capacity.ackQueue = static_cast<int>(header->ackCapacity);
    capacity.ymQueue = static_cast<int>(header->ymCapacity);
    capacity.manualQueue = static_cast<int>(header->manualCapacity);
    capacity.autoSetpointSlots = static_cast<int>(header->autoSetpointCapacity);
    capacity.virtualDownQueue = static_cast<int>(header->virtualDownCapacity);
    return capacity;
}

// 容量头重算出的布局必须与头里记录的总长、偏移一致。
bool layoutOffsetsMatch(const ShmHeader *header)
{
    if (!fitsInt(header->analogCapacity) || !fitsInt(header->digitalCapacity)
        || !fitsInt(header->ycCapacity) || !fitsInt(header->yxCapacity)
        || !fitsInt(header->soeCapacity) || !fitsInt(header->commandCapacity)) {
        return false;
    }
    if (!fitsInt(header->powerCapacity) || !fitsInt(header->controlResultCapacity)
        || !fitsInt(header->controlDownCapacity) || !fitsInt(header->ackCapacity)
        || !fitsInt(header->ymCapacity) || !fitsInt(header->manualCapacity)
        || !fitsInt(header->autoSetpointCapacity) || !fitsInt(header->virtualDownCapacity)) {
        return false;
    }
    const Capacity capacity = capacityOf(header);
    Layout expected;
    std::memset(&expected, 0, sizeof(expected));
    if (!plan(capacity, &expected)) {
        return false;
    }
    return expected.total == header->totalBytes
        && expected.analogOffset == header->analogOffset
        && expected.digitalOffset == header->digitalOffset
        && expected.powerOffset == header->powerOffset
        && expected.ycOffset == header->ycOffset
        && expected.yxOffset == header->yxOffset
        && expected.soeOffset == header->soeOffset
        && expected.cmdOffset == header->cmdOffset
        && expected.controlResultOffset == header->controlResultOffset
        && expected.controlDownOffset == header->controlDownOffset
        && expected.ackOffset == header->ackOffset
        && expected.ymOffset == header->ymOffset
        && expected.manualOffset == header->manualOffset
        && expected.autoSetpointOffset == header->autoSetpointOffset
        && expected.virtualDownOffset == header->virtualDownOffset;
}

bool countWithin(const QBasicAtomicInteger<quint32> &count, std::uint32_t capacity)
{
    return count.loadAcquire() <= capacity;
}

// 容量头重算出的布局必须与头里记录的总长、偏移一致，已占用槽数不能超过槽数。
bool layoutMatches(const ShmHeader *header)
{
    if (!layoutOffsetsMatch(header)) {
        return false;
    }
    return countWithin(header->analogCount, header->analogCapacity)
        && countWithin(header->digitalCount, header->digitalCapacity)
        && countWithin(header->powerCount, header->powerCapacity)
        && countWithin(header->autoSetpointCount, header->autoSetpointCapacity);
}

// 各条队列头的容量要与容量头一致，计数和读写指针都要在范围内。
bool queuesMatch(unsigned char *block, const ShmHeader *header)
{
    const std::uint32_t offsets[kQueueCount] = {
        header->ycOffset, header->yxOffset, header->soeOffset, header->cmdOffset,
        header->controlResultOffset, header->controlDownOffset, header->ackOffset, header->ymOffset,
        header->manualOffset, header->virtualDownOffset
    };
    const std::uint32_t capacities[kQueueCount] = {
        header->ycCapacity, header->yxCapacity, header->soeCapacity, header->commandCapacity,
        header->controlResultCapacity, header->controlDownCapacity, header->ackCapacity,
        header->ymCapacity, header->manualCapacity, header->virtualDownCapacity
    };
    for (int i = 0; i < kQueueCount; ++i) {
        const QueueHeader *queue = queueAt(block, offsets[i]);
        if (queue->capacity != capacities[i] || queue->count > queue->capacity) {
            return false;
        }
        if (queue->capacity != 0
            && (queue->head >= queue->capacity || queue->tail >= queue->capacity)) {
            return false;
        }
    }
    return true;
}

// 附着时的头校验。mappedBytes 是段的实际大小。调用方须已持有锁。
// 版本、魔数、头长、布局和队列头都要对得上，否则拒绝附着。
bool headerUsable(unsigned char *block, std::uint64_t mappedBytes)
{
    if (block == nullptr || mappedBytes < sizeof(ShmHeader)) {
        return false;
    }
    const ShmHeader *header = shmHeader(block);
    if (header->magic != kMagic
        || header->version != kVersion
        || header->headerBytes != sizeof(ShmHeader)) {
        return false;
    }
    if (header->totalBytes < sizeof(ShmHeader) || header->totalBytes > mappedBytes) {
        return false;
    }
    return layoutMatches(header) && queuesMatch(block, header);
}

void loadAnalog(const AnalogSlot *slot, AnalogValue *out)
{
    out->YCSIGNALID = slot->YCSIGNALID;
    out->REALVALUE = bitsToDouble(slot->REALVALUE.loadRelaxed());
    out->STATUS = slot->STATUS.loadRelaxed();
    out->CURRENTTIMETAG = slot->CURRENTTIMETAG.loadRelaxed();
    out->BREAKLIMIT = slot->BREAKLIMIT.loadRelaxed();
}

void loadAnalogRaw(const AnalogSlot *slot, AnalogRawValue *out)
{
    out->YCSIGNALID = slot->YCSIGNALID;
    out->REALVALUE = bitsToDouble(slot->REALVALUE.loadRelaxed());
    out->rawFieldValue = bitsToDouble(slot->rawFieldValue.loadRelaxed());
    out->rawFieldMonoMs = slot->rawFieldMonoMs.loadRelaxed();
    out->STATUS = slot->STATUS.loadRelaxed();
    out->CURRENTTIMETAG = slot->CURRENTTIMETAG.loadRelaxed();
    out->manual = static_cast<std::int32_t>(slot->manual.loadRelaxed());
    out->reserved = 0;
}

void loadDigital(const DigitalSlot *slot, DigitalValue *out)
{
    out->YXSIGNALID = slot->YXSIGNALID;
    out->REALVALUE = bitsToDouble(slot->REALVALUE.loadRelaxed());
    out->STATUS = slot->STATUS.loadRelaxed();
    out->CURRENTTIMETAG = slot->CURRENTTIMETAG.loadRelaxed();
    out->unacked = slot->unacked.loadRelaxed();
}

// 跨进程共享段名。段名 arp3000.<实例名>.rtdb，实例名只允许 ASCII。
QString segmentName(const std::string &instanceName)
{
    return QStringLiteral("arp3000.") + QString::fromStdString(instanceName)
        + QStringLiteral(".rtdb");
}

// 为 QSharedMemory 配置键：
//   - Linux 设 ARP_RTDB_KEY_DIR 时使用该持久目录作为 ftok 键文件路径（避免 /tmp 清理导致分裂）；
//   - Windows 设 ARP_RTDB_GLOBAL=1/true 时使用 Global\ 命名空间（供跨会话服务共享，需 SeCreateGlobalPrivilege）；
//   - 未设上述变量时保持缺省 setKey(segmentName)，与现有测试与部署完全兼容。
void configureSegmentKey(QSharedMemory *segment, const std::string &instanceName, bool ensureKeyDir)
{
    const QString name = segmentName(instanceName);
#ifdef _WIN32
    (void)ensureKeyDir;
    const QString globalFlag = qEnvironmentVariable("ARP_RTDB_GLOBAL").trimmed();
    if (globalFlag == QLatin1String("1")
        || globalFlag.compare(QLatin1String("true"), Qt::CaseInsensitive) == 0) {
        segment->setNativeKey(QStringLiteral("Global\\") + name);
        return;
    }
    segment->setKey(name);
#else
    const QString keyDir = QDir::cleanPath(qEnvironmentVariable("ARP_RTDB_KEY_DIR").trimmed());
    if (!keyDir.isEmpty()) {
        if (ensureKeyDir) {
            QDir().mkpath(keyDir);
        }
        segment->setNativeKey(QDir(keyDir).filePath(name));
        return;
    }
    segment->setKey(name);
#endif
}

// 本进程的进程号，写进锁字，供其他进程判断持锁者是否还活着。
int currentPid()
{
    return static_cast<int>(QCoreApplication::applicationPid());
}

// 进程启动时间戳：Windows 取 GetProcessTimes 的 CreationTime，Linux 取 /proc/<pid>/stat 第 22 项 starttime。
// 查不到（进程不存在或无权限）时返回 0。配合 PID 使用，避免持锁者崩溃后 PID 复用导致误判存活。
qint64 processStartTime(int pid)
{
    if (pid <= 0) {
        return 0;
    }
#ifdef _WIN32
    const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                                       static_cast<DWORD>(pid));
    if (process == nullptr) {
        return 0;
    }
    FILETIME created = {0, 0};
    FILETIME exited = {0, 0};
    FILETIME kernel = {0, 0};
    FILETIME user = {0, 0};
    const BOOL ok = GetProcessTimes(process, &created, &exited, &kernel, &user);
    CloseHandle(process);
    if (!ok) {
        return 0;
    }
    const quint64 value = (static_cast<quint64>(created.dwHighDateTime) << 32)
        | static_cast<quint64>(created.dwLowDateTime);
    return static_cast<qint64>(value);
#else
    char path[64];
    std::snprintf(path, sizeof(path), "/proc/%d/stat", pid);
    std::FILE *file = std::fopen(path, "r");
    if (file == nullptr) {
        return 0;
    }
    char buffer[1024];
    const std::size_t bytes = std::fread(buffer, 1, sizeof(buffer) - 1, file);
    std::fclose(file);
    buffer[bytes] = '\0';
    const char *closeParen = std::strrchr(buffer, ')');
    if (closeParen == nullptr || closeParen[1] != ' ') {
        return 0;
    }
    // /proc/<pid>/stat 中 ')' 后第一个字段为第 3 项 state，第 22 项为 starttime。
    const char *p = closeParen + 2;
    for (int field = 3; field < 22; ++field) {
        while (*p != '\0' && *p != ' ') {
            ++p;
        }
        if (*p == '\0') {
            return 0;
        }
        while (*p == ' ') {
            ++p;
        }
    }
    char *end = nullptr;
    const unsigned long long start = std::strtoull(p, &end, 10);
    if (end == p) {
        return 0;
    }
    return static_cast<qint64>(start);
#endif
}

std::int64_t systemMonotonicMs()
{
#ifdef _WIN32
    const std::int64_t ms = static_cast<std::int64_t>(GetTickCount64());
    return ms > 0 ? ms : 1;
#else
    struct timespec ts;
    if (::clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
        const std::int64_t ms = static_cast<std::int64_t>(ts.tv_sec) * 1000LL
            + static_cast<std::int64_t>(ts.tv_nsec) / 1000000LL;
        return ms > 0 ? ms : 1;
    }
    return 1;
#endif
}

#ifndef _WIN32
// Linux 下已退出但尚未被父进程回收的僵尸进程（状态 Z/X），kill(pid, 0) 仍返回 0。
// 读 /proc/<pid>/stat 的状态字符；打不开（非 Linux 或无权限）时返回假，仍按活着处理。
bool procIsZombie(int pid)
{
    char path[64];
    std::snprintf(path, sizeof(path), "/proc/%d/stat", pid);
    std::FILE *file = std::fopen(path, "r");
    if (file == nullptr) {
        return false;
    }
    char buffer[512];
    const std::size_t bytes = std::fread(buffer, 1, sizeof(buffer) - 1, file);
    std::fclose(file);
    buffer[bytes] = '\0';
    // 进程名在括号内，本身可能含空格或右括号，取最后一个 ')' 之后的第一个字符作为状态。
    const char *closeParen = std::strrchr(buffer, ')');
    if (closeParen == nullptr || closeParen[1] != ' ' || closeParen[2] == '\0') {
        return false;
    }
    const char state = closeParen[2];
    return state == 'Z' || state == 'X' || state == 'x';
}
#endif

// 进程是否还在。只有确认进程已经不存在才返回假；拿不准的（比如没有权限查询）按活着处理，
// 宁可多等一段超时，也不误接管一个还在工作的持锁者。
bool processAlive(int pid)
{
    if (pid <= 0) {
        return false;
    }
#ifdef _WIN32
    const HANDLE process = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION,
                                       FALSE, static_cast<DWORD>(pid));
    if (process == nullptr) {
        // 进程号已经不存在时系统报 ERROR_INVALID_PARAMETER，其他错误都按活着处理。
        return GetLastError() != ERROR_INVALID_PARAMETER;
    }
    const DWORD state = WaitForSingleObject(process, 0);
    CloseHandle(process);
    return state != WAIT_OBJECT_0;
#else
    if (::kill(static_cast<pid_t>(pid), 0) == 0) {
        return !procIsZombie(pid);
    }
    return errno != ESRCH;
#endif
}

#ifndef _WIN32
// Qt 5 在 Unix 上缺省用 System V 共享内存：键文件是 nativeKey()，段的键是 ftok(键文件, 'Q')。
// 读段的挂接数和建段进程号。键文件不在、段不在、大小与本进程映射的不一致时返回假，按查不清处理。
bool segmentStat(const QSharedMemory &segment, int *attached, int *creator)
{
    const QByteArray keyFile = QFile::encodeName(segment.nativeKey());
    const key_t key = ::ftok(keyFile.constData(), 'Q');
    if (key == static_cast<key_t>(-1)) {
        return false;
    }
    const int id = ::shmget(key, 0, 0400);
    if (id == -1) {
        return false;
    }
    struct shmid_ds info;
    if (::shmctl(id, IPC_STAT, &info) != 0) {
        return false;
    }
    // 大小对得上才认作同一个段，Qt 换了键的算法时宁可查不清，也不误删。
    if (static_cast<qint64>(info.shm_segsz) != static_cast<qint64>(segment.size())) {
        return false;
    }
    *attached = static_cast<int>(info.shm_nattch);
    *creator = static_cast<int>(info.shm_cpid);
    return true;
}
#endif

// 本进程刚附着上的段是不是无人使用的残留。
// System V 段不随最后一个进程退出而回收：宿主被强制结束后段还在，挂接数为 0。
// 残留的判据：除本进程外没有别的挂接，并且段头已经写好（宿主建完段后死掉），
// 或者建段进程已经不在（建到一半被杀）。头没写好而建段进程还活着，是宿主正在建段，不算残留。
// Windows 的命名映射随最后一个句柄关闭由系统回收，附着得上就说明有人持有，总是返回假。
bool orphanedSegment(const QSharedMemory &segment)
{
#ifdef _WIN32
    (void)segment;
    return false;
#else
    int attached = 0;
    int creator = 0;
    if (!segmentStat(segment, &attached, &creator) || attached != 1) {
        return false;
    }
    const ShmHeader *header = static_cast<const ShmHeader *>(segment.constData());
    const bool published = header != nullptr
        && segment.size() >= static_cast<int>(sizeof(ShmHeader)) && header->magic == kMagic;
    return published || !processAlive(creator);
#endif
}

// 宿主是否已经建过段。Linux 上 Qt 的共享段靠 ftok 键文件，宿主建段时持着 Qt 内部锁创建它。
// 附着方在段出现之前不能调 attach()：attach() 会顺带创建并「拥有」Qt 内部锁用的信号量，
// 下一次 attach() 又把它删掉。宿主恰好在这之间拿到这个信号量时，加锁失败、建段失败退出。
// 段出现之前宿主已经建好（Create 方式接管）信号量，这时再附着，信号量一定不是附着方建的，附着方不会删它。
// 只看键文件不够：崩溃残留的键文件（段已被清掉，或重启后临时目录还在）会让附着方照旧轮询 attach()，
// term_check 场景 3 实测 100 轮里 7 轮宿主建段失败。所以要用键文件推出段的键，查段本身在不在。
// 查不清（没有权限等）按在处理，交给 attach() 报出真正的错误。Windows 上没有这个问题。
bool hostSegmentPresent(const QSharedMemory &segment)
{
#ifdef _WIN32
    (void)segment;
    return true;
#else
    const QByteArray keyFile = QFile::encodeName(segment.nativeKey());
    const key_t key = ::ftok(keyFile.constData(), 'Q');
    if (key == static_cast<key_t>(-1)) {
        return false;
    }
    return ::shmget(key, 0, 0400) != -1 || errno != ENOENT;
#endif
}

// 宿主建段时遇到同名段：是无人使用的残留就回收并返回真，调用方再建一次。
// 回收靠 Qt 自己的分离：最后一个挂接分离时 Qt 删除段和键文件。残留的 Qt 内部锁由随后的
// create 接管（QSystemSemaphore::Create），宿主正常退出时一并删除。
// 不是残留（有进程挂接）就只分离，段保持原样，宿主仍按同名已存在失败。Windows 上直接返回假。
bool reclaimOrphan(QSharedMemory *segment)
{
#ifdef _WIN32
    (void)segment;
    return false;
#else
    if (!segment->attach()) {
        return false;
    }
    const bool orphan = orphanedSegment(*segment);
    segment->detach();
    if (orphan) {
        qWarning("arp_rtdb: reclaimed an orphaned shared segment left by a dead host");
    }
    return orphan;
#endif
}

// 队列头是否自洽：tail 必须等于 head 加 count 再取模，且与 pushed 对 capacity 取模一致。
// 写入按 tail -> count -> pushed 顺序更新，崩溃在任意一步之间都会打破这两条关系之一。
bool queueConsistent(const QueueHeader *queue)
{
    if (queue->capacity == 0) {
        return queue->count == 0;
    }
    if (queue->count > queue->capacity
        || queue->head >= queue->capacity
        || queue->tail >= queue->capacity) {
        return false;
    }
    const std::uint64_t expectTail =
        (static_cast<std::uint64_t>(queue->head) + queue->count) % queue->capacity;
    const std::uint64_t pushedTail = queue->pushed % queue->capacity;
    return queue->tail == expectTail && queue->tail == pushedTail;
}

// 接管修复一张槽表：数出已占用的槽；持锁者崩在改槽的半路时序号停在奇数，无锁读者会一直重读，
// 加一改回偶数（槽里的值以写到的为准，和布局 15 以前崩溃时一样）。
template <typename Slot>
quint32 repairSlots(Slot *table, std::uint32_t slotCount)
{
    quint32 used = 0u;
    for (std::uint32_t i = 0; i < slotCount; ++i) {
        if (table[i].occupied.loadRelaxed() != 0u) {
            used += 1u;
        }
        if ((table[i].seq.loadRelaxed() & 1u) != 0u) {
            table[i].seq.fetchAndAddRelease(1u);
        }
    }
    return used;
}

quint32 repairAutoSetpointSlots(AutoSetpointSlot *table, std::uint32_t slotCount)
{
    quint32 used = 0u;
    for (std::uint32_t i = 0; i < slotCount; ++i) {
        if (table[i].occupied.loadRelaxed() != 0u) {
            used += 1u;
        }
        if ((table[i].reqSeqLock.loadRelaxed() & 1u) != 0u) {
            table[i].reqSeqLock.fetchAndAddRelease(1u);
        }
        if ((table[i].ackSeqLock.loadRelaxed() & 1u) != 0u) {
            table[i].ackSeqLock.fetchAndAddRelease(1u);
        }
    }
    return used;
}

// 接管后的修复。先完整核对版本、段长与布局偏移，再重算已占用槽数与检查队列头，
// 避免在旧版或损坏段上越界访问。返回清空的队列数。
int repairAfterTakeover(unsigned char *block, std::uint64_t mappedBytes)
{
    if (block == nullptr || mappedBytes < sizeof(ShmHeader)) {
        return 0;
    }
    ShmHeader *header = shmHeader(block);
    if (header->magic != kMagic
        || header->version != kVersion
        || header->headerBytes != sizeof(ShmHeader)
        || header->totalBytes < sizeof(ShmHeader)
        || header->totalBytes > mappedBytes
        || !layoutOffsetsMatch(header)) {
        // 段未发布、版本不符或布局损坏，不触碰内部偏移。
        return 0;
    }
    header->analogCount.storeRelease(
        repairSlots(analogSlots(header), tableSlots(header->analogCapacity)));
    header->digitalCount.storeRelease(
        repairSlots(digitalSlots(header), tableSlots(header->digitalCapacity)));
    header->powerCount.storeRelease(
        repairSlots(powerSlots(header), tableSlots(header->powerCapacity)));
    header->autoSetpointCount.storeRelease(repairAutoSetpointSlots(
        autoSetpointSlots(header), tableSlots(header->autoSetpointCapacity)));
    // 宿主写配置版本写到一半崩溃：序号停在奇数，读者会一直重读，改回偶数（值以写到的为准）。
    if ((header->configSeq.loadRelaxed() & 1u) != 0u) {
        header->configSeq.fetchAndAddRelease(1u);
    }

    const std::uint32_t offsets[kQueueCount] = {
        header->ycOffset, header->yxOffset, header->soeOffset, header->cmdOffset,
        header->controlResultOffset, header->controlDownOffset, header->ackOffset, header->ymOffset,
        header->manualOffset, header->virtualDownOffset
    };
    int reset = 0;
    for (int i = 0; i < kQueueCount; ++i) {
        QueueHeader *queue = queueAt(block, offsets[i]);
        if (!queueConsistent(queue)) {
            // 清空时 head 与 tail 停在 pushed 对 capacity 取模的位置，游标的槽位对应关系不变。
            const std::uint32_t slot = queue->capacity == 0
                ? 0
                : static_cast<std::uint32_t>(queue->pushed % queue->capacity);
            queue->head = slot;
            queue->tail = slot;
            queue->count = 0;
            reset += 1;
        }
    }
    return reset;
}

// 接管：调用方刚用 CAS 把锁从死掉的持锁者手里换成自己。修复段，记接管次数并告警。
void takeOver(unsigned char *block, std::uint64_t mappedBytes, int deadPid)
{
    const int reset = repairAfterTakeover(block, mappedBytes);
    ShmHeader *header = shmHeader(block);
    header->takeoverCount.fetchAndAddOrdered(1u);
    header->lastTakeoverPid = static_cast<std::uint32_t>(deadPid);
    qWarning("arp_rtdb: took over the shared segment from dead pid %d, reset %d queue(s)",
             deadPid, reset);
}

// 占住共享段的锁。锁字为 0 表示空闲，否则是持锁者的进程号（同时在 lockOwnerStartTime 记启动时刻防 PID 复用）。
// 每次加锁、解锁心跳计数都加一。等待方看到心跳不动超过 kLockStaleMs，
// 再检查持锁进程是否还在且启动时刻未变；已经不在或 PID 被新进程复用（含与本进程同号重启）才接管。
// 活着的原持锁者不被接管，超过 kLockWaitMs 放弃。
bool acquireShared(unsigned char *block, std::uint64_t mappedBytes, int owner,
                   qint64 ownerStartTime)
{
    ShmHeader *header = shmHeader(block);
    if (header->lockOwner.testAndSetOrdered(0, owner)) {
        header->lockOwnerStartTime.storeRelease(ownerStartTime);
        header->lockBeat.fetchAndAddOrdered(1);
        return true;
    }
    QElapsedTimer clock;
    clock.start();
    while (clock.nsecsElapsed() < kLockSpinNs) {
        QThread::yieldCurrentThread();
        if (header->lockOwner.loadAcquire() == 0 && header->lockOwner.testAndSetOrdered(0, owner)) {
            header->lockOwnerStartTime.storeRelease(ownerStartTime);
            header->lockBeat.fetchAndAddOrdered(1);
            return true;
        }
    }
    int lastBeat = header->lockBeat.loadAcquire();
    qint64 lastChange = 0;
    qint64 lastAliveCheck = -kAliveCheckMs;
    // 分级退避：先短让出时间片，避免 Windows 下直接掉进 Sleep(1) 触发约 15.6 ms 时钟粒度放大；
    // 持续争用超过阈值后再进入 usleep(200) 省 CPU。
    const int kYieldRetries = 32;
    int yieldCount = 0;
    for (;;) {
        if (header->lockOwner.testAndSetOrdered(0, owner)) {
            header->lockOwnerStartTime.storeRelease(ownerStartTime);
            header->lockBeat.fetchAndAddOrdered(1);
            return true;
        }
        const int holder = header->lockOwner.loadAcquire();
        const qint64 now = clock.elapsed();
        const int beat = header->lockBeat.loadAcquire();
        if (beat != lastBeat) {
            lastBeat = beat;
            lastChange = now;
            lastAliveCheck = now - kAliveCheckMs;
        } else if (holder != 0 && now - lastChange >= kLockStaleMs
                   && now - lastAliveCheck >= kAliveCheckMs) {
            lastAliveCheck = now;
            const qint64 recordedStart = header->lockOwnerStartTime.loadAcquire();
            bool deadOrReused = (holder == owner) || !processAlive(holder);
            if (!deadOrReused && recordedStart != 0) {
                const qint64 currentStart = processStartTime(holder);
                if (currentStart != 0 && currentStart != recordedStart) {
                    deadOrReused = true;
                }
            }
            if (deadOrReused) {
                if (header->lockOwner.testAndSetOrdered(holder, owner)) {
                    header->lockOwnerStartTime.storeRelease(ownerStartTime);
                    takeOver(block, mappedBytes, holder);
                    header->lockBeat.fetchAndAddOrdered(1);
                    return true;
                }
            }
        }
        if (now >= kLockWaitMs) {
            return false;
        }
        if (yieldCount < kYieldRetries && now < 1) {
            yieldCount += 1;
            QThread::yieldCurrentThread();
        } else {
            QThread::usleep(200);
        }
    }
}

// 解锁。只有锁字还是自己的进程号时才先清零启动时刻并推进心跳，最后 release 释放锁字（与加锁写顺序镜像对称），
// 消除 Linux 同 jiffy 内新持锁者刚抢到 lockOwner 却被旧持锁者迟到清零 lockOwnerStartTime 的竞态；
// 已被接管的锁不碰 lockOwnerStartTime 与 lockBeat，防止误清接管者或后继持锁者的状态。
void releaseShared(unsigned char *block, int owner, qint64 ownerStartTime)
{
    Q_UNUSED(ownerStartTime);
    ShmHeader *header = shmHeader(block);
    if (header->lockOwner.loadAcquire() != owner) {
        return;
    }
    header->lockOwnerStartTime.storeRelease(0);
    header->lockBeat.fetchAndAddOrdered(1);
    header->lockOwner.testAndSetRelease(owner, 0);
}

void loadPower(const PowerSlot *slot, PowerValue *out)
{
    out->YMSIGNALID = slot->YMSIGNALID;
    out->REALVALUE = bitsToDouble(slot->REALVALUE.loadRelaxed());
    out->STATUS = slot->STATUS.loadRelaxed();
    out->CURRENTTIMETAG = slot->CURRENTTIMETAG.loadRelaxed();
}

// 槽表已占用的槽数到了点数上限。调用方须已持有锁。
bool tableFull(const QBasicAtomicInteger<quint32> &count, std::uint32_t capacity)
{
    return count.loadRelaxed() >= capacity;
}

// 持段锁改一个已占用的槽（布局 15 的序号锁）：开始时把无符号序号加一成奇数，release 栅栏后用
// relaxed 原子写载荷，结束时用 release 把序号加二成偶数；无锁读者看到奇数或前后序号不同就重读。
// 写者只有持段锁的一个，序号和载荷均用原子操作以严格满足 C++11 无数据竞争内存模型。
template <typename Slot>
class SlotWrite {
public:
    explicit SlotWrite(Slot *slot)
        : m_slot(slot)
        , m_startSeq(slot->seq.loadRelaxed())
    {
        m_slot->seq.storeRelaxed(m_startSeq + 1u);
        std::atomic_thread_fence(std::memory_order_release);
    }

    ~SlotWrite()
    {
        m_slot->seq.storeRelease(m_startSeq + 2u);
    }

private:
    SlotWrite(const SlotWrite &) = delete;
    SlotWrite &operator=(const SlotWrite &) = delete;

    Slot *m_slot;
    quint32 m_startSeq;
};

class AutoReqWrite {
public:
    explicit AutoReqWrite(AutoSetpointSlot *slot)
        : m_slot(slot)
        , m_startSeq(slot->reqSeqLock.loadRelaxed())
    {
        m_slot->reqSeqLock.storeRelaxed(m_startSeq + 1u);
        std::atomic_thread_fence(std::memory_order_release);
    }

    ~AutoReqWrite()
    {
        m_slot->reqSeqLock.storeRelease(m_startSeq + 2u);
    }

private:
    AutoReqWrite(const AutoReqWrite &) = delete;
    AutoReqWrite &operator=(const AutoReqWrite &) = delete;

    AutoSetpointSlot *m_slot;
    quint32 m_startSeq;
};

class AutoAckWrite {
public:
    explicit AutoAckWrite(AutoSetpointSlot *slot)
        : m_slot(slot)
        , m_startSeq(slot->ackSeqLock.loadRelaxed())
    {
        m_slot->ackSeqLock.storeRelaxed(m_startSeq + 1u);
        std::atomic_thread_fence(std::memory_order_release);
    }

    ~AutoAckWrite()
    {
        m_slot->ackSeqLock.storeRelease(m_startSeq + 2u);
    }

private:
    AutoAckWrite(const AutoAckWrite &) = delete;
    AutoAckWrite &operator=(const AutoAckWrite &) = delete;

    AutoSetpointSlot *m_slot;
    quint32 m_startSeq;
};

bool autoSetpointControlTypeAllowed(std::int32_t controlType)
{
    // 合并禁区硬拦截：仅允许 -1（按绑定默认设点）与 4/5/6（归一化/标度化/短浮点设点）；
    // 单双点遥控(0/1)、Modbus 线圈(2)、单寄存器写(3)、档位升降步(7) 及其他未知值一律拒收。
    return controlType == -1 || controlType == 4 || controlType == 5 || controlType == 6;
}

bool validSetpointTargetKind(std::int64_t targetKind)
{
    return targetKind == SetpointTargetControl || targetKind == SetpointTargetArpSet;
}

quint32 packPriorityAndFlags(std::uint16_t priority, std::uint16_t flags)
{
    return (static_cast<quint32>(priority) << 16) | static_cast<quint32>(flags);
}

void loadAutoRequest(const AutoSetpointSlot *slot, AutoSetpointRequest *out)
{
    out->targetKind = slot->targetKind;
    out->targetId = slot->targetId;
    out->value = bitsToDouble(slot->valueBits.loadRelaxed());
    out->CONTROLTYPE = static_cast<std::int32_t>(slot->controlType.loadRelaxed());
    out->objectId = static_cast<std::int32_t>(slot->objectId.loadRelaxed());
    out->reqSeq = static_cast<std::uint64_t>(slot->reqSeq.loadRelaxed());
    out->issuerEpoch = static_cast<std::uint32_t>(slot->issuerEpoch.loadRelaxed());
    const quint32 pf = slot->priorityAndFlags.loadRelaxed();
    out->priority = static_cast<std::uint16_t>((pf >> 16) & 0xffffu);
    out->flags = static_cast<std::uint16_t>(pf & 0xffffu);
    out->validUntilMonoMs = static_cast<std::int64_t>(slot->validUntilMonoMs.loadRelaxed());
}

void loadAutoResponse(const AutoSetpointSlot *slot, AutoSetpointResponse *out)
{
    out->ackReqSeq = static_cast<std::uint64_t>(slot->ackReqSeq.loadRelaxed());
    out->state = static_cast<std::int32_t>(slot->state.loadRelaxed());
    out->reserved = 0;
    out->resultCode = static_cast<std::int64_t>(slot->resultCode.loadRelaxed());
    out->lastSentValue = bitsToDouble(slot->lastSentValueBits.loadRelaxed());
    out->ackMonoMs = static_cast<std::int64_t>(slot->ackMonoMs.loadRelaxed());
}

bool readAutoReqStable(const AutoSetpointSlot *slot, AutoSetpointRequest *out)
{
    for (int attempt = 0; attempt < kSeqReadTries; ++attempt) {
        if (attempt >= kSeqSpinTries) {
            QThread::yieldCurrentThread();
        }
        const quint32 before = slot->reqSeqLock.loadAcquire();
        if ((before & 1u) != 0u) {
            continue;
        }
        AutoSetpointRequest snapshot = AutoSetpointRequest::empty();
        loadAutoRequest(slot, &snapshot);
        std::atomic_thread_fence(std::memory_order_acquire);
        if (slot->reqSeqLock.loadRelaxed() == before) {
            *out = snapshot;
            return true;
        }
    }
    return false;
}

bool readAutoAckStable(const AutoSetpointSlot *slot, AutoSetpointResponse *out)
{
    for (int attempt = 0; attempt < kSeqReadTries; ++attempt) {
        if (attempt >= kSeqSpinTries) {
            QThread::yieldCurrentThread();
        }
        const quint32 before = slot->ackSeqLock.loadAcquire();
        if ((before & 1u) != 0u) {
            continue;
        }
        AutoSetpointResponse snapshot = AutoSetpointResponse::empty();
        loadAutoResponse(slot, &snapshot);
        std::atomic_thread_fence(std::memory_order_acquire);
        if (slot->ackSeqLock.loadRelaxed() == before) {
            *out = snapshot;
            return true;
        }
    }
    return false;
}

bool targetKeyLess(const ControlTargetKey &a, const ControlTargetKey &b)
{
    if (a.targetKind != b.targetKind) {
        return a.targetKind < b.targetKind;
    }
    return a.targetId < b.targetId;
}

// 下行队列（kQueueControlDown / kQueueVirtualDown）槽内墓碑标记与入队单调时标（复用 CommandValue::rawFrameReserved[6]，
// 不改变 448B 结构布局，也不原地搬移环形槽记录，保证 read*Since 游标映射与崩溃接管自洽；返回调用方前清零）。
const std::uint8_t kDownLiveByte0 = 0x5Au;
const std::uint8_t kDownLiveByte1 = 0xA5u;
const std::uint8_t kDownTombstoneByte0 = 0xA5u;
const std::uint8_t kDownTombstoneByte1 = 0x5Au;
const std::uint32_t kDownCmdMaxAgeMs = 60000u;

bool isDownCommandTombstone(const CommandValue &cmd)
{
    return cmd.rawFrameReserved[0] == kDownTombstoneByte0
        && cmd.rawFrameReserved[1] == kDownTombstoneByte1;
}

void markDownCommandTombstone(CommandValue *cmd)
{
    std::atomic_thread_fence(std::memory_order_release);
    *static_cast<volatile std::uint8_t *>(&cmd->rawFrameReserved[0]) = kDownTombstoneByte0;
    *static_cast<volatile std::uint8_t *>(&cmd->rawFrameReserved[1]) = kDownTombstoneByte1;
    std::atomic_thread_fence(std::memory_order_release);
}

void stampDownCommandLive(CommandValue *cmd, std::uint32_t nowMono32)
{
    std::memset(cmd->rawFrameReserved, 0, sizeof(cmd->rawFrameReserved));
    cmd->rawFrameReserved[0] = kDownLiveByte0;
    cmd->rawFrameReserved[1] = kDownLiveByte1;
    std::memcpy(&cmd->rawFrameReserved[2], &nowMono32, sizeof(nowMono32));
}

void stripDownCommandMeta(CommandValue *cmd)
{
    std::memset(cmd->rawFrameReserved, 0, sizeof(cmd->rawFrameReserved));
}

bool isDownCommandExpired(const CommandValue &cmd, std::uint32_t nowMono32,
                          std::int64_t nowEpochMs)
{
    if (cmd.rawFrameReserved[0] == kDownLiveByte0 && cmd.rawFrameReserved[1] == kDownLiveByte1) {
        std::uint32_t enqMono32 = 0u;
        std::memcpy(&enqMono32, &cmd.rawFrameReserved[2], sizeof(enqMono32));
        if ((nowMono32 - enqMono32) > kDownCmdMaxAgeMs) {
            return true;
        }
    }
    if (cmd.CURRENTTIMETAG > 0 && nowEpochMs > cmd.CURRENTTIMETAG
        && (nowEpochMs - cmd.CURRENTTIMETAG) > static_cast<std::int64_t>(kDownCmdMaxAgeMs)) {
        return true;
    }
    return false;
}

// 淘汰超龄滞留命令并从队首连续回收已消费/已淘汰墓碑槽位。调用方须已持有段锁。
void sweepDownCommandQueue(QueueHeader *queue, CommandValue *records,
                           std::uint32_t nowMono32, std::int64_t nowEpochMs)
{
    if (queue->capacity == 0u || queue->count == 0u) {
        return;
    }
    const std::uint32_t cap = queue->capacity;
    const std::uint32_t count = queue->count;
    const std::uint32_t head = queue->head;
    for (std::uint32_t i = 0u; i < count; ++i) {
        const std::uint32_t slot = (head + i) % cap;
        if (!isDownCommandTombstone(records[slot])
            && isDownCommandExpired(records[slot], nowMono32, nowEpochMs)) {
            markDownCommandTombstone(&records[slot]);
        }
    }
    std::uint32_t reclaim = 0u;
    while (reclaim < count) {
        const std::uint32_t slot = (head + reclaim) % cap;
        if (!isDownCommandTombstone(records[slot])) {
            break;
        }
        reclaim += 1u;
    }
    if (reclaim > 0u) {
        const std::uint32_t nextHead = (head + reclaim) % cap;
        orderedWriteU32(&queue->head, nextHead);
        orderedWriteU32(&queue->count, count - reclaim);
        std::atomic_thread_fence(std::memory_order_release);
    }
}

WriteStatus storeDownCommand(unsigned char *block, std::uint32_t offset, const CommandValue &value,
                             std::uint32_t nowMono32, std::int64_t nowEpochMs)
{
    QueueHeader *queue = queueAt(block, offset);
    if (queue->capacity == 0u) {
        return kQueueFull;
    }
    CommandValue *records = recordsAt<CommandValue>(block, offset);
    sweepDownCommandQueue(queue, records, nowMono32, nowEpochMs);
    if (queueFull(queue)) {
        return kQueueFull;
    }
    CommandValue queued = value;
    stampDownCommandLive(&queued, nowMono32);
    queuePush(queue, records, queued);
    return kOk;
}

bool popDownCommand(unsigned char *block, std::uint32_t offset, CommandValue *out,
                    std::uint32_t nowMono32, std::int64_t nowEpochMs)
{
    if (out == nullptr) {
        return false;
    }
    QueueHeader *queue = queueAt(block, offset);
    if (queue->count == 0u || queue->capacity == 0u) {
        return false;
    }
    CommandValue *records = recordsAt<CommandValue>(block, offset);
    sweepDownCommandQueue(queue, records, nowMono32, nowEpochMs);
    if (queue->count == 0u) {
        return false;
    }
    *out = records[queue->head];
    stripDownCommandMeta(out);
    markDownCommandTombstone(&records[queue->head]);
    sweepDownCommandQueue(queue, records, nowMono32, nowEpochMs);
    return true;
}

bool popDownCommandForTargets(unsigned char *block, std::uint32_t offset,
                              const ControlTargetKey *sortedTargets, std::size_t targetCount,
                              CommandValue *out, std::uint32_t nowMono32, std::int64_t nowEpochMs)
{
    if (out == nullptr || targetCount == 0 || sortedTargets == nullptr) {
        return false;
    }
    QueueHeader *queue = queueAt(block, offset);
    if (queue->count == 0u || queue->capacity == 0u) {
        return false;
    }
    CommandValue *records = recordsAt<CommandValue>(block, offset);
    sweepDownCommandQueue(queue, records, nowMono32, nowEpochMs);
    const std::uint32_t cap = queue->capacity;
    const std::uint32_t count = queue->count;
    const std::uint32_t head = queue->head;
    for (std::uint32_t i = 0u; i < count; ++i) {
        const std::uint32_t slot = (head + i) % cap;
        if (isDownCommandTombstone(records[slot])) {
            continue;
        }
        ControlTargetKey key;
        key.targetKind = records[slot].targetKind;
        key.targetId = records[slot].CTRLSIGNALID;
        if (std::binary_search(sortedTargets, sortedTargets + targetCount, key, &targetKeyLess)) {
            *out = records[slot];
            stripDownCommandMeta(out);
            markDownCommandTombstone(&records[slot]);
            if (i == 0u) {
                sweepDownCommandQueue(queue, records, nowMono32, nowEpochMs);
            }
            return true;
        }
    }
    return false;
}

// 建槽的最后一步：主键和值都写好后 release 置占用，再记已占用槽数。没被占用过的槽序号是 0（偶数），
// 无锁读者 acquire 读到占用就能读到写全的主键和值。调用方须已持有锁。
template <typename Slot>
void publishSlot(Slot *slot, QBasicAtomicInteger<quint32> *count)
{
    slot->occupied.storeRelease(1u);
    count->fetchAndAddRelease(1u);
}

// 无锁读一个已占用的槽：先读入栈上临时值，前后两次读到同一个偶数才写进 *out（避免读不齐时用
// 半截脏值污染调用方输出）。重读 kSeqReadTries 次仍读不齐返回假，调用方改为持段锁读。
template <typename Slot, typename Value, typename Load>
bool readSlotStable(const Slot *slot, Load load, Value *out)
{
    for (int attempt = 0; attempt < kSeqReadTries; ++attempt) {
        if (attempt >= kSeqSpinTries) {
            QThread::yieldCurrentThread();
        }
        const quint32 before = slot->seq.loadAcquire();
        if ((before & 1u) != 0u) {
            continue;
        }
        Value snapshot;
        load(slot, &snapshot);
        std::atomic_thread_fence(std::memory_order_acquire);
        if (slot->seq.loadRelaxed() == before) {
            *out = snapshot;
            return true;
        }
    }
    return false;
}

// 无锁查一个点的结果：读到了、不在断面里、一直读不齐（交给持锁读）。
enum class SlotRead { Found, Missing, Busy };

// 无锁查一个点并读出它的值。不加段锁，调用方须已持有本进程的块生存期锁。
template <typename Slot, typename Value>
SlotRead readSlot(Slot *table, std::uint32_t slotCount, std::int64_t id, std::int64_t Slot::*key,
                  void (*load)(const Slot *, Value *), Value *out)
{
    bool found = false;
    const Slot *slot = probe(static_cast<const Slot *>(table), slotCount, id, key, &found);
    if (!found || slot == nullptr) {
        return SlotRead::Missing;
    }
    const bool stable = readSlotStable(slot, load, out);
    return stable ? SlotRead::Found : SlotRead::Busy;
}

// 持段锁查一个点并读出它的值（无锁读读不齐时用）。找到返回真。
template <typename Slot, typename Value>
bool readSlotLocked(Slot *table, std::uint32_t slotCount, std::int64_t id, std::int64_t Slot::*key,
                    void (*load)(const Slot *, Value *), Value *out)
{
    bool found = false;
    const Slot *slot = probe(static_cast<const Slot *>(table), slotCount, id, key, &found);
    if (!found || slot == nullptr) {
        return false;
    }
    load(slot, out);
    return true;
}

// 只改断面，不进队列（updateYcImage、成批回写与 setManualYc 共用）。调用方须已持有锁。
// manualOverride >= 0 时一并设置人工状态；< 0 时保留已有状态（新槽清 0）。
// 建新槽时先写全主键与值，最后置占用，避免中途崩溃留下主键为 0 的幻影槽。
WriteStatus storeYcImage(ShmHeader *header, const AnalogValue &value, int manualOverride = -1,
                         bool clearOverflow = false)
{
    bool found = false;
    AnalogSlot *slot = probe(analogSlots(header),
                             tableSlots(header->analogCapacity),
                             value.YCSIGNALID,
                             &AnalogSlot::YCSIGNALID,
                             &found);
    if (!found && (slot == nullptr || tableFull(header->analogCount, header->analogCapacity))) {
        return kNoSlot;
    }
    if (!found) {
        slot->manual.storeRelaxed(
            manualOverride >= 0 ? static_cast<quint32>(manualOverride) : 0u);
        slot->overflowPending.storeRelaxed(0u);
        slot->YCSIGNALID = value.YCSIGNALID;
        slot->REALVALUE.storeRelaxed(doubleToBits(value.REALVALUE));
        slot->STATUS.storeRelaxed(value.STATUS);
        slot->CURRENTTIMETAG.storeRelaxed(value.CURRENTTIMETAG);
        slot->BREAKLIMIT.storeRelaxed(value.BREAKLIMIT);
        slot->rawFieldValue.storeRelaxed(0);
        slot->rawFieldMonoMs.storeRelaxed(0);
        publishSlot(slot, &header->analogCount);
        return kOk;
    }
    SlotWrite<AnalogSlot> write(slot);
    if (manualOverride >= 0) {
        slot->manual.storeRelaxed(static_cast<quint32>(manualOverride));
        slot->overflowPending.storeRelaxed(0u);
    } else if (!clearOverflow && slot->overflowPending.loadRelaxed() != 0u
               && value.CURRENTTIMETAG <= slot->CURRENTTIMETAG.loadRelaxed()) {
        // 队列溢出兜底新值尚待 reconcileOverflowImages 对账：阻止旧队列样本反向覆盖断面值与品质。
        slot->BREAKLIMIT.storeRelaxed(value.BREAKLIMIT);
        return kOk;
    } else {
        slot->overflowPending.storeRelaxed(0u);
    }
    slot->REALVALUE.storeRelaxed(doubleToBits(value.REALVALUE));
    slot->STATUS.storeRelaxed(value.STATUS);
    slot->CURRENTTIMETAG.storeRelaxed(value.CURRENTTIMETAG);
    slot->BREAKLIMIT.storeRelaxed(value.BREAKLIMIT);
    return kOk;
}

WriteStatus storeYxImage(ShmHeader *header, const DigitalValue &value, int manualOverride = -1,
                         bool clearOverflow = false)
{
    bool found = false;
    DigitalSlot *slot = probe(digitalSlots(header),
                              tableSlots(header->digitalCapacity),
                              value.YXSIGNALID,
                              &DigitalSlot::YXSIGNALID,
                              &found);
    if (!found && (slot == nullptr || tableFull(header->digitalCount, header->digitalCapacity))) {
        return kNoSlot;
    }
    if (!found) {
        slot->manual.storeRelaxed(
            manualOverride >= 0 ? static_cast<quint32>(manualOverride) : 0u);
        slot->overflowPending.storeRelaxed(0u);
        slot->YXSIGNALID = value.YXSIGNALID;
        slot->REALVALUE.storeRelaxed(doubleToBits(value.REALVALUE));
        slot->STATUS.storeRelaxed(value.STATUS);
        slot->CURRENTTIMETAG.storeRelaxed(value.CURRENTTIMETAG);
        slot->unacked.storeRelaxed(value.unacked);
        publishSlot(slot, &header->digitalCount);
        return kOk;
    }
    SlotWrite<DigitalSlot> write(slot);
    if (manualOverride >= 0) {
        slot->manual.storeRelaxed(static_cast<quint32>(manualOverride));
        slot->overflowPending.storeRelaxed(0u);
    } else if (!clearOverflow && slot->overflowPending.loadRelaxed() != 0u
               && value.CURRENTTIMETAG <= slot->CURRENTTIMETAG.loadRelaxed()) {
        // 队列溢出兜底新值尚待 reconcileOverflowImages 对账：阻止旧队列样本反向覆盖断面值与品质。
        slot->unacked.storeRelaxed(value.unacked);
        return kOk;
    } else {
        slot->overflowPending.storeRelaxed(0u);
    }
    slot->REALVALUE.storeRelaxed(doubleToBits(value.REALVALUE));
    slot->STATUS.storeRelaxed(value.STATUS);
    slot->CURRENTTIMETAG.storeRelaxed(value.CURRENTTIMETAG);
    slot->unacked.storeRelaxed(value.unacked);
    return kOk;
}

// 只改遥脉断面，不进队列（writePower、成批写与 setManualPower 共用）。调用方须已持有锁。
WriteStatus storePowerImage(ShmHeader *header, const PowerValue &value, int manualOverride = -1)
{
    bool found = false;
    PowerSlot *slot = probe(powerSlots(header),
                            tableSlots(header->powerCapacity),
                            value.YMSIGNALID,
                            &PowerSlot::YMSIGNALID,
                            &found);
    if (!found && (slot == nullptr || tableFull(header->powerCount, header->powerCapacity))) {
        return kNoSlot;
    }
    if (!found) {
        slot->manual.storeRelaxed(
            manualOverride >= 0 ? static_cast<quint32>(manualOverride) : 0u);
        slot->YMSIGNALID = value.YMSIGNALID;
        slot->REALVALUE.storeRelaxed(doubleToBits(value.REALVALUE));
        slot->STATUS.storeRelaxed(value.STATUS);
        slot->CURRENTTIMETAG.storeRelaxed(value.CURRENTTIMETAG);
        publishSlot(slot, &header->powerCount);
        return kOk;
    }
    SlotWrite<PowerSlot> write(slot);
    if (manualOverride >= 0) {
        slot->manual.storeRelaxed(static_cast<quint32>(manualOverride));
    }
    slot->REALVALUE.storeRelaxed(doubleToBits(value.REALVALUE));
    slot->STATUS.storeRelaxed(value.STATUS);
    slot->CURRENTTIMETAG.storeRelaxed(value.CURRENTTIMETAG);
    return kOk;
}

// 前置写现场值（writeYc、writeYx、writeYm 与成批写共用）：断面和队列一起改，队列满时都不动。
// 新点建槽；已有的点人工状态为 0 时改断面，置数、封锁中的点只入队（scada 记下最近现场值），断面不动。
// 调用方须已持有锁。
WriteStatus storeYc(unsigned char *block, const AnalogValue &value)
{
    ShmHeader *header = shmHeader(block);
    QueueHeader *queue = queueAt(block, header->ycOffset);
    bool found = false;
    AnalogSlot *slot = probe(analogSlots(header),
                             tableSlots(header->analogCapacity),
                             value.YCSIGNALID,
                             &AnalogSlot::YCSIGNALID,
                             &found);
    if (!found && (slot == nullptr || tableFull(header->analogCount, header->analogCapacity))) {
        return kNoSlot;
    }
    // 背压：队列没有空位时，断面也不改。
    if (queueFull(queue)) {
        return kQueueFull;
    }
    const qint64 rawBits = doubleToBits(value.REALVALUE);
    const std::int64_t fieldMonoMs = systemMonotonicMs();
    if (!found) {
        slot->manual.storeRelaxed(0u);
        slot->overflowPending.storeRelaxed(0u);
        slot->YCSIGNALID = value.YCSIGNALID;
        slot->REALVALUE.storeRelaxed(rawBits);
        slot->STATUS.storeRelaxed(value.STATUS);
        slot->CURRENTTIMETAG.storeRelaxed(value.CURRENTTIMETAG);
        slot->BREAKLIMIT.storeRelaxed(0);
        slot->rawFieldValue.storeRelaxed(rawBits);
        slot->rawFieldMonoMs.storeRelaxed(fieldMonoMs);
        publishSlot(slot, &header->analogCount);
    } else {
        SlotWrite<AnalogSlot> write(slot);
        slot->overflowPending.storeRelaxed(0u);
        slot->rawFieldValue.storeRelaxed(rawBits);
        slot->rawFieldMonoMs.storeRelaxed(fieldMonoMs);
        if (slot->manual.loadRelaxed() == ManualStateNone) {
            slot->REALVALUE.storeRelaxed(rawBits);
            slot->STATUS.storeRelaxed(value.STATUS);
            slot->CURRENTTIMETAG.storeRelaxed(value.CURRENTTIMETAG);
        }
    }
    AnalogValue queued = value;
    queued.BREAKLIMIT = 0;
    queuePush(queue, recordsAt<AnalogValue>(block, header->ycOffset), queued);
    return kOk;
}

WriteStatus storeYx(unsigned char *block, const DigitalValue &value)
{
    ShmHeader *header = shmHeader(block);
    QueueHeader *queue = queueAt(block, header->yxOffset);
    bool found = false;
    DigitalSlot *slot = probe(digitalSlots(header),
                              tableSlots(header->digitalCapacity),
                              value.YXSIGNALID,
                              &DigitalSlot::YXSIGNALID,
                              &found);
    if (!found && (slot == nullptr || tableFull(header->digitalCount, header->digitalCapacity))) {
        return kNoSlot;
    }
    if (queueFull(queue)) {
        return kQueueFull;
    }
    if (!found) {
        slot->manual.storeRelaxed(0u);
        slot->overflowPending.storeRelaxed(0u);
        slot->YXSIGNALID = value.YXSIGNALID;
        slot->REALVALUE.storeRelaxed(doubleToBits(value.REALVALUE));
        slot->STATUS.storeRelaxed(value.STATUS);
        slot->CURRENTTIMETAG.storeRelaxed(value.CURRENTTIMETAG);
        slot->unacked.storeRelaxed(0);
        publishSlot(slot, &header->digitalCount);
    } else {
        SlotWrite<DigitalSlot> write(slot);
        slot->overflowPending.storeRelaxed(0u);
        if (slot->manual.loadRelaxed() == ManualStateNone) {
            slot->REALVALUE.storeRelaxed(doubleToBits(value.REALVALUE));
            slot->STATUS.storeRelaxed(value.STATUS);
            slot->CURRENTTIMETAG.storeRelaxed(value.CURRENTTIMETAG);
        }
    }
    DigitalValue queued = value;
    queued.unacked = 0;
    queuePush(queue, recordsAt<DigitalValue>(block, header->yxOffset), queued);
    return kOk;
}

// 队列溢出时前置的断面兜底写入：尊重人工置数/封锁，保留已有 BREAKLIMIT / unacked，按需推进 overflowGen。
WriteStatus storeYcImageFromField(ShmHeader *header, const AnalogValue &value,
                                  bool bumpOverflow = true)
{
    bool found = false;
    AnalogSlot *slot = probe(analogSlots(header),
                             tableSlots(header->analogCapacity),
                             value.YCSIGNALID,
                             &AnalogSlot::YCSIGNALID,
                             &found);
    if (!found && (slot == nullptr || tableFull(header->analogCount, header->analogCapacity))) {
        return kNoSlot;
    }
    const qint64 rawBits = doubleToBits(value.REALVALUE);
    const std::int64_t fieldMonoMs = systemMonotonicMs();
    if (!found) {
        slot->manual.storeRelaxed(0u);
        slot->overflowPending.storeRelaxed(1u);
        slot->YCSIGNALID = value.YCSIGNALID;
        slot->REALVALUE.storeRelaxed(rawBits);
        slot->STATUS.storeRelaxed(value.STATUS);
        slot->CURRENTTIMETAG.storeRelaxed(value.CURRENTTIMETAG);
        slot->BREAKLIMIT.storeRelaxed(0);
        slot->rawFieldValue.storeRelaxed(rawBits);
        slot->rawFieldMonoMs.storeRelaxed(fieldMonoMs);
        publishSlot(slot, &header->analogCount);
    } else {
        SlotWrite<AnalogSlot> write(slot);
        slot->rawFieldValue.storeRelaxed(rawBits);
        slot->rawFieldMonoMs.storeRelaxed(fieldMonoMs);
        if (slot->manual.loadRelaxed() == ManualStateNone) {
            slot->overflowPending.storeRelaxed(1u);
            slot->REALVALUE.storeRelaxed(rawBits);
            slot->STATUS.storeRelaxed(value.STATUS);
            slot->CURRENTTIMETAG.storeRelaxed(value.CURRENTTIMETAG);
        }
    }
    if (bumpOverflow) {
        header->overflowGen.fetchAndAddRelease(1u);
    }
    return kOk;
}

WriteStatus storeYxImageFromField(ShmHeader *header, const DigitalValue &value,
                                  bool bumpOverflow = true)
{
    bool found = false;
    DigitalSlot *slot = probe(digitalSlots(header),
                              tableSlots(header->digitalCapacity),
                              value.YXSIGNALID,
                              &DigitalSlot::YXSIGNALID,
                              &found);
    if (!found && (slot == nullptr || tableFull(header->digitalCount, header->digitalCapacity))) {
        return kNoSlot;
    }
    if (!found) {
        slot->manual.storeRelaxed(0u);
        slot->overflowPending.storeRelaxed(1u);
        slot->YXSIGNALID = value.YXSIGNALID;
        slot->REALVALUE.storeRelaxed(doubleToBits(value.REALVALUE));
        slot->STATUS.storeRelaxed(value.STATUS);
        slot->CURRENTTIMETAG.storeRelaxed(value.CURRENTTIMETAG);
        slot->unacked.storeRelaxed(0);
        publishSlot(slot, &header->digitalCount);
    } else if (slot->manual.loadRelaxed() == ManualStateNone) {
        SlotWrite<DigitalSlot> write(slot);
        slot->overflowPending.storeRelaxed(1u);
        slot->REALVALUE.storeRelaxed(doubleToBits(value.REALVALUE));
        slot->STATUS.storeRelaxed(value.STATUS);
        slot->CURRENTTIMETAG.storeRelaxed(value.CURRENTTIMETAG);
    }
    if (bumpOverflow) {
        header->overflowGen.fetchAndAddRelease(1u);
    }
    return kOk;
}

WriteStatus storePowerImageFromField(ShmHeader *header, const PowerValue &value,
                                     bool bumpOverflow = true)
{
    bool found = false;
    PowerSlot *slot = probe(powerSlots(header),
                            tableSlots(header->powerCapacity),
                            value.YMSIGNALID,
                            &PowerSlot::YMSIGNALID,
                            &found);
    if (!found && (slot == nullptr || tableFull(header->powerCount, header->powerCapacity))) {
        return kNoSlot;
    }
    if (!found) {
        slot->manual.storeRelaxed(0u);
        slot->YMSIGNALID = value.YMSIGNALID;
        slot->REALVALUE.storeRelaxed(doubleToBits(value.REALVALUE));
        slot->STATUS.storeRelaxed(value.STATUS);
        slot->CURRENTTIMETAG.storeRelaxed(value.CURRENTTIMETAG);
        publishSlot(slot, &header->powerCount);
    } else if (slot->manual.loadRelaxed() == ManualStateNone) {
        SlotWrite<PowerSlot> write(slot);
        slot->REALVALUE.storeRelaxed(doubleToBits(value.REALVALUE));
        slot->STATUS.storeRelaxed(value.STATUS);
        slot->CURRENTTIMETAG.storeRelaxed(value.CURRENTTIMETAG);
    }
    if (bumpOverflow) {
        header->overflowGen.fetchAndAddRelease(1u);
    }
    return kOk;
}

WriteStatus storeYm(unsigned char *block, const PowerValue &value)
{
    ShmHeader *header = shmHeader(block);
    QueueHeader *queue = queueAt(block, header->ymOffset);
    bool found = false;
    PowerSlot *slot = probe(powerSlots(header),
                            tableSlots(header->powerCapacity),
                            value.YMSIGNALID,
                            &PowerSlot::YMSIGNALID,
                            &found);
    if (!found && (slot == nullptr || tableFull(header->powerCount, header->powerCapacity))) {
        return kNoSlot;
    }
    // 背压与 writeYc 相同：队列没有空位时，断面也不改。
    if (queueFull(queue)) {
        return kQueueFull;
    }
    if (!found) {
        slot->manual.storeRelaxed(0u);
        slot->YMSIGNALID = value.YMSIGNALID;
        slot->REALVALUE.storeRelaxed(doubleToBits(value.REALVALUE));
        slot->STATUS.storeRelaxed(value.STATUS);
        slot->CURRENTTIMETAG.storeRelaxed(value.CURRENTTIMETAG);
        publishSlot(slot, &header->powerCount);
    } else if (slot->manual.loadRelaxed() == ManualStateNone) {
        SlotWrite<PowerSlot> write(slot);
        slot->REALVALUE.storeRelaxed(doubleToBits(value.REALVALUE));
        slot->STATUS.storeRelaxed(value.STATUS);
        slot->CURRENTTIMETAG.storeRelaxed(value.CURRENTTIMETAG);
    }
    queuePush(queue, recordsAt<PowerValue>(block, header->ymOffset), value);
    return kOk;
}

// 只压入一条队列（SOE、命令、遥控结果等不带断面的）。调用方须已持有锁。
template <typename T>
WriteStatus storeQueued(unsigned char *block, std::uint32_t offset, const T &value)
{
    QueueHeader *queue = queueAt(block, offset);
    if (queueFull(queue)) {
        return kQueueFull;
    }
    queuePush(queue, recordsAt<T>(block, offset), value);
    return kOk;
}

bool validManualState(int state)
{
    return state == ManualStateNone || state == ManualStateSet || state == ManualStateBlocked;
}

template <typename Slot>
void loadManual(const Slot *slot, int *state)
{
    *state = static_cast<int>(slot->manual.loadRelaxed());
}

// 一个点的人工状态，不加段锁。点不在断面里时 *state 为 -1。
SlotRead manualStateOf(unsigned char *block, int pointType, std::int64_t pointId, int *state)
{
    ShmHeader *header = shmHeader(block);
    *state = -1;
    if (pointType == ManualPointAnalog) {
        return readSlot(analogSlots(header), tableSlots(header->analogCapacity), pointId,
                        &AnalogSlot::YCSIGNALID, &loadManual<AnalogSlot>, state);
    }
    if (pointType == ManualPointDigital) {
        return readSlot(digitalSlots(header), tableSlots(header->digitalCapacity), pointId,
                        &DigitalSlot::YXSIGNALID, &loadManual<DigitalSlot>, state);
    }
    if (pointType == ManualPointPower) {
        return readSlot(powerSlots(header), tableSlots(header->powerCapacity), pointId,
                        &PowerSlot::YMSIGNALID, &loadManual<PowerSlot>, state);
    }
    return SlotRead::Missing;
}

// 遍历一张槽表，收集人工状态非 0 的点。lockFree 为真时不加段锁按序号锁读，有槽一直读不齐时返回假，
// 调用方持段锁再来一遍（lockFree 为假，调用方已持有锁）。缓冲分配失败抛 std::bad_alloc，由调用方接住。
template <typename Slot>
bool collectManual(const Slot *table, std::uint32_t slotCount, std::int64_t Slot::*key,
                   bool lockFree, std::vector<std::int64_t> *ids, std::vector<int> *states)
{
    for (std::uint32_t i = 0; i < slotCount; ++i) {
        const Slot *slot = &table[i];
        if (slot->occupied.loadAcquire() == 0u) {
            continue;
        }
        int manual = ManualStateNone;
        if (lockFree) {
            if (!readSlotStable(slot, &loadManual<Slot>, &manual)) {
                return false;
            }
        } else {
            manual = static_cast<int>(slot->manual.loadRelaxed());
        }
        if (manual != ManualStateNone) {
            ids->push_back(slot->*key);
            states->push_back(manual);
        }
    }
    return true;
}

void setStatus(WriteStatus *status, WriteStatus value)
{
    if (status != nullptr) {
        *status = value;
    }
}

// 把环形队列里从 start 起的 count 条记录追加到 out：最多两段连续内存，整段拷贝（记录都是 trivial 的，
// insert 按 memmove 拷）。调用方须已确认 out 的空余容量放得下 count 条，这里不会分配内存，也不会抛异常。
template <typename T>
void appendRing(std::vector<T> *out, const T *records, std::uint32_t capacity, std::uint32_t start,
                std::uint32_t count)
{
    if (count == 0u) {
        return;
    }
    const std::uint32_t first = std::min(count, capacity - start);
    out->insert(out->end(), records + start, records + start + first);
    if (count > first) {
        out->insert(out->end(), records, records + (count - first));
    }
}

// 在锁外给 out 预留到 total 条。分配不出来返回假，异常不出本模块。
template <typename T>
bool reserveSpace(std::vector<T> *out, std::size_t total)
{
    if (total > out->max_size()) {
        return false;
    }
    try {
        out->reserve(total);
    } catch (const std::exception &) {
        return false;
    }
    return true;
}

} // namespace

// 锁的次序（避免死锁）：块生存期锁 lifetime → 进程内互斥量 mutex → 段内的锁字。
//   打开、建段、附着、关闭：写锁 lifetime，再 mutex。
//   写入、出队、游标读：mutex，再段锁（Access）。
//   无锁读：读锁 lifetime（Reader）；读不齐要退回持锁读时，在读锁之内再取 Access。
struct RtdbMng::Impl {
    // 每次访问前后的守卫：先进程内 QMutex，共享后端再持有段内的锁字。
    // 加锁超时时 held() 为 false，调用方直接返回错误，不碰共享数据。
    class Access {
    public:
        explicit Access(Impl *impl)
            : m_impl(impl)
            , m_held(false)
            , m_owner(0)
        {
            m_impl->mutex.lock();
            if (!m_impl->shared) {
                m_held = true;
                return;
            }
            m_owner = m_impl->pid;
            m_held = acquireShared(m_impl->block, m_impl->bytes, m_owner, m_impl->pidStartTime);
        }

        ~Access()
        {
            if (m_held && m_impl->shared) {
                releaseShared(m_impl->block, m_owner, m_impl->pidStartTime);
            }
            m_impl->mutex.unlock();
        }

        bool held() const
        {
            return m_held;
        }

    private:
        Access(const Access &) = delete;
        Access &operator=(const Access &) = delete;

        Impl *m_impl;
        bool m_held;
        int m_owner;
    };

    // 无锁读的守卫：只持本进程的块生存期读锁（关闭、重新打开要等读完），不取 mutex，也不抢段锁。
    // 同一进程里别的线程在等段锁写入时，读断面不跟着等。
    class Reader {
    public:
        explicit Reader(Impl *impl)
            : m_locker(&impl->lifetime)
            , m_usable(impl->isBlockUsable())
        {
        }

        bool usable() const
        {
            return m_usable;
        }

    private:
        Reader(const Reader &) = delete;
        Reader &operator=(const Reader &) = delete;

        QReadLocker m_locker;
        bool m_usable;
    };

    Impl()
        : lifetime()
        , mutex()
        , block(nullptr)
        , bytes(0)
        , open(false)
        , shared(false)
        , adopted(false)
        , pid(0)
        , pidStartTime(0)
        , cachedCapacity()
    {
    }

    ~Impl()
    {
        release();
    }

    bool isBlockUsable() const
    {
        if (!open || block == nullptr) {
            return false;
        }
        const ShmHeader *header = shmHeader(block);
        return header->magic == kMagic && header->version == kVersion;
    }

    // 持段锁出队，最多 maxCount 条追加到 out 末尾，返回取出的条数。锁内按队列里的一段或两段连续记录
    // 整段拷贝；out 的空余容量不够时先放锁，按本轮实际可读条数 n 在锁外预留（避免大 maxCount 下过度分配），
    // 再加锁按可用容量拷贝。锁内不分配内存。
    template <typename T>
    int popBatch(std::uint32_t ShmHeader::*offsetField, std::vector<T> *out, int maxCount,
                 WriteStatus *status)
    {
        if (out == nullptr || maxCount <= 0) {
            setStatus(status, kBadArgument);
            return 0;
        }
        for (int round = 0; round < 2; ++round) {
            std::size_t reserveTo = 0;
            {
                Access access(this);
                if (!access.held()) {
                    setStatus(status, kSystemError);
                    return 0;
                }
                if (!isBlockUsable()) {
                    setStatus(status, kNotOpen);
                    return 0;
                }
                const std::uint32_t offset = shmHeader(block)->*offsetField;
                QueueHeader *queue = queueAt(block, offset);
                const std::uint32_t avail =
                    std::min(queue->count, static_cast<std::uint32_t>(maxCount));
                if (avail == 0u) {
                    setStatus(status, kOk);
                    return 0;
                }
                const std::size_t freeCap = out->capacity() - out->size();
                if (freeCap >= avail || round == 1) {
                    const std::uint32_t take = static_cast<std::uint32_t>(
                        std::min<std::size_t>(avail, freeCap));
                    appendRing(out, recordsAt<T>(block, offset), queue->capacity, queue->head, take);
                    std::uint32_t nextHead = queue->head + take;
                    if (nextHead >= queue->capacity) {
                        nextHead -= queue->capacity;
                    }
                    orderedWriteU32(&queue->head, nextHead);
                    orderedWriteU32(&queue->count, queue->count - take);
                    std::atomic_thread_fence(std::memory_order_release);
                    setStatus(status, kOk);
                    return static_cast<int>(take);
                }
                const std::size_t need = static_cast<std::size_t>(avail);
                if (need > out->max_size() - out->size()) {
                    setStatus(status, kNoMemory);
                    return 0;
                }
                reserveTo = out->size() + need;
            }
            if (!reserveSpace(out, reserveTo)) {
                setStatus(status, kNoMemory);
                return 0;
            }
        }
        setStatus(status, kOk);
        return 0;
    }

    // 只读游标读：从 cursor->next 起最多读 maxCount 条放进 out（先清空），不动 head 与 count。
    // 读者落后到已经被覆盖的位置时，跳过的条数写进 *lost，从仍然有效的最老一条读起。
    // 没有新记录时不分配内存；有新记录而 out 的容量不够时，按实际条数在锁外预留再读。
    template <typename T>
    int readQueueSince(std::uint32_t ShmHeader::*offsetField,
                       QueueCursor *cursor,
                       std::vector<T> *out,
                       int maxCount,
                       std::uint64_t *lost,
                       WriteStatus *status)
    {
        if (cursor == nullptr || out == nullptr || lost == nullptr || maxCount <= 0) {
            setStatus(status, kBadArgument);
            return 0;
        }
        *lost = 0;
        out->clear();
        for (int round = 0; round < 2; ++round) {
            std::size_t reserveTo = 0;
            {
                Access access(this);
                if (!access.held()) {
                    setStatus(status, kSystemError);
                    return 0;
                }
                if (!isBlockUsable()) {
                    setStatus(status, kNotOpen);
                    return 0;
                }
                const std::uint32_t offset = shmHeader(block)->*offsetField;
                const QueueHeader *queue = queueAt(block, offset);
                const std::uint64_t capacity = queue->capacity;
                if (capacity == 0) {
                    setStatus(status, kOk);
                    return 0;
                }
                const std::uint64_t pushed = queue->pushed;
                const std::uint64_t oldest = pushed > capacity ? pushed - capacity : 0;
                std::uint64_t position = std::min(cursor->next, pushed);
                std::uint64_t skipped = 0;
                if (position < oldest) {
                    skipped = oldest - position;
                    position = oldest;
                }
                const std::uint64_t avail =
                    std::min(pushed - position, static_cast<std::uint64_t>(maxCount));
                if (avail == 0) {
                    cursor->next = position;
                    *lost = skipped;
                    setStatus(status, kOk);
                    return 0;
                }
                if (out->capacity() >= avail || round == 1) {
                    const std::uint32_t take = static_cast<std::uint32_t>(
                        std::min<std::uint64_t>(avail, out->capacity()));
                    appendRing(out, recordsAt<T>(block, offset), static_cast<std::uint32_t>(capacity),
                               static_cast<std::uint32_t>(position % capacity), take);
                    cursor->next = position + take;
                    *lost = skipped;
                    setStatus(status, kOk);
                    return static_cast<int>(take);
                }
                reserveTo = static_cast<std::size_t>(avail);
            }
            if (!reserveSpace(out, reserveTo)) {
                setStatus(status, kNoMemory);
                return 0;
            }
        }
        setStatus(status, kOk);
        return 0;
    }

    // 成批写：每 kBatchChunk 条持一次段锁，每条交给 store。kNoSlot 的那条跳过接着写；stopOnFull 时
    // kQueueFull 停下（队列满了，后面的也写不进）；加锁超时、未打开停下。返回写成的条数，
    // *status 全部写成为 kOk，否则是最后一次被拒的原因；*processed 是已处理下标（停下时从此处重发）。
    template <typename T, typename Store>
    int writeChunked(const std::vector<T> &values, bool stopOnFull, Store store,
                     WriteStatus *status, std::size_t *processed = nullptr)
    {
        setStatus(status, kOk);
        if (processed != nullptr) {
            *processed = 0;
        }
        int written = 0;
        std::size_t next = 0;
        while (next < values.size()) {
            Access access(this);
            if (!access.held()) {
                setStatus(status, kSystemError);
                if (processed != nullptr) {
                    *processed = next;
                }
                return written;
            }
            if (!isBlockUsable()) {
                setStatus(status, kNotOpen);
                if (processed != nullptr) {
                    *processed = next;
                }
                return written;
            }
            const std::size_t end =
                std::min(values.size(), next + static_cast<std::size_t>(RtdbMng::kBatchChunk));
            for (; next < end; ++next) {
                const WriteStatus result = store(block, values[next]);
                if (result == kOk) {
                    written += 1;
                    continue;
                }
                setStatus(status, result);
                if (result == kQueueFull && stopOnFull) {
                    if (processed != nullptr) {
                        *processed = next;
                    }
                    return written;
                }
            }
        }
        if (processed != nullptr) {
            *processed = next;
        }
        return written;
    }

    // 读一个点的断面：先无锁读，读不齐（写者崩在半路）再持段锁读，持段锁会接管并修复。
    // 调用方须已持有 Reader。
    template <typename Slot, typename Value>
    bool readPoint(Slot *(*tableOf)(ShmHeader *), std::uint32_t ShmHeader::*capacityField,
                   std::int64_t Slot::*key, void (*load)(const Slot *, Value *), std::int64_t id,
                   Value *out, WriteStatus *status)
    {
        ShmHeader *header = shmHeader(block);
        const std::uint32_t slotCount = tableSlots(header->*capacityField);
        const SlotRead result = readSlot(tableOf(header), slotCount, id, key, load, out);
        if (result != SlotRead::Busy) {
            setStatus(status, kOk);
            return result == SlotRead::Found;
        }
        Access access(this);
        if (!access.held()) {
            setStatus(status, kSystemError);
            return false;
        }
        if (!isBlockUsable()) {
            setStatus(status, kNotOpen);
            return false;
        }
        setStatus(status, kOk);
        return readSlotLocked(tableOf(header), slotCount, id, key, load, out);
    }

    // 按 ID 列表读断面：ids 为空立即返回；缓冲在读之前分配好（分配不出来返回 kNoMemory），
    // 逐点无锁读，仅把读不齐的下标记录下来，退回持段锁时只重读这些点，不在锁内全量重探缺失点。
    template <typename Slot, typename Value>
    int readPoints(Slot *(*tableOf)(ShmHeader *), std::uint32_t ShmHeader::*capacityField,
                   std::int64_t Slot::*key, void (*load)(const Slot *, Value *),
                   const std::vector<std::int64_t> &ids, std::vector<Value> *out,
                   std::vector<bool> *found, WriteStatus *status)
    {
        if (out == nullptr || found == nullptr) {
            setStatus(status, kBadArgument);
            return 0;
        }
        if (ids.empty()) {
            out->clear();
            found->clear();
            setStatus(status, kOk);
            return 0;
        }
        try {
            out->assign(ids.size(), Value());
            found->assign(ids.size(), false);
        } catch (const std::exception &) {
            out->clear();
            found->clear();
            setStatus(status, kNoMemory);
            return 0;
        }
        Reader reader(this);
        if (!reader.usable()) {
            setStatus(status, kNotOpen);
            return 0;
        }
        ShmHeader *header = shmHeader(block);
        Slot *table = tableOf(header);
        const std::uint32_t slotCount = tableSlots(header->*capacityField);
        int hits = 0;
        std::vector<std::size_t> busyIndices;
        try {
            for (std::size_t i = 0; i < ids.size(); ++i) {
                const SlotRead result = readSlot(table, slotCount, ids[i], key, load, &(*out)[i]);
                if (result == SlotRead::Found) {
                    (*found)[i] = true;
                    hits += 1;
                } else if (result == SlotRead::Busy) {
                    busyIndices.push_back(i);
                }
            }
        } catch (const std::exception &) {
            std::fill(found->begin(), found->end(), false);
            setStatus(status, kNoMemory);
            return 0;
        }
        if (!busyIndices.empty()) {
            Access access(this);
            if (!access.held() || !isBlockUsable()) {
                std::fill(found->begin(), found->end(), false);
                setStatus(status, access.held() ? kNotOpen : kSystemError);
                return 0;
            }
            for (std::size_t k = 0; k < busyIndices.size(); ++k) {
                const std::size_t i = busyIndices[k];
                if (readSlotLocked(table, slotCount, ids[i], key, load, &(*out)[i])) {
                    (*found)[i] = true;
                    hits += 1;
                }
            }
        }
        setStatus(status, kOk);
        return hits;
    }

    // 附着 segment（已设好键）上已有的段并校验。调用方须已持有 lifetime 写锁与 mutex。
    WriteStatus attachExisting()
    {
        if (!segment.attach()) {
            return segment.error() == QSharedMemory::NotFound ? kNoSegment : kSystemError;
        }
        const int size = segment.size();
        unsigned char *data = static_cast<unsigned char *>(segment.data());
        if (data == nullptr || size < static_cast<int>(sizeof(ShmHeader))) {
            segment.detach();
            return kBadLayout;
        }
        // 无人使用的残留段（Linux 上宿主被强制结束后留下的）按段不存在处理，与 Windows 一致。
        // 分离后挂接数为 0，Qt 随即删除它。
        if (orphanedSegment(segment)) {
            segment.detach();
            return kNoSegment;
        }
        // 已发布的旧版/异构段在抢锁前即拒绝，避免向不兼容布局写锁字或触发接管修复造成越界。
        const ShmHeader *peek = shmHeader(data);
        if (peek->magic != 0) {
            std::atomic_thread_fence(std::memory_order_acquire);
            if (peek->magic != kMagic
                || peek->version != kVersion
                || peek->headerBytes != sizeof(ShmHeader)) {
                segment.detach();
                return kBadLayout;
            }
        }
        // 校验头要在锁内做，否则可能读到创建方写到一半的头。
        const int self = currentPid();
        const qint64 selfStart = processStartTime(self);
        const std::uint64_t mappedBytes = static_cast<std::uint64_t>(size);
        if (!acquireShared(data, mappedBytes, self, selfStart)) {
            segment.detach();
            return kSystemError;
        }
        const ShmHeader *header = shmHeader(data);
        // 宿主刚建出全零段尚未进入 publish() 时被附着方抢先拿到锁：按段尚未就绪处理，供上层重试。
        if (header->magic == 0 && header->version == 0) {
            releaseShared(data, self, selfStart);
            segment.detach();
            return kNoSegment;
        }
        const bool valid = headerUsable(data, mappedBytes);
        const std::uint32_t total = valid ? header->totalBytes : 0;
        const Capacity cap = valid ? capacityOf(header) : Capacity();
        releaseShared(data, self, selfStart);
        if (!valid) {
            segment.detach();
            return kBadLayout;
        }
        block = data;
        bytes = total;
        open = true;
        shared = true;
        pid = self;
        pidStartTime = selfStart;
        cachedCapacity = cap;
        return kOk;
    }

    // 释放本进程持有的块或映射。调用方须已持有 lifetime 写锁与 mutex（析构时除外）。
    void release()
    {
        if (shared) {
            segment.detach();
        } else {
            delete [] block;
        }
        block = nullptr;
        bytes = 0;
        open = false;
        shared = false;
        adopted = false;
        cachedCapacity = Capacity();
    }

    // 块生存期锁：无锁读者持读锁，换块（打开、关闭）持写锁。
    QReadWriteLock lifetime;
    QMutex mutex;
    unsigned char *block;
    std::uint32_t bytes;
    bool open;
    bool shared;
    // createShared 接管了已有的段（宿主重启时别的进程还附着着），见 RtdbMng::adoptedSegment。
    bool adopted;
    // 写进锁字的进程号与启动时刻，建段、附着时取一次，免得每次加锁都做一次系统调用。
    int pid;
    qint64 pidStartTime;
    // 打开/附着时记录一次的不可变容量，供本地容量查询。
    Capacity cachedCapacity;
    QSharedMemory segment;
};

const int RtdbMng::kBatchChunk;
const std::int64_t RtdbMng::kRoleLeaseTtlMs;

RtdbMng &RtdbMng::instance()
{
    static RtdbMng memory;
    return memory;
}

RtdbMng::RtdbMng()
    : m_impl(new Impl())
{
}

RtdbMng::~RtdbMng()
{
    delete m_impl;
    m_impl = nullptr;
}

bool RtdbMng::validInstanceName(const std::string &instanceName)
{
    if (instanceName.empty() || instanceName.size() > kMaxInstanceName) {
        return false;
    }
    for (std::size_t i = 0; i < instanceName.size(); ++i) {
        const char c = instanceName[i];
        const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        const bool digit = (c >= '0' && c <= '9');
        if (!letter && !digit && c != '_' && c != '-') {
            return false;
        }
    }
    return true;
}

bool RtdbMng::usable() const
{
    return m_impl != nullptr && m_impl->isBlockUsable();
}

WriteStatus RtdbMng::open(const Capacity &capacity)
{
    QWriteLocker lifetimeLocker(&m_impl->lifetime);
    QMutexLocker locker(&m_impl->mutex);
    if (m_impl->open) {
        return kAlreadyOpen;
    }
    Layout layout;
    std::memset(&layout, 0, sizeof(layout));
    if (!plan(capacity, &layout)) {
        return kBadArgument;
    }
    unsigned char *block = new (std::nothrow) unsigned char[layout.total];
    if (block == nullptr) {
        return kNoMemory;
    }
    std::memset(block, 0, layout.total);
    publish(block, capacity, layout);
    m_impl->block = block;
    m_impl->bytes = layout.total;
    m_impl->open = true;
    m_impl->shared = false;
    m_impl->cachedCapacity = capacity;
    return kOk;
}

WriteStatus RtdbMng::createShared(const std::string &instanceName, const Capacity &capacity)
{
    if (!validInstanceName(instanceName)) {
        return kBadArgument;
    }
    Layout layout;
    std::memset(&layout, 0, sizeof(layout));
    if (!plan(capacity, &layout) || !fitsInt(layout.total)) {
        return kBadArgument;
    }
    QWriteLocker lifetimeLocker(&m_impl->lifetime);
    QMutexLocker locker(&m_impl->mutex);
    if (m_impl->open) {
        return kAlreadyOpen;
    }
    configureSegmentKey(&m_impl->segment, instanceName, true);
    bool created = m_impl->segment.create(static_cast<int>(layout.total));
    // 先记下建段失败的原因：reclaimOrphan 会附着、分离一次，把 error() 换掉。
    bool exists = !created && m_impl->segment.error() == QSharedMemory::AlreadyExists;
    if (exists && reclaimOrphan(&m_impl->segment)) {
        created = m_impl->segment.create(static_cast<int>(layout.total));
        exists = !created && m_impl->segment.error() == QSharedMemory::AlreadyExists;
    }
    if (exists) {
        // 同名段还有进程附着着：宿主重启了，前置、scada 等还在用这个段。接管它接着当宿主，
        // 段里的断面、队列都不动，现场数据不断、不跳；容量以现有段为准。
        // 布局对不上（只换了一部分程序的版本）时返回 kBadLayout，要先停掉全部进程。
        const WriteStatus adopted = m_impl->attachExisting();
        if (adopted == kOk) {
            m_impl->adopted = true;
            return kOk;
        }
        if (adopted == kNoSegment) {
            // 判断存在到附着的间隙里最后一个附着者正好退出，段已回收；再尝试创建一次。
            created = m_impl->segment.create(static_cast<int>(layout.total));
            if (!created) {
                return m_impl->segment.error() == QSharedMemory::AlreadyExists
                    ? kAlreadyOpen
                    : kSystemError;
            }
        } else {
            return adopted == kBadLayout ? kBadLayout : kAlreadyOpen;
        }
    }
    if (!created) {
        return kSystemError;
    }
    // 新段由系统清零，锁字为零。先占锁再写头，附着方要么拿不到锁，要么看到写完的头。
    unsigned char *block = static_cast<unsigned char *>(m_impl->segment.data());
    const int self = currentPid();
    const qint64 selfStart = processStartTime(self);
    if (block == nullptr || !acquireShared(block, layout.total, self, selfStart)) {
        m_impl->segment.detach();
        return kSystemError;
    }
    publish(block, capacity, layout);
    releaseShared(block, self, selfStart);
    m_impl->block = block;
    m_impl->bytes = layout.total;
    m_impl->open = true;
    m_impl->shared = true;
    m_impl->pid = self;
    m_impl->pidStartTime = selfStart;
    m_impl->cachedCapacity = capacity;
    return kOk;
}

WriteStatus RtdbMng::attachShared(const std::string &instanceName)
{
    if (!validInstanceName(instanceName)) {
        return kBadArgument;
    }
    QWriteLocker lifetimeLocker(&m_impl->lifetime);
    QMutexLocker locker(&m_impl->mutex);
    if (m_impl->open) {
        return kAlreadyOpen;
    }
    configureSegmentKey(&m_impl->segment, instanceName, false);
    if (!hostSegmentPresent(m_impl->segment)) {
        return kNoSegment;
    }
    return m_impl->attachExisting();
}

bool RtdbMng::adoptedSegment() const
{
    Impl::Reader reader(m_impl);
    return reader.usable() && m_impl->adopted;
}

void RtdbMng::close()
{
    QWriteLocker lifetimeLocker(&m_impl->lifetime);
    QMutexLocker locker(&m_impl->mutex);
    m_impl->release();
}

bool RtdbMng::isOpen() const
{
    Impl::Reader reader(m_impl);
    return reader.usable();
}

bool RtdbMng::isShared() const
{
    Impl::Reader reader(m_impl);
    return reader.usable() && m_impl->shared;
}

std::uint32_t RtdbMng::sharedBytes() const
{
    Impl::Reader reader(m_impl);
    return reader.usable() ? m_impl->bytes : 0;
}

Capacity RtdbMng::capacity() const
{
    Impl::Reader reader(m_impl);
    return reader.usable() ? m_impl->cachedCapacity : Capacity();
}

// 接管次数只在持锁时原子递增，这里无锁原子读取：避免持锁者长时间不放时超时返回 0，
// 把「读不到」和「次数为 0」混在一起。
std::uint32_t RtdbMng::takeoverCount() const
{
    Impl::Reader reader(m_impl);
    if (!reader.usable() || !m_impl->shared) {
        return 0;
    }
    return shmHeader(m_impl->block)->takeoverCount.loadAcquire();
}

// 持段锁写配置版本，用无符号序号锁 configSeq 包住两个字段，configStamp 无锁读出一致的一对。
WriteStatus RtdbMng::publishConfigVersion(std::int64_t version)
{
    Impl::Access access(m_impl);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    ShmHeader *header = shmHeader(m_impl->block);
    const quint32 generation = header->configGeneration.loadRelaxed();
    if (generation != 0u && header->configVersion.loadRelaxed() == version) {
        return kOk;
    }
    // 绕回 0 会被当成「还没读到」，跳过它（无符号加一绕回无 UB）。
    const quint32 nextGeneration = generation + 1u == 0u ? 1u : generation + 1u;
    const quint32 seq = header->configSeq.loadRelaxed();
    header->configSeq.storeRelaxed(seq + 1u);
    std::atomic_thread_fence(std::memory_order_release);
    header->configVersion.storeRelaxed(version);
    header->configGeneration.storeRelaxed(nextGeneration);
    header->configSeq.storeRelease(seq + 2u);
    return kOk;
}

ConfigStamp RtdbMng::configStamp() const
{
    ConfigStamp stamp;
    Impl::Reader reader(m_impl);
    if (!reader.usable()) {
        return stamp;
    }
    const ShmHeader *header = shmHeader(m_impl->block);
    for (int attempt = 0; attempt < kSeqReadTries; ++attempt) {
        if (attempt >= kSeqSpinTries) {
            QThread::yieldCurrentThread();
        }
        const quint32 before = header->configSeq.loadAcquire();
        if ((before & 1u) != 0u) {
            continue;
        }
        const quint32 generation = header->configGeneration.loadRelaxed();
        const qint64 version = header->configVersion.loadRelaxed();
        std::atomic_thread_fence(std::memory_order_acquire);
        if (header->configSeq.loadRelaxed() == before) {
            stamp.generation = generation;
            stamp.version = version;
            return stamp;
        }
    }
    // 一直读不齐：宿主写到一半崩了。持段锁读，持锁时会接管并把序号改回偶数。
    Impl::Access access(m_impl);
    if (access.held() && usable()) {
        stamp.generation = header->configGeneration.loadRelaxed();
        stamp.version = header->configVersion.loadRelaxed();
    }
    return stamp;
}

// 心跳是一个 64 位原子字，无锁写，前置每秒写一次不再抢段锁。
WriteStatus RtdbMng::beatData(std::int64_t nowMs)
{
    if (nowMs <= 0) {
        return kBadArgument;
    }
    Impl::Reader reader(m_impl);
    if (!reader.usable()) {
        return kNotOpen;
    }
    shmHeader(m_impl->block)->dataBeatMs.storeRelease(nowMs);
    return kOk;
}

std::int64_t RtdbMng::dataBeatMs() const
{
    Impl::Reader reader(m_impl);
    if (!reader.usable()) {
        return 0;
    }
    return shmHeader(m_impl->block)->dataBeatMs.loadAcquire();
}

// 无锁读心跳，不会因为别的进程占着段锁而把「读不到」当成「没停」。未打开、从没写过心跳时为假。
bool RtdbMng::dataStale(std::int64_t nowMs) const
{
    Impl::Reader reader(m_impl);
    if (!reader.usable()) {
        return false;
    }
    const std::int64_t beat = shmHeader(m_impl->block)->dataBeatMs.loadAcquire();
    if (beat <= 0) {
        return false;
    }
    // 既判超时未刷新，也防墙上时钟大幅回拨期间前置停摆被掩盖（无符号作差避免溢出）。
    const std::uint64_t diff = nowMs >= beat
        ? static_cast<std::uint64_t>(nowMs) - static_cast<std::uint64_t>(beat)
        : static_cast<std::uint64_t>(beat) - static_cast<std::uint64_t>(nowMs);
    return diff > static_cast<std::uint64_t>(kDataSilentMs);
}

WriteStatus RtdbMng::writeYc(const AnalogValue &value)
{
    Impl::Access access(m_impl);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    return storeYc(m_impl->block, value);
}

WriteStatus RtdbMng::writeYx(const DigitalValue &value)
{
    Impl::Access access(m_impl);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    return storeYx(m_impl->block, value);
}

WriteStatus RtdbMng::writeSoe(const SoeValue &value)
{
    Impl::Access access(m_impl);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    return storeQueued(m_impl->block, shmHeader(m_impl->block)->soeOffset, value);
}

WriteStatus RtdbMng::writeCommand(const CommandValue &value)
{
    Impl::Access access(m_impl);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    CommandValue stamped = value;
    if (stamped.CURRENTTIMETAG == 0) {
        stamped.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    }
    return storeQueued(m_impl->block, shmHeader(m_impl->block)->cmdOffset, stamped);
}

int RtdbMng::writeYcBatch(const std::vector<AnalogValue> &values, WriteStatus *lastStatus,
                          std::size_t *processed)
{
    return m_impl->writeChunked(values, true, &storeYc, lastStatus, processed);
}

int RtdbMng::writeYxBatch(const std::vector<DigitalValue> &values, WriteStatus *lastStatus,
                          std::size_t *processed)
{
    return m_impl->writeChunked(values, true, &storeYx, lastStatus, processed);
}

int RtdbMng::writeYmBatch(const std::vector<PowerValue> &values, WriteStatus *lastStatus,
                          std::size_t *processed)
{
    return m_impl->writeChunked(values, true, &storeYm, lastStatus, processed);
}

int RtdbMng::writeSoeBatch(const std::vector<SoeValue> &values, WriteStatus *lastStatus,
                           std::size_t *processed)
{
    return m_impl->writeChunked(
        values, true,
        [](unsigned char *block, const SoeValue &value) {
            return storeQueued(block, shmHeader(block)->soeOffset, value);
        },
        lastStatus, processed);
}

bool RtdbMng::readYc(std::int64_t ycSignalId, AnalogValue *out, WriteStatus *status) const
{
    if (out == nullptr) {
        setStatus(status, kBadArgument);
        return false;
    }
    Impl::Reader reader(m_impl);
    if (!reader.usable()) {
        setStatus(status, kNotOpen);
        return false;
    }
    return m_impl->readPoint(&analogSlots, &ShmHeader::analogCapacity, &AnalogSlot::YCSIGNALID,
                             &loadAnalog, ycSignalId, out, status);
}

bool RtdbMng::readYx(std::int64_t yxSignalId, DigitalValue *out, WriteStatus *status) const
{
    if (out == nullptr) {
        setStatus(status, kBadArgument);
        return false;
    }
    Impl::Reader reader(m_impl);
    if (!reader.usable()) {
        setStatus(status, kNotOpen);
        return false;
    }
    return m_impl->readPoint(&digitalSlots, &ShmHeader::digitalCapacity, &DigitalSlot::YXSIGNALID,
                             &loadDigital, yxSignalId, out, status);
}

bool RtdbMng::readPower(std::int64_t ymSignalId, PowerValue *out, WriteStatus *status) const
{
    if (out == nullptr) {
        setStatus(status, kBadArgument);
        return false;
    }
    Impl::Reader reader(m_impl);
    if (!reader.usable()) {
        setStatus(status, kNotOpen);
        return false;
    }
    return m_impl->readPoint(&powerSlots, &ShmHeader::powerCapacity, &PowerSlot::YMSIGNALID,
                             &loadPower, ymSignalId, out, status);
}

int RtdbMng::readYcBatch(const std::vector<std::int64_t> &ids,
                         std::vector<AnalogValue> *out,
                         std::vector<bool> *found,
                         WriteStatus *status) const
{
    return m_impl->readPoints(&analogSlots, &ShmHeader::analogCapacity, &AnalogSlot::YCSIGNALID,
                              &loadAnalog, ids, out, found, status);
}

int RtdbMng::readYcRawBatch(const std::vector<std::int64_t> &ids,
                            std::vector<AnalogRawValue> *out,
                            std::vector<bool> *found,
                            WriteStatus *status) const
{
    return m_impl->readPoints(&analogSlots, &ShmHeader::analogCapacity, &AnalogSlot::YCSIGNALID,
                              &loadAnalogRaw, ids, out, found, status);
}

int RtdbMng::readYxBatch(const std::vector<std::int64_t> &ids,
                         std::vector<DigitalValue> *out,
                         std::vector<bool> *found,
                         WriteStatus *status) const
{
    return m_impl->readPoints(&digitalSlots, &ShmHeader::digitalCapacity, &DigitalSlot::YXSIGNALID,
                              &loadDigital, ids, out, found, status);
}

int RtdbMng::readPowerBatch(const std::vector<std::int64_t> &ids,
                            std::vector<PowerValue> *out,
                            std::vector<bool> *found,
                            WriteStatus *status) const
{
    return m_impl->readPoints(&powerSlots, &ShmHeader::powerCapacity, &PowerSlot::YMSIGNALID,
                              &loadPower, ids, out, found, status);
}

bool RtdbMng::popYc(AnalogValue *out)
{
    Impl::Access access(m_impl);
    if (!access.held() || !usable()) {
        return false;
    }
    return queuePop<AnalogValue>(m_impl->block, shmHeader(m_impl->block)->ycOffset, out);
}

bool RtdbMng::popYx(DigitalValue *out)
{
    Impl::Access access(m_impl);
    if (!access.held() || !usable()) {
        return false;
    }
    return queuePop<DigitalValue>(m_impl->block, shmHeader(m_impl->block)->yxOffset, out);
}

int RtdbMng::popYcBatch(std::vector<AnalogValue> *out, int maxCount, WriteStatus *status)
{
    return m_impl->popBatch(&ShmHeader::ycOffset, out, maxCount, status);
}

int RtdbMng::popYxBatch(std::vector<DigitalValue> *out, int maxCount, WriteStatus *status)
{
    return m_impl->popBatch(&ShmHeader::yxOffset, out, maxCount, status);
}

int RtdbMng::popSoeBatch(std::vector<SoeValue> *out, int maxCount, WriteStatus *status)
{
    return m_impl->popBatch(&ShmHeader::soeOffset, out, maxCount, status);
}

bool RtdbMng::popSoe(SoeValue *out)
{
    Impl::Access access(m_impl);
    if (!access.held() || !usable()) {
        return false;
    }
    return queuePop<SoeValue>(m_impl->block, shmHeader(m_impl->block)->soeOffset, out);
}

bool RtdbMng::popCommand(CommandValue *out)
{
    Impl::Access access(m_impl);
    if (!access.held() || !usable()) {
        return false;
    }
    return queuePop<CommandValue>(m_impl->block, shmHeader(m_impl->block)->cmdOffset, out);
}

int RtdbMng::queueCount(QueueKind kind) const
{
    Impl::Access access(m_impl);
    if (!access.held() || !usable()) {
        return 0;
    }
    return depthOf(m_impl->block, kind);
}

int RtdbMng::ycCount() const
{
    return queueCount(kQueueYc);
}

int RtdbMng::yxCount() const
{
    return queueCount(kQueueYx);
}

int RtdbMng::soeCount() const
{
    return queueCount(kQueueSoe);
}

int RtdbMng::commandCount() const
{
    return queueCount(kQueueCommand);
}

// 已占用槽数是段头里的原子字，无锁读。
int RtdbMng::analogCount() const
{
    Impl::Reader reader(m_impl);
    return reader.usable() ? static_cast<int>(shmHeader(m_impl->block)->analogCount.loadAcquire())
                           : 0;
}

int RtdbMng::digitalCount() const
{
    Impl::Reader reader(m_impl);
    return reader.usable() ? static_cast<int>(shmHeader(m_impl->block)->digitalCount.loadAcquire())
                           : 0;
}

int RtdbMng::powerCount() const
{
    Impl::Reader reader(m_impl);
    return reader.usable() ? static_cast<int>(shmHeader(m_impl->block)->powerCount.loadAcquire())
                           : 0;
}

WriteStatus RtdbMng::updateYcImage(const AnalogValue &value)
{
    Impl::Access access(m_impl);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    return storeYcImage(shmHeader(m_impl->block), value);
}

WriteStatus RtdbMng::updateYxImage(const DigitalValue &value)
{
    Impl::Access access(m_impl);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    return storeYxImage(shmHeader(m_impl->block), value);
}

WriteStatus RtdbMng::updateYcImageFromField(const AnalogValue &value)
{
    Impl::Access access(m_impl);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    return storeYcImageFromField(shmHeader(m_impl->block), value);
}

WriteStatus RtdbMng::updateYxImageFromField(const DigitalValue &value)
{
    Impl::Access access(m_impl);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    return storeYxImageFromField(shmHeader(m_impl->block), value);
}

WriteStatus RtdbMng::updatePowerImageFromField(const PowerValue &value)
{
    Impl::Access access(m_impl);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    return storePowerImageFromField(shmHeader(m_impl->block), value);
}

int RtdbMng::updateYcImagesFromField(const std::vector<AnalogValue> &values, WriteStatus *status)
{
    const int written = m_impl->writeChunked(
        values, false,
        [](unsigned char *block, const AnalogValue &value) {
            return storeYcImageFromField(shmHeader(block), value, false);
        },
        status);
    if (written > 0) {
        recordQueueOverflow();
    }
    return written;
}

int RtdbMng::updateYxImagesFromField(const std::vector<DigitalValue> &values, WriteStatus *status)
{
    const int written = m_impl->writeChunked(
        values, false,
        [](unsigned char *block, const DigitalValue &value) {
            return storeYxImageFromField(shmHeader(block), value, false);
        },
        status);
    if (written > 0) {
        recordQueueOverflow();
    }
    return written;
}

int RtdbMng::updatePowerImagesFromField(const std::vector<PowerValue> &values, WriteStatus *status)
{
    const int written = m_impl->writeChunked(
        values, false,
        [](unsigned char *block, const PowerValue &value) {
            return storePowerImageFromField(shmHeader(block), value, false);
        },
        status);
    if (written > 0) {
        recordQueueOverflow();
    }
    return written;
}

void RtdbMng::recordQueueOverflow()
{
    Impl::Reader reader(m_impl);
    if (!reader.usable()) {
        return;
    }
    shmHeader(m_impl->block)->overflowGen.fetchAndAddRelease(1u);
}

int RtdbMng::updateYcImages(const std::vector<AnalogValue> &values, WriteStatus *status,
                            bool clearOverflow)
{
    return m_impl->writeChunked(
        values, false,
        [clearOverflow](unsigned char *block, const AnalogValue &value) {
            return storeYcImage(shmHeader(block), value, -1, clearOverflow);
        },
        status);
}

int RtdbMng::updateYxImages(const std::vector<DigitalValue> &values, WriteStatus *status,
                            bool clearOverflow)
{
    return m_impl->writeChunked(
        values, false,
        [clearOverflow](unsigned char *block, const DigitalValue &value) {
            return storeYxImage(shmHeader(block), value, -1, clearOverflow);
        },
        status);
}

WriteStatus RtdbMng::writePower(const PowerValue &value)
{
    Impl::Access access(m_impl);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    return storePowerImage(shmHeader(m_impl->block), value);
}

int RtdbMng::writePowers(const std::vector<PowerValue> &values, WriteStatus *status)
{
    return m_impl->writeChunked(
        values, false,
        [](unsigned char *block, const PowerValue &value) {
            return storePowerImage(shmHeader(block), value);
        },
        status);
}

WriteStatus RtdbMng::writeControlResult(const ControlResult &value)
{
    Impl::Access access(m_impl);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    return storeQueued(m_impl->block, shmHeader(m_impl->block)->controlResultOffset, value);
}

bool RtdbMng::popControlResult(ControlResult *out)
{
    Impl::Access access(m_impl);
    if (!access.held() || !usable()) {
        return false;
    }
    return queuePop<ControlResult>(m_impl->block, shmHeader(m_impl->block)->controlResultOffset,
                                   out);
}

int RtdbMng::controlResultCount() const
{
    return queueCount(kQueueControlResult);
}

WriteStatus RtdbMng::writeControlDown(const CommandValue &value)
{
    Impl::Access access(m_impl);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    const std::uint32_t nowMono32 = static_cast<std::uint32_t>(systemMonotonicMs());
    const std::int64_t nowEpochMs = QDateTime::currentMSecsSinceEpoch();
    return storeDownCommand(m_impl->block, shmHeader(m_impl->block)->controlDownOffset, value,
                            nowMono32, nowEpochMs);
}

bool RtdbMng::popControlDown(CommandValue *out)
{
    if (out == nullptr) {
        return false;
    }
    Impl::Access access(m_impl);
    if (!access.held() || !usable()) {
        return false;
    }
    const std::uint32_t nowMono32 = static_cast<std::uint32_t>(systemMonotonicMs());
    const std::int64_t nowEpochMs = QDateTime::currentMSecsSinceEpoch();
    return popDownCommand(m_impl->block, shmHeader(m_impl->block)->controlDownOffset, out,
                          nowMono32, nowEpochMs);
}

bool RtdbMng::popControlDownForTargets(const ControlTargetKey *sortedTargets,
                                       std::size_t targetCount,
                                       CommandValue *out)
{
    if (out == nullptr || targetCount == 0 || sortedTargets == nullptr) {
        return false;
    }
    Impl::Access access(m_impl);
    if (!access.held() || !usable()) {
        return false;
    }
    const std::uint32_t nowMono32 = static_cast<std::uint32_t>(systemMonotonicMs());
    const std::int64_t nowEpochMs = QDateTime::currentMSecsSinceEpoch();
    return popDownCommandForTargets(m_impl->block, shmHeader(m_impl->block)->controlDownOffset,
                                    sortedTargets, targetCount, out, nowMono32, nowEpochMs);
}

int RtdbMng::controlDownCount() const
{
    return queueCount(kQueueControlDown);
}

WriteStatus RtdbMng::writeVirtualDown(const CommandValue &value)
{
    Impl::Access access(m_impl);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    const std::uint32_t nowMono32 = static_cast<std::uint32_t>(systemMonotonicMs());
    const std::int64_t nowEpochMs = QDateTime::currentMSecsSinceEpoch();
    return storeDownCommand(m_impl->block, shmHeader(m_impl->block)->virtualDownOffset, value,
                            nowMono32, nowEpochMs);
}

bool RtdbMng::popVirtualDown(CommandValue *out)
{
    if (out == nullptr) {
        return false;
    }
    Impl::Access access(m_impl);
    if (!access.held() || !usable()) {
        return false;
    }
    const std::uint32_t nowMono32 = static_cast<std::uint32_t>(systemMonotonicMs());
    const std::int64_t nowEpochMs = QDateTime::currentMSecsSinceEpoch();
    return popDownCommand(m_impl->block, shmHeader(m_impl->block)->virtualDownOffset, out,
                          nowMono32, nowEpochMs);
}

bool RtdbMng::popVirtualDownForTargets(const ControlTargetKey *sortedTargets,
                                       std::size_t targetCount,
                                       CommandValue *out)
{
    if (out == nullptr || targetCount == 0 || sortedTargets == nullptr) {
        return false;
    }
    Impl::Access access(m_impl);
    if (!access.held() || !usable()) {
        return false;
    }
    const std::uint32_t nowMono32 = static_cast<std::uint32_t>(systemMonotonicMs());
    const std::int64_t nowEpochMs = QDateTime::currentMSecsSinceEpoch();
    return popDownCommandForTargets(m_impl->block, shmHeader(m_impl->block)->virtualDownOffset,
                                    sortedTargets, targetCount, out, nowMono32, nowEpochMs);
}

int RtdbMng::virtualDownCount() const
{
    return queueCount(kQueueVirtualDown);
}

void RtdbMng::bumpSignGeneration()
{
    Impl::Reader reader(m_impl);
    if (!reader.usable()) {
        return;
    }
    shmHeader(m_impl->block)->signGeneration.fetchAndAddRelease(1u);
}

std::uint32_t RtdbMng::signGeneration() const
{
    Impl::Reader reader(m_impl);
    return reader.usable() ? shmHeader(m_impl->block)->signGeneration.loadAcquire() : 0u;
}

WriteStatus RtdbMng::beatControl(std::int64_t nowMs)
{
    if (nowMs <= 0) {
        return kBadArgument;
    }
    Impl::Reader reader(m_impl);
    if (!reader.usable()) {
        return kNotOpen;
    }
    shmHeader(m_impl->block)->controlBeatMs.storeRelease(nowMs);
    return kOk;
}

std::int64_t RtdbMng::controlBeatMs() const
{
    Impl::Reader reader(m_impl);
    return reader.usable() ? shmHeader(m_impl->block)->controlBeatMs.loadAcquire() : 0;
}

std::uint32_t RtdbMng::autoSetpointSeq() const
{
    Impl::Reader reader(m_impl);
    return reader.usable() ? shmHeader(m_impl->block)->autoSetpointSeq.loadAcquire() : 0u;
}

int RtdbMng::autoSetpointCount() const
{
    Impl::Reader reader(m_impl);
    return reader.usable()
        ? static_cast<int>(shmHeader(m_impl->block)->autoSetpointCount.loadAcquire())
        : 0;
}

int RtdbMng::autoSetpointSlotTableSize() const
{
    Impl::Reader reader(m_impl);
    if (!reader.usable()) {
        return 0;
    }
    return static_cast<int>(tableSlots(shmHeader(m_impl->block)->autoSetpointCapacity));
}

int RtdbMng::writeAutoSetpoints(std::vector<AutoSetpointRequest> *requests,
                                std::vector<WriteStatus> *statuses,
                                WriteStatus *lastStatus)
{
    if (requests == nullptr) {
        setStatus(lastStatus, kBadArgument);
        return 0;
    }
    if (statuses != nullptr) {
        try {
            statuses->assign(requests->size(), kOk);
        } catch (const std::exception &) {
            setStatus(lastStatus, kNoMemory);
            return 0;
        }
    }
    setStatus(lastStatus, kOk);
    if (requests->empty()) {
        return 0;
    }
    int written = 0;
    std::size_t next = 0;
    while (next < requests->size()) {
        Impl::Access access(m_impl);
        if (!access.held()) {
            setStatus(lastStatus, kSystemError);
            if (statuses != nullptr) {
                for (std::size_t j = next; j < requests->size(); ++j) {
                    (*statuses)[j] = kSystemError;
                }
            }
            return written;
        }
        if (!usable()) {
            setStatus(lastStatus, kNotOpen);
            if (statuses != nullptr) {
                for (std::size_t j = next; j < requests->size(); ++j) {
                    (*statuses)[j] = kNotOpen;
                }
            }
            return written;
        }
        ShmHeader *header = shmHeader(m_impl->block);
        AutoSetpointSlot *table = autoSetpointSlots(header);
        const std::uint32_t slotCount = tableSlots(header->autoSetpointCapacity);
        const std::size_t end =
            std::min(requests->size(), next + static_cast<std::size_t>(kBatchChunk));
        int chunkWritten = 0;
        for (; next < end; ++next) {
            AutoSetpointRequest &req = (*requests)[next];
            if (!validSetpointTargetKind(req.targetKind)
                || !autoSetpointControlTypeAllowed(req.CONTROLTYPE)
                || !std::isfinite(req.value)) {
                setStatus(lastStatus, kBadArgument);
                if (statuses != nullptr) {
                    (*statuses)[next] = kBadArgument;
                }
                continue;
            }
            if (slotCount == 0u) {
                setStatus(lastStatus, kNoSlot);
                if (statuses != nullptr) {
                    (*statuses)[next] = kNoSlot;
                }
                continue;
            }
            bool found = false;
            AutoSetpointSlot *slot =
                probeAutoSlot(table, slotCount, req.targetKind, req.targetId, &found);
            if (!found
                && (slot == nullptr
                    || tableFull(header->autoSetpointCount, header->autoSetpointCapacity))) {
                setStatus(lastStatus, kNoSlot);
                if (statuses != nullptr) {
                    (*statuses)[next] = kNoSlot;
                }
                continue;
            }
            const quint32 pf = packPriorityAndFlags(req.priority, req.flags);
            if (!found) {
                slot->targetKind = req.targetKind;
                slot->targetId = req.targetId;
                slot->reqSeqLock.storeRelaxed(0u);
                slot->valueBits.storeRelaxed(doubleToBits(req.value));
                slot->reqSeq.storeRelaxed(1ULL);
                slot->validUntilMonoMs.storeRelaxed(req.validUntilMonoMs);
                slot->issuerEpoch.storeRelaxed(req.issuerEpoch);
                slot->controlType.storeRelaxed(req.CONTROLTYPE);
                slot->objectId.storeRelaxed(req.objectId);
                slot->priorityAndFlags.storeRelaxed(pf);
                // 初始化响应半区（缓存行 1）。
                slot->ackSeqLock.storeRelaxed(0u);
                slot->state.storeRelaxed(static_cast<quint32>(AutoIdle));
                slot->ackReqSeq.storeRelaxed(0ULL);
                slot->resultCode.storeRelaxed(0);
                slot->lastSentValueBits.storeRelaxed(0);
                slot->ackMonoMs.storeRelaxed(0);
                slot->reservedAck[0] = 0ULL;
                slot->reservedAck[1] = 0ULL;
                slot->reservedAck[2] = 0ULL;
                req.reqSeq = 1ULL;
                publishSlot(slot, &header->autoSetpointCount);
            } else {
                AutoReqWrite write(slot);
                quint64 nextReqSeq = slot->reqSeq.loadRelaxed() + 1ULL;
                if (nextReqSeq == 0ULL) {
                    nextReqSeq = 1ULL;
                }
                slot->valueBits.storeRelaxed(doubleToBits(req.value));
                slot->reqSeq.storeRelaxed(nextReqSeq);
                slot->validUntilMonoMs.storeRelaxed(req.validUntilMonoMs);
                slot->issuerEpoch.storeRelaxed(req.issuerEpoch);
                slot->controlType.storeRelaxed(req.CONTROLTYPE);
                slot->objectId.storeRelaxed(req.objectId);
                slot->priorityAndFlags.storeRelaxed(pf);
                req.reqSeq = static_cast<std::uint64_t>(nextReqSeq);
            }
            written += 1;
            chunkWritten += 1;
        }
        if (chunkWritten > 0) {
            header->autoSetpointSeq.fetchAndAddRelease(1u);
        }
    }
    return written;
}

int RtdbMng::findAutoSetpointSlot(std::int64_t targetKind, std::int64_t targetId) const
{
    Impl::Reader reader(m_impl);
    if (!reader.usable()) {
        return -1;
    }
    ShmHeader *header = shmHeader(m_impl->block);
    const std::uint32_t slotCount = tableSlots(header->autoSetpointCapacity);
    if (slotCount == 0u) {
        return -1;
    }
    bool found = false;
    std::uint32_t index = 0u;
    probeAutoSlot(static_cast<const AutoSetpointSlot *>(autoSetpointSlots(header)),
                  slotCount, targetKind, targetId, &found, &index);
    return found ? static_cast<int>(index) : -1;
}

bool RtdbMng::readAutoSetpointAt(int slotIndex,
                                 AutoSetpointRequest *requestOut,
                                 AutoSetpointResponse *responseOut,
                                 WriteStatus *status) const
{
    if (requestOut == nullptr && responseOut == nullptr) {
        setStatus(status, kBadArgument);
        return false;
    }
    Impl::Reader reader(m_impl);
    if (!reader.usable()) {
        setStatus(status, kNotOpen);
        return false;
    }
    ShmHeader *header = shmHeader(m_impl->block);
    const std::uint32_t slotCount = tableSlots(header->autoSetpointCapacity);
    if (slotIndex < 0 || static_cast<std::uint32_t>(slotIndex) >= slotCount) {
        setStatus(status, kBadArgument);
        return false;
    }
    const AutoSetpointSlot *slot = &autoSetpointSlots(header)[slotIndex];
    if (slot->occupied.loadAcquire() == 0u) {
        setStatus(status, kOk);
        return false;
    }
    bool reqOk = (requestOut == nullptr) || readAutoReqStable(slot, requestOut);
    bool ackOk = (responseOut == nullptr) || readAutoAckStable(slot, responseOut);
    if (reqOk && ackOk) {
        setStatus(status, kOk);
        return true;
    }
    Impl::Access access(m_impl);
    if (!access.held()) {
        setStatus(status, kSystemError);
        return false;
    }
    if (!usable()) {
        setStatus(status, kNotOpen);
        return false;
    }
    if (slot->occupied.loadRelaxed() == 0u) {
        setStatus(status, kOk);
        return false;
    }
    if (requestOut != nullptr) {
        loadAutoRequest(slot, requestOut);
    }
    if (responseOut != nullptr) {
        loadAutoResponse(slot, responseOut);
    }
    setStatus(status, kOk);
    return true;
}

bool RtdbMng::readAutoSetpoint(std::int64_t targetKind,
                               std::int64_t targetId,
                               AutoSetpointRequest *requestOut,
                               AutoSetpointResponse *responseOut,
                               WriteStatus *status) const
{
    if (requestOut == nullptr && responseOut == nullptr) {
        setStatus(status, kBadArgument);
        return false;
    }
    Impl::Reader reader(m_impl);
    if (!reader.usable()) {
        setStatus(status, kNotOpen);
        return false;
    }
    ShmHeader *header = shmHeader(m_impl->block);
    const std::uint32_t slotCount = tableSlots(header->autoSetpointCapacity);
    if (slotCount == 0u) {
        setStatus(status, kOk);
        return false;
    }
    bool found = false;
    std::uint32_t index = 0u;
    const AutoSetpointSlot *slot = probeAutoSlot(
        static_cast<const AutoSetpointSlot *>(autoSetpointSlots(header)),
        slotCount, targetKind, targetId, &found, &index);
    if (!found || slot == nullptr) {
        setStatus(status, kOk);
        return false;
    }
    bool reqOk = (requestOut == nullptr) || readAutoReqStable(slot, requestOut);
    bool ackOk = (responseOut == nullptr) || readAutoAckStable(slot, responseOut);
    if (reqOk && ackOk) {
        setStatus(status, kOk);
        return true;
    }
    Impl::Access access(m_impl);
    if (!access.held()) {
        setStatus(status, kSystemError);
        return false;
    }
    if (!usable()) {
        setStatus(status, kNotOpen);
        return false;
    }
    if (requestOut != nullptr) {
        loadAutoRequest(slot, requestOut);
    }
    if (responseOut != nullptr) {
        loadAutoResponse(slot, responseOut);
    }
    setStatus(status, kOk);
    return true;
}

WriteStatus RtdbMng::ackAutoSetpointAt(int slotIndex, const AutoSetpointResponse &response)
{
    if (!std::isfinite(response.lastSentValue)) {
        return kBadArgument;
    }
    Impl::Access access(m_impl);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    ShmHeader *header = shmHeader(m_impl->block);
    const std::uint32_t slotCount = tableSlots(header->autoSetpointCapacity);
    if (slotIndex < 0 || static_cast<std::uint32_t>(slotIndex) >= slotCount) {
        return kBadArgument;
    }
    AutoSetpointSlot *slot = &autoSetpointSlots(header)[slotIndex];
    if (slot->occupied.loadRelaxed() == 0u) {
        return kBadArgument;
    }
    const quint64 currentReqSeq = slot->reqSeq.loadRelaxed();
    const quint64 currentAckSeq = slot->ackReqSeq.loadRelaxed();
    const quint64 incomingAckSeq = static_cast<quint64>(response.ackReqSeq);
    if (incomingAckSeq == 0ULL
        || incomingAckSeq < currentAckSeq
        || incomingAckSeq > currentReqSeq) {
        return kBadArgument;
    }
    const std::int64_t ackMono = response.ackMonoMs > 0 ? response.ackMonoMs : systemMonotonicMs();
    AutoAckWrite write(slot);
    slot->ackReqSeq.storeRelaxed(incomingAckSeq);
    slot->state.storeRelaxed(static_cast<quint32>(response.state));
    slot->resultCode.storeRelaxed(response.resultCode);
    slot->lastSentValueBits.storeRelaxed(doubleToBits(response.lastSentValue));
    slot->ackMonoMs.storeRelaxed(ackMono);
    return kOk;
}

int RtdbMng::invalidateAutoSetpointsForEpoch(std::uint32_t currentEpoch,
                                             std::int64_t nowMonotonicMs)
{
    Impl::Access access(m_impl);
    if (!access.held() || !usable()) {
        return 0;
    }
    ShmHeader *header = shmHeader(m_impl->block);
    const std::uint32_t slotCount = tableSlots(header->autoSetpointCapacity);
    if (slotCount == 0u) {
        return 0;
    }
    AutoSetpointSlot *table = autoSetpointSlots(header);
    const std::int64_t nowMs = nowMonotonicMs > 0 ? nowMonotonicMs : systemMonotonicMs();
    int invalidated = 0;
    for (std::uint32_t i = 0; i < slotCount; ++i) {
        AutoSetpointSlot *slot = &table[i];
        if (slot->occupied.loadRelaxed() == 0u) {
            continue;
        }
        const quint64 reqSeq = slot->reqSeq.loadRelaxed();
        const quint64 ackReqSeq = slot->ackReqSeq.loadRelaxed();
        const quint32 issuerEpoch = slot->issuerEpoch.loadRelaxed();
        if (reqSeq > ackReqSeq && issuerEpoch != currentEpoch) {
            AutoAckWrite write(slot);
            slot->ackReqSeq.storeRelaxed(reqSeq);
            slot->state.storeRelaxed(static_cast<quint32>(AutoStaleEpoch));
            slot->resultCode.storeRelaxed(1);
            slot->ackMonoMs.storeRelaxed(nowMs);
            invalidated += 1;
        }
    }
    return invalidated;
}

WriteStatus RtdbMng::writeAck(const AckValue &value)
{
    Impl::Access access(m_impl);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    return storeQueued(m_impl->block, shmHeader(m_impl->block)->ackOffset, value);
}

bool RtdbMng::popAck(AckValue *out)
{
    Impl::Access access(m_impl);
    if (!access.held() || !usable()) {
        return false;
    }
    return queuePop<AckValue>(m_impl->block, shmHeader(m_impl->block)->ackOffset, out);
}

QueueCursor RtdbMng::cursorAtEnd(QueueKind kind, WriteStatus *status) const
{
    QueueCursor cursor;
    Impl::Access access(m_impl);
    if (!access.held()) {
        setStatus(status, kSystemError);
        return cursor;
    }
    if (!usable()) {
        setStatus(status, kNotOpen);
        return cursor;
    }
    const ShmHeader *header = shmHeader(m_impl->block);
    std::uint32_t offset = 0;
    switch (kind) {
    case kQueueYc:
        offset = header->ycOffset;
        break;
    case kQueueYx:
        offset = header->yxOffset;
        break;
    case kQueueSoe:
        offset = header->soeOffset;
        break;
    case kQueueCommand:
        offset = header->cmdOffset;
        break;
    case kQueueControlResult:
        offset = header->controlResultOffset;
        break;
    case kQueueControlDown:
        offset = header->controlDownOffset;
        break;
    case kQueueAck:
        offset = header->ackOffset;
        break;
    case kQueueYm:
        offset = header->ymOffset;
        break;
    case kQueueManual:
        offset = header->manualOffset;
        break;
    case kQueueVirtualDown:
        offset = header->virtualDownOffset;
        break;
    default:
        setStatus(status, kBadArgument);
        return cursor;
    }
    cursor.next = queueAt(m_impl->block, offset)->pushed;
    setStatus(status, kOk);
    return cursor;
}

int RtdbMng::readSoeSince(QueueCursor *cursor,
                          std::vector<SoeValue> *out,
                          int maxCount,
                          std::uint64_t *lost,
                          WriteStatus *status) const
{
    return m_impl->readQueueSince(&ShmHeader::soeOffset, cursor, out, maxCount, lost, status);
}

int RtdbMng::readYcSince(QueueCursor *cursor,
                         std::vector<AnalogValue> *out,
                         int maxCount,
                         std::uint64_t *lost,
                         WriteStatus *status) const
{
    return m_impl->readQueueSince(&ShmHeader::ycOffset, cursor, out, maxCount, lost, status);
}

int RtdbMng::readYxSince(QueueCursor *cursor,
                         std::vector<DigitalValue> *out,
                         int maxCount,
                         std::uint64_t *lost,
                         WriteStatus *status) const
{
    return m_impl->readQueueSince(&ShmHeader::yxOffset, cursor, out, maxCount, lost, status);
}

int RtdbMng::ackCount() const
{
    return queueCount(kQueueAck);
}

WriteStatus RtdbMng::writeYm(const PowerValue &value)
{
    Impl::Access access(m_impl);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    return storeYm(m_impl->block, value);
}

bool RtdbMng::popYm(PowerValue *out)
{
    Impl::Access access(m_impl);
    if (!access.held() || !usable()) {
        return false;
    }
    return queuePop<PowerValue>(m_impl->block, shmHeader(m_impl->block)->ymOffset, out);
}

int RtdbMng::popYmBatch(std::vector<PowerValue> *out, int maxCount, WriteStatus *status)
{
    return m_impl->popBatch(&ShmHeader::ymOffset, out, maxCount, status);
}

int RtdbMng::readYmSince(QueueCursor *cursor,
                         std::vector<PowerValue> *out,
                         int maxCount,
                         std::uint64_t *lost,
                         WriteStatus *status) const
{
    return m_impl->readQueueSince(&ShmHeader::ymOffset, cursor, out, maxCount, lost, status);
}

int RtdbMng::ymCount() const
{
    return queueCount(kQueueYm);
}

WriteStatus RtdbMng::writeManual(const ManualCommand &value)
{
    Impl::Access access(m_impl);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    return storeQueued(m_impl->block, shmHeader(m_impl->block)->manualOffset, value);
}

bool RtdbMng::popManual(ManualCommand *out)
{
    Impl::Access access(m_impl);
    if (!access.held() || !usable()) {
        return false;
    }
    return queuePop<ManualCommand>(m_impl->block, shmHeader(m_impl->block)->manualOffset, out);
}

int RtdbMng::manualCount() const
{
    return queueCount(kQueueManual);
}

WriteStatus RtdbMng::setManualYc(const AnalogValue &value, int state)
{
    if (!validManualState(state)) {
        return kBadArgument;
    }
    Impl::Access access(m_impl);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    return storeYcImage(shmHeader(m_impl->block), value, state);
}

WriteStatus RtdbMng::setManualYx(const DigitalValue &value, int state)
{
    if (!validManualState(state)) {
        return kBadArgument;
    }
    Impl::Access access(m_impl);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    return storeYxImage(shmHeader(m_impl->block), value, state);
}

WriteStatus RtdbMng::setManualPower(const PowerValue &value, int state)
{
    if (!validManualState(state)) {
        return kBadArgument;
    }
    Impl::Access access(m_impl);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    return storePowerImage(shmHeader(m_impl->block), value, state);
}

// 无锁读人工状态；读不齐时持段锁再读一次（持锁会接管崩在半路的写者并修复序号）。
int RtdbMng::manualState(int pointType, std::int64_t pointId) const
{
    Impl::Reader reader(m_impl);
    if (!reader.usable()) {
        return -1;
    }
    int state = -1;
    const SlotRead result = manualStateOf(m_impl->block, pointType, pointId, &state);
    if (result != SlotRead::Busy) {
        return result == SlotRead::Found ? state : -1;
    }
    Impl::Access access(m_impl);
    if (!access.held() || !usable()) {
        return -1;
    }
    ShmHeader *header = shmHeader(m_impl->block);
    bool found = false;
    if (pointType == ManualPointAnalog) {
        found = readSlotLocked(analogSlots(header), tableSlots(header->analogCapacity), pointId,
                               &AnalogSlot::YCSIGNALID, &loadManual<AnalogSlot>, &state);
    } else if (pointType == ManualPointDigital) {
        found = readSlotLocked(digitalSlots(header), tableSlots(header->digitalCapacity), pointId,
                               &DigitalSlot::YXSIGNALID, &loadManual<DigitalSlot>, &state);
    } else if (pointType == ManualPointPower) {
        found = readSlotLocked(powerSlots(header), tableSlots(header->powerCapacity), pointId,
                               &PowerSlot::YMSIGNALID, &loadManual<PowerSlot>, &state);
    }
    return found ? state : -1;
}

namespace {

// 按点表类型收集人工状态非 0 的点（readManualPoints 用）。类型不对时返回真、什么也不收。
bool collectManualOf(unsigned char *block, int pointType, bool lockFree,
                     std::vector<std::int64_t> *ids, std::vector<int> *states)
{
    ShmHeader *header = shmHeader(block);
    if (pointType == ManualPointAnalog) {
        return collectManual(analogSlots(header), tableSlots(header->analogCapacity),
                             &AnalogSlot::YCSIGNALID, lockFree, ids, states);
    }
    if (pointType == ManualPointDigital) {
        return collectManual(digitalSlots(header), tableSlots(header->digitalCapacity),
                             &DigitalSlot::YXSIGNALID, lockFree, ids, states);
    }
    if (pointType == ManualPointPower) {
        return collectManual(powerSlots(header), tableSlots(header->powerCapacity),
                             &PowerSlot::YMSIGNALID, lockFree, ids, states);
    }
    return true;
}

// 这类点已占用的槽数：持段锁再收集前按它预留缓冲，锁内不再分配。
std::size_t occupiedOf(unsigned char *block, int pointType)
{
    const ShmHeader *header = shmHeader(block);
    if (pointType == ManualPointAnalog) {
        return static_cast<std::size_t>(header->analogCount.loadAcquire());
    }
    if (pointType == ManualPointDigital) {
        return static_cast<std::size_t>(header->digitalCount.loadAcquire());
    }
    if (pointType == ManualPointPower) {
        return static_cast<std::size_t>(header->powerCount.loadAcquire());
    }
    return 0;
}

} // namespace

// 无锁遍历槽表，不在持段锁时扩容缓冲；有槽一直读不齐（写者崩在半路）时，按已占用槽数预留好缓冲，
// 再持段锁收集一遍。缓冲分配不出来时返回 0，异常不出本模块。
int RtdbMng::readManualPoints(int pointType, std::vector<std::int64_t> *ids,
                              std::vector<int> *states) const
{
    if (ids == nullptr || states == nullptr) {
        return 0;
    }
    ids->clear();
    states->clear();
    Impl::Reader reader(m_impl);
    if (!reader.usable()) {
        return 0;
    }
    try {
        if (collectManualOf(m_impl->block, pointType, true, ids, states)) {
            return static_cast<int>(ids->size());
        }
        ids->clear();
        states->clear();
        const std::size_t room = occupiedOf(m_impl->block, pointType) + 64;
        ids->reserve(room);
        states->reserve(room);
        Impl::Access access(m_impl);
        if (!access.held() || !usable()) {
            return 0;
        }
        collectManualOf(m_impl->block, pointType, false, ids, states);
        return static_cast<int>(ids->size());
    } catch (const std::exception &) {
        ids->clear();
        states->clear();
        return 0;
    }
}

// 节点角色是段头里的原子字，无锁写、无锁读，主备切换写它不必抢段锁。
WriteStatus RtdbMng::setNodeRole(int role)
{
    if (role < NodeRoleUnknown || role > NodeRoleStandby) {
        return kBadArgument;
    }
    Impl::Reader reader(m_impl);
    if (!reader.usable()) {
        return kNotOpen;
    }
    shmHeader(m_impl->block)->nodeRole.storeRelease(role);
    return kOk;
}

int RtdbMng::nodeRole() const
{
    Impl::Reader reader(m_impl);
    return reader.usable() ? shmHeader(m_impl->block)->nodeRole.loadAcquire() : -1;
}

std::int64_t RtdbMng::monotonicNowMs()
{
    return systemMonotonicMs();
}

WriteStatus RtdbMng::publishNodeRole(int role, std::uint32_t epoch, std::int64_t leaseMonotonicMs,
                                     bool redundant)
{
    if (role < NodeRoleUnknown || role > NodeRoleStandby || leaseMonotonicMs < 0) {
        return kBadArgument;
    }
    Impl::Reader reader(m_impl);
    if (!reader.usable()) {
        return kNotOpen;
    }
    ShmHeader *header = shmHeader(m_impl->block);
    const std::int64_t lease = leaseMonotonicMs > 0 ? leaseMonotonicMs : systemMonotonicMs();
    const quint32 meta = (redundant ? shm::kRoleFlagRedundant : 0u)
        | (static_cast<quint32>(epoch) & shm::kRoleEpochMask);
    // 先写租约与任期，再 release 写角色；读端先 acquire 读角色，再读租约与任期，避免看到新主旧租约。
    header->roleLeaseMs.storeRelaxed(lease);
    header->roleMeta.storeRelaxed(meta);
    std::atomic_thread_fence(std::memory_order_release);
    header->nodeRole.storeRelease(role);
    return kOk;
}

WriteStatus RtdbMng::setRedundantMode(bool enabled)
{
    Impl::Reader reader(m_impl);
    if (!reader.usable()) {
        return kNotOpen;
    }
    ShmHeader *header = shmHeader(m_impl->block);
    for (;;) {
        const quint32 current = header->roleMeta.loadAcquire();
        const quint32 next = enabled ? (current | shm::kRoleFlagRedundant)
                                     : (current & shm::kRoleEpochMask);
        if (current == next || header->roleMeta.testAndSetOrdered(current, next)) {
            return kOk;
        }
    }
}

bool RtdbMng::redundantMode() const
{
    Impl::Reader reader(m_impl);
    if (!reader.usable()) {
        return false;
    }
    return (shmHeader(m_impl->block)->roleMeta.loadAcquire() & shm::kRoleFlagRedundant) != 0u;
}

std::int64_t RtdbMng::roleLeaseMs() const
{
    Impl::Reader reader(m_impl);
    return reader.usable() ? shmHeader(m_impl->block)->roleLeaseMs.loadAcquire() : 0;
}

std::uint32_t RtdbMng::roleEpoch() const
{
    Impl::Reader reader(m_impl);
    if (!reader.usable()) {
        return 0u;
    }
    return shmHeader(m_impl->block)->roleMeta.loadAcquire() & shm::kRoleEpochMask;
}

int RtdbMng::effectiveNodeRole(std::int64_t nowMonotonicMs, std::int64_t leaseTtlMs) const
{
    Impl::Reader reader(m_impl);
    if (!reader.usable()) {
        return -1;
    }
    const ShmHeader *header = shmHeader(m_impl->block);
    const int role = header->nodeRole.loadAcquire();
    const quint32 meta = header->roleMeta.loadAcquire();
    const std::int64_t lease = header->roleLeaseMs.loadAcquire();
    if ((meta & shm::kRoleFlagRedundant) == 0u) {
        return role;
    }
    if (role != NodeRoleMaster || lease <= 0) {
        return NodeRoleStandby;
    }
    const std::int64_t now = nowMonotonicMs > 0 ? nowMonotonicMs : systemMonotonicMs();
    const std::int64_t ttl = leaseTtlMs > 0 ? leaseTtlMs : kRoleLeaseTtlMs;
    if (now < lease) {
        // 调用方先采样 nowMonoMs、主备进程紧接着续写最新单调租约时会出现瞬时 now < lease：
        // 若差值在 ttl 窗口内直接按刚续期有效放行；若调用线程被长时抢占则重读本机单调时钟复核。
        if ((lease - now) <= ttl) {
            return NodeRoleMaster;
        }
        const std::int64_t freshNow = systemMonotonicMs();
        if (freshNow >= lease && (freshNow - lease) <= ttl) {
            return NodeRoleMaster;
        }
        return NodeRoleStandby;
    }
    if ((now - lease) > ttl) {
        return NodeRoleStandby;
    }
    return NodeRoleMaster;
}

std::uint32_t RtdbMng::overflowGeneration() const
{
    Impl::Reader reader(m_impl);
    return reader.usable() ? shmHeader(m_impl->block)->overflowGen.loadAcquire() : 0u;
}

int RtdbMng::readAckSince(QueueCursor *cursor, std::vector<AckValue> *out, int maxCount,
                          std::uint64_t *lost, WriteStatus *status) const
{
    return m_impl->readQueueSince(&ShmHeader::ackOffset, cursor, out, maxCount, lost, status);
}

int RtdbMng::readCommandSince(QueueCursor *cursor, std::vector<CommandValue> *out, int maxCount,
                              std::uint64_t *lost, WriteStatus *status) const
{
    return m_impl->readQueueSince(&ShmHeader::cmdOffset, cursor, out, maxCount, lost, status);
}

int RtdbMng::readControlDownSince(QueueCursor *cursor, std::vector<CommandValue> *out,
                                  int maxCount, std::uint64_t *lost, WriteStatus *status) const
{
    const int count = m_impl->readQueueSince(&ShmHeader::controlDownOffset, cursor, out, maxCount,
                                             lost, status);
    if (out != nullptr) {
        for (std::size_t i = 0; i < out->size(); ++i) {
            stripDownCommandMeta(&(*out)[i]);
        }
    }
    return count;
}

int RtdbMng::readVirtualDownSince(QueueCursor *cursor, std::vector<CommandValue> *out,
                                  int maxCount, std::uint64_t *lost, WriteStatus *status) const
{
    const int count = m_impl->readQueueSince(&ShmHeader::virtualDownOffset, cursor, out, maxCount,
                                             lost, status);
    if (out != nullptr) {
        for (std::size_t i = 0; i < out->size(); ++i) {
            stripDownCommandMeta(&(*out)[i]);
        }
    }
    return count;
}

int RtdbMng::readControlResultSince(QueueCursor *cursor, std::vector<ControlResult> *out,
                                    int maxCount, std::uint64_t *lost, WriteStatus *status) const
{
    return m_impl->readQueueSince(&ShmHeader::controlResultOffset, cursor, out, maxCount, lost,
                                  status);
}

int RtdbMng::readManualSince(QueueCursor *cursor, std::vector<ManualCommand> *out, int maxCount,
                             std::uint64_t *lost, WriteStatus *status) const
{
    return m_impl->readQueueSince(&ShmHeader::manualOffset, cursor, out, maxCount, lost, status);
}

std::int64_t newRequestId()
{
    static std::atomic<std::uint32_t> sequence(QRandomGenerator::global()->generate());
    const std::uint64_t pid = static_cast<std::uint64_t>(currentPid()) & 0x7fffffffu;
    const std::uint64_t serial = sequence.fetch_add(1u);
    const std::uint64_t id = (pid << 32) | serial;
    return id == 0 ? newRequestId() : static_cast<std::int64_t>(id);
}

void copyUtf8Field(const std::string &utf8, char *field, std::size_t size)
{
    if (field == nullptr || size == 0) {
        return;
    }
    std::size_t length = utf8.size() < size - 1 ? utf8.size() : size - 1;
    // 截断处若落在多字节字符中间（后一个字节是 10xxxxxx 续字节），退到这个字符的开头。
    if (length < utf8.size()) {
        while (length > 0
               && (static_cast<unsigned char>(utf8[length]) & 0xC0u) == 0x80u) {
            length -= 1;
        }
    }
    std::memset(field, 0, size);
    std::memcpy(field, utf8.data(), length);
}

std::string utf8Field(const char *field, std::size_t size)
{
    if (field == nullptr || size == 0) {
        return std::string();
    }
    const void *end = std::memchr(field, 0, size);
    const std::size_t length = end == nullptr
        ? size
        : static_cast<std::size_t>(static_cast<const char *>(end) - field);
    return std::string(field, length);
}

} // namespace rtdb
} // namespace arp
