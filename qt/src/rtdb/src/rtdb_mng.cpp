#include "arp/rtdb/rtdb_mng.h"
#include "rtdb_shm_layout.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QMutex>
#include <QMutexLocker>
#include <QRandomGenerator>
#include <QSharedMemory>
#include <QString>
#include <QThread>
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
#endif

#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstring>
#include <limits>
#include <new>
#include <type_traits>

namespace arp {
namespace rtdb {
namespace {

using shm::AnalogSlot;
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
// 抢不到锁时先让出处理器重试这么久，再退到每次睡 200 微秒。持锁的临界区一般只有几百纳秒，
// 直接去睡要多等两三百微秒（前置、scada、历史存储同时读写时 p99.9 都是这个数）。
const qint64 kLockSpinNs = 50000;
// 段内队列的条数：遥测、遥信、SOE、命令、遥控结果、遥控下行、确认、遥脉、人工操作。
const int kQueueCount = 9;

struct Layout {
    std::uint32_t total;
    std::uint32_t analogOffset;
    std::uint32_t digitalOffset;
    std::uint32_t powerOffset;
    std::uint32_t ycOffset;
    std::uint32_t yxOffset;
    std::uint32_t soeOffset;
    std::uint32_t cmdOffset;
    std::uint32_t controlResultOffset;
    std::uint32_t controlDownOffset;
    std::uint32_t ackOffset;
    std::uint32_t ymOffset;
    std::uint32_t manualOffset;
};

static_assert(std::is_trivial<QueueHeader>::value, "QueueHeader");
static_assert(std::is_trivial<AnalogValue>::value, "AnalogValue");
static_assert(std::is_standard_layout<AnalogValue>::value, "AnalogValue layout");
static_assert(sizeof(AnalogValue) % 8 == 0, "AnalogValue size");
static_assert(std::is_trivial<DigitalValue>::value, "DigitalValue");
static_assert(sizeof(DigitalValue) % 8 == 0, "DigitalValue size");
static_assert(std::is_trivial<SoeValue>::value, "SoeValue");
static_assert(sizeof(SoeValue) % 8 == 0, "SoeValue size");
static_assert(std::is_trivial<CommandValue>::value, "CommandValue");
static_assert(sizeof(CommandValue) % 8 == 0, "CommandValue size");
static_assert(sizeof(PowerValue) % 8 == 0, "PowerValue size");
static_assert(std::is_trivial<PowerValue>::value, "PowerValue");
static_assert(sizeof(ControlResult) % 8 == 0, "ControlResult size");
static_assert(sizeof(AckValue) % 8 == 0, "AckValue size");
static_assert(std::is_trivial<ManualCommand>::value, "ManualCommand");
static_assert(sizeof(ManualCommand) % 8 == 0, "ManualCommand size");
static_assert(alignof(AnalogSlot) <= 8, "AnalogSlot align");
static_assert(alignof(DigitalSlot) <= 8, "DigitalSlot align");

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

template <typename T>
T *recordsAt(unsigned char *base, std::uint32_t offset)
{
    return reinterpret_cast<T *>(base + offset + sizeof(QueueHeader));
}

bool queueFull(const QueueHeader *queue)
{
    return queue->capacity == 0 || queue->count >= queue->capacity;
}

template <typename T>
void queuePush(QueueHeader *queue, T *records, const T &item)
{
    records[queue->tail] = item;
    queue->tail += 1;
    if (queue->tail == queue->capacity) {
        queue->tail = 0;
    }
    queue->count += 1;
    queue->pushed += 1;
}

// 只读游标读取：从 *next 位置起读，不动 head 与 count。读者落后到已经被覆盖的位置时，
// 先把跳过的条数写进 lost，再从仍然有效的最老一条读起。返回读到的条数。
template <typename T>
int readSince(unsigned char *base,
              std::uint32_t offset,
              std::uint64_t *next,
              T *out,
              int maxCount,
              std::uint64_t *lost)
{
    const QueueHeader *queue = queueAt(base, offset);
    const std::uint64_t capacity = queue->capacity;
    if (capacity == 0) {
        return 0;
    }
    const std::uint64_t pushed = queue->pushed;
    const std::uint64_t oldest = pushed > capacity ? pushed - capacity : 0;
    std::uint64_t position = *next;
    if (position > pushed) {
        position = pushed;
    }
    if (position < oldest) {
        *lost += oldest - position;
        position = oldest;
    }
    const T *records = recordsAt<T>(base, offset);
    int count = 0;
    while (position < pushed && count < maxCount) {
        out[count] = records[position % capacity];
        position += 1;
        count += 1;
    }
    *next = position;
    return count;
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
    queue->head += 1;
    if (queue->head == queue->capacity) {
        queue->head = 0;
    }
    queue->count -= 1;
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
    return static_cast<std::uint32_t>(mixed % capacity);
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
        if (slot->occupied == 0) {
            return slot;
        }
        if (slot->*key == id) {
            *found = true;
            return slot;
        }
        index += 1;
        if (index == capacity) {
            index = 0;
        }
    }
    return nullptr;
}

// 断面槽表的实际槽数是点数上限的两倍。开放寻址的表装满时探测链很长（10 万点、槽数等于点数时，
// 一次查找最坏要扫几万个槽，p99.9 上百微秒），留一半空槽后平均一两次探测就找到。
// 点数上限仍是容量头里的值：已占用槽数到了上限，新点照旧返回 kNoSlot。
// 点数不超过 int 的最大值（layoutMatches 与 plan 都检查），乘 2 不会溢出 uint32。
std::uint32_t tableSlots(std::uint32_t points)
{
    return points * 2u;
}

bool tableBytes(int count, std::uint64_t stride, std::uint64_t *out)
{
    if (count < 0 || out == nullptr) {
        return false;
    }
    const std::uint64_t limit = ~static_cast<std::uint64_t>(0);
    const std::uint64_t n = tableSlots(static_cast<std::uint32_t>(count));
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

bool place(std::uint64_t *cursor, std::uint64_t size, std::uint32_t *offset)
{
    if (cursor == nullptr || offset == nullptr) {
        return false;
    }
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
    if (!tableBytes(capacity.analogPoints, sizeof(AnalogSlot), &analogBytes)
        || !tableBytes(capacity.digitalPoints, sizeof(DigitalSlot), &digitalBytes)
        || !tableBytes(capacity.powerPoints, sizeof(PowerSlot), &powerBytes)
        || !queueBytes<AnalogValue>(capacity.ycQueue, &ycBytes)
        || !queueBytes<DigitalValue>(capacity.yxQueue, &yxBytes)
        || !queueBytes<SoeValue>(capacity.soeQueue, &soeBytes)
        || !queueBytes<CommandValue>(capacity.commandQueue, &cmdBytes)
        || !queueBytes<ControlResult>(capacity.controlResultQueue, &controlResultBytes)
        || !queueBytes<CommandValue>(capacity.controlDownQueue, &controlDownBytes)
        || !queueBytes<AckValue>(capacity.ackQueue, &ackBytes)
        || !queueBytes<PowerValue>(capacity.ymQueue, &ymBytes)
        || !queueBytes<ManualCommand>(capacity.manualQueue, &manualBytes)) {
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
        || !place(&cursor, manualBytes, &layout->manualOffset)) {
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

int depthOf(unsigned char *block, QueueKind kind)
{
    const ShmHeader *header = shmHeader(block);
    std::uint32_t offset = header->ycOffset;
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
    }
    return static_cast<int>(queueAt(block, offset)->count);
}

// 按布局写入头并清空队列。调用方须已持有锁（共享段）或独占这块内存（进程内块）。
// 锁字和接管字段不在这里写，共享段创建时它们已经是零。
void publish(unsigned char *block, const Capacity &capacity, const Layout &layout)
{
    ShmHeader *header = shmHeader(block);
    header->magic = kMagic;
    header->version = kVersion;
    header->headerBytes = static_cast<std::uint32_t>(sizeof(ShmHeader));
    header->totalBytes = layout.total;
    header->analogCapacity = static_cast<std::uint32_t>(capacity.analogPoints);
    header->digitalCapacity = static_cast<std::uint32_t>(capacity.digitalPoints);
    header->ycCapacity = static_cast<std::uint32_t>(capacity.ycQueue);
    header->yxCapacity = static_cast<std::uint32_t>(capacity.yxQueue);
    header->soeCapacity = static_cast<std::uint32_t>(capacity.soeQueue);
    header->commandCapacity = static_cast<std::uint32_t>(capacity.commandQueue);
    header->analogCount = 0;
    header->digitalCount = 0;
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
    header->powerCount = 0;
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
    header->nodeRole = 0;
    header->configGeneration = 0;
    header->reserved14 = 0;
    header->configVersion = 0;
    header->dataBeatMs = 0;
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
    return capacity;
}

// 容量头重算出的布局必须与头里记录的总长、偏移一致，已占用槽数不能超过槽数。
bool layoutMatches(const ShmHeader *header)
{
    if (!fitsInt(header->analogCapacity) || !fitsInt(header->digitalCapacity)
        || !fitsInt(header->ycCapacity) || !fitsInt(header->yxCapacity)
        || !fitsInt(header->soeCapacity) || !fitsInt(header->commandCapacity)) {
        return false;
    }
    if (!fitsInt(header->powerCapacity) || !fitsInt(header->controlResultCapacity)
        || !fitsInt(header->controlDownCapacity) || !fitsInt(header->ackCapacity)
        || !fitsInt(header->ymCapacity) || !fitsInt(header->manualCapacity)) {
        return false;
    }
    const Capacity capacity = capacityOf(header);
    Layout expected;
    std::memset(&expected, 0, sizeof(expected));
    if (!plan(capacity, &expected)) {
        return false;
    }
    if (expected.total != header->totalBytes
        || expected.analogOffset != header->analogOffset
        || expected.digitalOffset != header->digitalOffset
        || expected.powerOffset != header->powerOffset
        || expected.ycOffset != header->ycOffset
        || expected.yxOffset != header->yxOffset
        || expected.soeOffset != header->soeOffset
        || expected.cmdOffset != header->cmdOffset
        || expected.controlResultOffset != header->controlResultOffset
        || expected.controlDownOffset != header->controlDownOffset
        || expected.ackOffset != header->ackOffset
        || expected.ymOffset != header->ymOffset
        || expected.manualOffset != header->manualOffset) {
        return false;
    }
    return header->analogCount <= header->analogCapacity
        && header->digitalCount <= header->digitalCapacity
        && header->powerCount <= header->powerCapacity;
}

// 四条队列头的容量要与容量头一致，计数和读写指针都要在范围内。
bool queuesMatch(unsigned char *block, const ShmHeader *header)
{
    const std::uint32_t offsets[kQueueCount] = {
        header->ycOffset, header->yxOffset, header->soeOffset, header->cmdOffset,
        header->controlResultOffset, header->controlDownOffset, header->ackOffset, header->ymOffset,
        header->manualOffset
    };
    const std::uint32_t capacities[kQueueCount] = {
        header->ycCapacity, header->yxCapacity, header->soeCapacity, header->commandCapacity,
        header->controlResultCapacity, header->controlDownCapacity, header->ackCapacity,
        header->ymCapacity, header->manualCapacity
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
    out->REALVALUE = slot->REALVALUE;
    out->STATUS = slot->STATUS;
    out->CURRENTTIMETAG = slot->CURRENTTIMETAG;
    out->BREAKLIMIT = slot->BREAKLIMIT;
}

void loadDigital(const DigitalSlot *slot, DigitalValue *out)
{
    out->YXSIGNALID = slot->YXSIGNALID;
    out->REALVALUE = slot->REALVALUE;
    out->STATUS = slot->STATUS;
    out->CURRENTTIMETAG = slot->CURRENTTIMETAG;
    out->unacked = slot->unacked;
}

// 跨进程共享段名。段名 arp3000.<实例名>.rtdb，实例名只允许 ASCII。
QString segmentName(const std::string &instanceName)
{
    return QStringLiteral("arp3000.") + QString::fromStdString(instanceName)
        + QStringLiteral(".rtdb");
}

// 本进程的进程号，写进锁字，供其他进程判断持锁者是否还活着。
int currentPid()
{
    return static_cast<int>(QCoreApplication::applicationPid());
}

// 进程是否还在。只有确认进程已经不存在才返回假；拿不准的（比如没有权限查询）按活着处理，
// 宁可多等一段超时，也不误接管一个还在工作的持锁者。
bool processAlive(int pid)
{
#ifdef _WIN32
    const HANDLE process = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION,
                                       FALSE, static_cast<DWORD>(pid));
    if (process == nullptr) {
        // 进程号已经不存在时系统报 ERROR_INVALID_PARAMETER，其他错误都按活着处理。
        return GetLastError() != ERROR_INVALID_PARAMETER;
    }
    const DWORD state = WaitForSingleObject(process, 0);
    CloseHandle(process);
    return state == WAIT_TIMEOUT;
#else
    if (::kill(static_cast<pid_t>(pid), 0) == 0) {
        return true;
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

// 队列头是否自洽：tail 必须等于 head 加 count 再取模。
// 写入和取出都是先动指针再动计数，崩溃在中间时这条关系会被打破。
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
    return queue->tail == expectTail;
}

// 接管后的修复。断面的已占用槽数按实际重算；队列头对不上的清空。
// 清空只丢那一条没写完的记录，代价由接管告警体现。返回清空的队列数。
int repairAfterTakeover(unsigned char *block)
{
    ShmHeader *header = shmHeader(block);
    if (header->magic != kMagic) {
        // 段还没有写完头，没有可修复的内容。
        return 0;
    }
    AnalogSlot *analog = analogSlots(header);
    std::uint32_t used = 0;
    for (std::uint32_t i = 0; i < tableSlots(header->analogCapacity); ++i) {
        if (analog[i].occupied != 0) {
            used += 1;
        }
    }
    header->analogCount = used;
    DigitalSlot *digital = digitalSlots(header);
    used = 0;
    for (std::uint32_t i = 0; i < tableSlots(header->digitalCapacity); ++i) {
        if (digital[i].occupied != 0) {
            used += 1;
        }
    }
    header->digitalCount = used;
    PowerSlot *power = reinterpret_cast<PowerSlot *>(block + header->powerOffset);
    used = 0;
    for (std::uint32_t i = 0; i < tableSlots(header->powerCapacity); ++i) {
        if (power[i].occupied != 0) {
            used += 1;
        }
    }
    header->powerCount = used;

    const std::uint32_t offsets[kQueueCount] = {
        header->ycOffset, header->yxOffset, header->soeOffset, header->cmdOffset,
        header->controlResultOffset, header->controlDownOffset, header->ackOffset, header->ymOffset,
        header->manualOffset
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
void takeOver(unsigned char *block, int deadPid)
{
    const int reset = repairAfterTakeover(block);
    ShmHeader *header = shmHeader(block);
    header->takeoverCount += 1;
    header->lastTakeoverPid = static_cast<std::uint32_t>(deadPid);
    qWarning("arp_rtdb: took over the shared segment from dead pid %d, reset %d queue(s)",
             deadPid, reset);
}

// 占住共享段的锁。锁字为 0 表示空闲，否则是持锁者的进程号。
// 每次加锁、解锁心跳计数都加一。等待方看到心跳不动超过 kLockStaleMs，
// 再检查持锁进程是否还在；已经不在才接管。活着的持锁者不被接管，超过 kLockWaitMs 放弃。
bool acquireShared(unsigned char *block, int owner)
{
    ShmHeader *header = shmHeader(block);
    if (header->lockOwner.testAndSetOrdered(0, owner)) {
        header->lockBeat.fetchAndAddOrdered(1);
        return true;
    }
    QElapsedTimer clock;
    clock.start();
    while (clock.nsecsElapsed() < kLockSpinNs) {
        QThread::yieldCurrentThread();
        if (header->lockOwner.loadAcquire() == 0 && header->lockOwner.testAndSetOrdered(0, owner)) {
            header->lockBeat.fetchAndAddOrdered(1);
            return true;
        }
    }
    int lastBeat = header->lockBeat.loadAcquire();
    qint64 lastChange = 0;
    for (;;) {
        if (header->lockOwner.testAndSetOrdered(0, owner)) {
            header->lockBeat.fetchAndAddOrdered(1);
            return true;
        }
        const int holder = header->lockOwner.loadAcquire();
        const qint64 now = clock.elapsed();
        const int beat = header->lockBeat.loadAcquire();
        if (beat != lastBeat) {
            lastBeat = beat;
            lastChange = now;
        } else if (holder != 0 && now - lastChange >= kLockStaleMs && !processAlive(holder)) {
            if (header->lockOwner.testAndSetOrdered(holder, owner)) {
                takeOver(block, holder);
                header->lockBeat.fetchAndAddOrdered(1);
                return true;
            }
        }
        if (now >= kLockWaitMs) {
            return false;
        }
        QThread::usleep(200);
    }
}

// 解锁。只有锁字还是自己的进程号才清零，被接管过的锁不动。
void releaseShared(unsigned char *block, int owner)
{
    ShmHeader *header = shmHeader(block);
    header->lockBeat.fetchAndAddOrdered(1);
    header->lockOwner.testAndSetOrdered(owner, 0);
}

// 只改断面，不进队列（updateYcImage 与成批回写共用）。调用方须已持有锁。
WriteStatus storeYcImage(ShmHeader *header, const AnalogValue &value)
{
    bool found = false;
    AnalogSlot *slot = probe(analogSlots(header),
                             tableSlots(header->analogCapacity),
                             value.YCSIGNALID,
                             &AnalogSlot::YCSIGNALID,
                             &found);
    if (!found && (slot == nullptr || header->analogCount >= header->analogCapacity)) {
        return kNoSlot;
    }
    if (!found) {
        slot->occupied = 1;
        slot->manual = 0;
        slot->YCSIGNALID = value.YCSIGNALID;
        header->analogCount += 1;
    }
    slot->REALVALUE = value.REALVALUE;
    slot->STATUS = value.STATUS;
    slot->CURRENTTIMETAG = value.CURRENTTIMETAG;
    slot->BREAKLIMIT = value.BREAKLIMIT;
    return kOk;
}

WriteStatus storeYxImage(ShmHeader *header, const DigitalValue &value)
{
    bool found = false;
    DigitalSlot *slot = probe(digitalSlots(header),
                              tableSlots(header->digitalCapacity),
                              value.YXSIGNALID,
                              &DigitalSlot::YXSIGNALID,
                              &found);
    if (!found && (slot == nullptr || header->digitalCount >= header->digitalCapacity)) {
        return kNoSlot;
    }
    if (!found) {
        slot->occupied = 1;
        slot->manual = 0;
        slot->YXSIGNALID = value.YXSIGNALID;
        header->digitalCount += 1;
    }
    slot->REALVALUE = value.REALVALUE;
    slot->STATUS = value.STATUS;
    slot->CURRENTTIMETAG = value.CURRENTTIMETAG;
    slot->unacked = value.unacked;
    return kOk;
}

// 只改遥脉断面，不进队列（writePower 与成批写共用）。调用方须已持有锁。
WriteStatus storePowerImage(unsigned char *block, const PowerValue &value)
{
    ShmHeader *header = shmHeader(block);
    PowerSlot *table = reinterpret_cast<PowerSlot *>(block + header->powerOffset);
    bool found = false;
    PowerSlot *slot = probe(table,
                            tableSlots(header->powerCapacity),
                            value.YMSIGNALID,
                            &PowerSlot::YMSIGNALID,
                            &found);
    if (!found && (slot == nullptr || header->powerCount >= header->powerCapacity)) {
        return kNoSlot;
    }
    if (!found) {
        slot->occupied = 1;
        slot->manual = 0;
        slot->YMSIGNALID = value.YMSIGNALID;
        header->powerCount += 1;
    }
    slot->REALVALUE = value.REALVALUE;
    slot->STATUS = value.STATUS;
    slot->CURRENTTIMETAG = value.CURRENTTIMETAG;
    return kOk;
}

// 一次最多取出 maxCount 条追加到 out。调用方须已持有锁，out 已预留空间。
template <typename T>
int popInto(unsigned char *base, std::uint32_t offset, std::vector<T> *out, int maxCount)
{
    int count = 0;
    T value;
    while (count < maxCount && queuePop<T>(base, offset, &value)) {
        out->push_back(value);
        count += 1;
    }
    return count;
}

bool validManualState(int state)
{
    return state == ManualStateNone || state == ManualStateSet || state == ManualStateBlocked;
}

// 一个点的人工状态。点不在断面里返回 -1。调用方须已持有锁。
int manualStateOf(unsigned char *block, int pointType, std::int64_t pointId)
{
    ShmHeader *header = shmHeader(block);
    bool found = false;
    if (pointType == ManualPointAnalog) {
        const AnalogSlot *slot = probe(analogSlots(header), tableSlots(header->analogCapacity),
                                       pointId, &AnalogSlot::YCSIGNALID, &found);
        return found && slot != nullptr ? static_cast<int>(slot->manual) : -1;
    }
    if (pointType == ManualPointDigital) {
        const DigitalSlot *slot = probe(digitalSlots(header), tableSlots(header->digitalCapacity),
                                        pointId, &DigitalSlot::YXSIGNALID, &found);
        return found && slot != nullptr ? static_cast<int>(slot->manual) : -1;
    }
    if (pointType == ManualPointPower) {
        PowerSlot *table = reinterpret_cast<PowerSlot *>(block + header->powerOffset);
        const PowerSlot *slot = probe(table, tableSlots(header->powerCapacity), pointId,
                                      &PowerSlot::YMSIGNALID, &found);
        return found && slot != nullptr ? static_cast<int>(slot->manual) : -1;
    }
    return -1;
}

// 遍历一张槽表，收集人工状态非 0 的点。
template <typename Slot>
int collectManual(const Slot *table, std::uint32_t slotCount, std::int64_t Slot::*key,
                  std::vector<std::int64_t> *ids, std::vector<int> *states)
{
    int count = 0;
    for (std::uint32_t i = 0; i < slotCount; ++i) {
        if (table[i].occupied != 0 && table[i].manual != ManualStateNone) {
            ids->push_back(table[i].*key);
            states->push_back(static_cast<int>(table[i].manual));
            count += 1;
        }
    }
    return count;
}

} // namespace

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
            m_held = acquireShared(m_impl->block, m_owner);
        }

        ~Access()
        {
            if (m_held && m_impl->shared) {
                releaseShared(m_impl->block, m_owner);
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

    Impl()
        : mutex()
        , block(nullptr)
        , bytes(0)
        , open(false)
        , shared(false)
        , adopted(false)
        , pid(0)
    {
    }

    // 附着 segment（已设好键）上已有的段并校验。调用方须已持有 mutex。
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
        // 校验头要在锁内做，否则可能读到创建方写到一半的头。
        const int self = currentPid();
        if (!acquireShared(data, self)) {
            segment.detach();
            return kSystemError;
        }
        const bool valid = headerUsable(data, static_cast<std::uint64_t>(size));
        const std::uint32_t total = valid ? shmHeader(data)->totalBytes : 0;
        releaseShared(data, self);
        if (!valid) {
            segment.detach();
            return kBadLayout;
        }
        block = data;
        bytes = total;
        open = true;
        shared = true;
        pid = self;
        return kOk;
    }

    ~Impl()
    {
        release();
    }

    // 释放本进程持有的块或映射。调用方须已持有 mutex。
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
    }

    QMutex mutex;
    unsigned char *block;
    std::uint32_t bytes;
    bool open;
    bool shared;
    // createShared 接管了已有的段（宿主重启时别的进程还附着着），见 RtdbMng::adoptedSegment。
    bool adopted;
    // 写进锁字的进程号，建段、附着时取一次，免得每次加锁都做一次系统调用。
    int pid;
    QSharedMemory segment;
};

RtdbMng &RtdbMng::instance()
{
    static RtdbMng memory;
    return memory;
}

RtdbMng::RtdbMng()
    : impl_(new Impl())
{
}

RtdbMng::~RtdbMng()
{
    delete impl_;
    impl_ = nullptr;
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
    if (impl_ == nullptr || !impl_->open || impl_->block == nullptr) {
        return false;
    }
    const ShmHeader *header = shmHeader(impl_->block);
    return header->magic == kMagic && header->version == kVersion;
}

WriteStatus RtdbMng::open(const Capacity &capacity)
{
    QMutexLocker locker(&impl_->mutex);
    if (impl_->open) {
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
    impl_->block = block;
    impl_->bytes = layout.total;
    impl_->open = true;
    impl_->shared = false;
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
    const QString name = segmentName(instanceName);
    QMutexLocker locker(&impl_->mutex);
    if (impl_->open) {
        return kAlreadyOpen;
    }
    impl_->segment.setKey(name);
    bool created = impl_->segment.create(static_cast<int>(layout.total));
    // 先记下建段失败的原因：reclaimOrphan 会附着、分离一次，把 error() 换掉。
    bool exists = !created && impl_->segment.error() == QSharedMemory::AlreadyExists;
    if (exists && reclaimOrphan(&impl_->segment)) {
        created = impl_->segment.create(static_cast<int>(layout.total));
        exists = !created && impl_->segment.error() == QSharedMemory::AlreadyExists;
    }
    if (exists) {
        // 同名段还有进程附着着：宿主重启了，前置、scada 等还在用这个段。接管它接着当宿主，
        // 段里的断面、队列都不动，现场数据不断、不跳；容量以现有段为准。
        // 布局对不上（只换了一部分程序的版本）时返回 kBadLayout，要先停掉全部进程。
        const WriteStatus adopted = impl_->attachExisting();
        if (adopted == kOk) {
            impl_->adopted = true;
            return kOk;
        }
        return adopted == kBadLayout ? kBadLayout : kAlreadyOpen;
    }
    if (!created) {
        return kSystemError;
    }
    // 新段由系统清零，锁字为零。先占锁再写头，附着方要么拿不到锁，要么看到写完的头。
    unsigned char *block = static_cast<unsigned char *>(impl_->segment.data());
    if (block == nullptr || !acquireShared(block, currentPid())) {
        impl_->segment.detach();
        return kSystemError;
    }
    publish(block, capacity, layout);
    releaseShared(block, currentPid());
    impl_->block = block;
    impl_->bytes = layout.total;
    impl_->open = true;
    impl_->shared = true;
    impl_->pid = currentPid();
    return kOk;
}

WriteStatus RtdbMng::attachShared(const std::string &instanceName)
{
    if (!validInstanceName(instanceName)) {
        return kBadArgument;
    }
    const QString name = segmentName(instanceName);
    QMutexLocker locker(&impl_->mutex);
    if (impl_->open) {
        return kAlreadyOpen;
    }
    impl_->segment.setKey(name);
    if (!hostSegmentPresent(impl_->segment)) {
        return kNoSegment;
    }
    return impl_->attachExisting();
}

bool RtdbMng::adoptedSegment() const
{
    Impl::Access access(impl_);
    return access.held() && usable() && impl_->adopted;
}

void RtdbMng::close()
{
    QMutexLocker locker(&impl_->mutex);
    impl_->release();
}

bool RtdbMng::isOpen() const
{
    Impl::Access access(impl_);
    if (!access.held()) {
        return false;
    }
    return usable();
}

bool RtdbMng::isShared() const
{
    Impl::Access access(impl_);
    if (!access.held()) {
        return false;
    }
    return impl_->shared && usable();
}

std::uint32_t RtdbMng::sharedBytes() const
{
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return 0;
    }
    return impl_->bytes;
}

WriteStatus RtdbMng::publishConfigVersion(std::int64_t version)
{
    Impl::Access access(impl_);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    ShmHeader *header = shmHeader(impl_->block);
    if (header->configGeneration == 0 || header->configVersion != version) {
        header->configVersion = version;
        header->configGeneration += 1;
        if (header->configGeneration == 0) {
            // 绕回 0 会被当成「还没读到」，跳过它。
            header->configGeneration = 1;
        }
    }
    return kOk;
}

ConfigStamp RtdbMng::configStamp() const
{
    Impl::Access access(impl_);
    ConfigStamp stamp;
    if (!access.held() || !usable()) {
        return stamp;
    }
    const ShmHeader *header = shmHeader(impl_->block);
    stamp.generation = header->configGeneration;
    stamp.version = header->configVersion;
    return stamp;
}

WriteStatus RtdbMng::beatData(std::int64_t nowMs)
{
    Impl::Access access(impl_);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    shmHeader(impl_->block)->dataBeatMs = nowMs;
    return kOk;
}

std::int64_t RtdbMng::dataBeatMs() const
{
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return 0;
    }
    return shmHeader(impl_->block)->dataBeatMs;
}

bool RtdbMng::dataStale(std::int64_t nowMs) const
{
    const std::int64_t beat = dataBeatMs();
    return beat != 0 && nowMs - beat > kDataSilentMs;
}

Capacity RtdbMng::capacity() const
{
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return Capacity();
    }
    return capacityOf(shmHeader(impl_->block));
}

// 接管次数只在持锁时写入，这里读的时候不抢锁。抢锁读会在持锁者长时间不放时超时，
// 返回 0，把「读不到」和「次数为 0」混在一起。对齐的 32 位读取是原子的，最多滞后一次接管。
std::uint32_t RtdbMng::takeoverCount() const
{
    QMutexLocker locker(&impl_->mutex);
    if (!impl_->shared || !usable()) {
        return 0;
    }
    return shmHeader(impl_->block)->takeoverCount;
}

WriteStatus RtdbMng::writeYc(const AnalogValue &value)
{
    Impl::Access access(impl_);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    ShmHeader *header = shmHeader(impl_->block);
    QueueHeader *queue = queueAt(impl_->block, header->ycOffset);
    bool found = false;
    AnalogSlot *slot = probe(analogSlots(header),
                             tableSlots(header->analogCapacity),
                             value.YCSIGNALID,
                             &AnalogSlot::YCSIGNALID,
                             &found);
    if (!found && (slot == nullptr || header->analogCount >= header->analogCapacity)) {
        return kNoSlot;
    }
    // 背压：队列没有空位时，断面也不改。
    if (queueFull(queue)) {
        return kQueueFull;
    }
    if (!found) {
        slot->occupied = 1;
        slot->manual = 0;
        slot->YCSIGNALID = value.YCSIGNALID;
        header->analogCount += 1;
    }
    // 置数、封锁中的点：现场值照常入队（scada 记下最近现场值），断面不动。
    if (slot->manual == ManualStateNone) {
        slot->REALVALUE = value.REALVALUE;
        slot->STATUS = value.STATUS;
        slot->CURRENTTIMETAG = value.CURRENTTIMETAG;
    }
    queuePush(queue, recordsAt<AnalogValue>(impl_->block, header->ycOffset), value);
    return kOk;
}

WriteStatus RtdbMng::writeYx(const DigitalValue &value)
{
    Impl::Access access(impl_);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    ShmHeader *header = shmHeader(impl_->block);
    QueueHeader *queue = queueAt(impl_->block, header->yxOffset);
    bool found = false;
    DigitalSlot *slot = probe(digitalSlots(header),
                              tableSlots(header->digitalCapacity),
                              value.YXSIGNALID,
                              &DigitalSlot::YXSIGNALID,
                              &found);
    if (!found && (slot == nullptr || header->digitalCount >= header->digitalCapacity)) {
        return kNoSlot;
    }
    if (queueFull(queue)) {
        return kQueueFull;
    }
    if (!found) {
        slot->occupied = 1;
        slot->manual = 0;
        slot->YXSIGNALID = value.YXSIGNALID;
        header->digitalCount += 1;
    }
    if (slot->manual == ManualStateNone) {
        slot->REALVALUE = value.REALVALUE;
        slot->STATUS = value.STATUS;
        slot->CURRENTTIMETAG = value.CURRENTTIMETAG;
    }
    queuePush(queue, recordsAt<DigitalValue>(impl_->block, header->yxOffset), value);
    return kOk;
}

WriteStatus RtdbMng::writeSoe(const SoeValue &value)
{
    Impl::Access access(impl_);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    ShmHeader *header = shmHeader(impl_->block);
    QueueHeader *queue = queueAt(impl_->block, header->soeOffset);
    if (queueFull(queue)) {
        return kQueueFull;
    }
    queuePush(queue, recordsAt<SoeValue>(impl_->block, header->soeOffset), value);
    return kOk;
}

WriteStatus RtdbMng::writeCommand(const CommandValue &value)
{
    Impl::Access access(impl_);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    ShmHeader *header = shmHeader(impl_->block);
    QueueHeader *queue = queueAt(impl_->block, header->cmdOffset);
    if (queueFull(queue)) {
        return kQueueFull;
    }
    queuePush(queue, recordsAt<CommandValue>(impl_->block, header->cmdOffset), value);
    return kOk;
}

bool RtdbMng::readYc(std::int64_t ycSignalId, AnalogValue *out) const
{
    if (out == nullptr) {
        return false;
    }
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return false;
    }
    ShmHeader *header = shmHeader(impl_->block);
    bool found = false;
    const AnalogSlot *slot = probe(analogSlots(header),
                                   tableSlots(header->analogCapacity),
                                   ycSignalId,
                                   &AnalogSlot::YCSIGNALID,
                                   &found);
    if (!found || slot == nullptr) {
        return false;
    }
    loadAnalog(slot, out);
    return true;
}

bool RtdbMng::readYx(std::int64_t yxSignalId, DigitalValue *out) const
{
    if (out == nullptr) {
        return false;
    }
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return false;
    }
    ShmHeader *header = shmHeader(impl_->block);
    bool found = false;
    const DigitalSlot *slot = probe(digitalSlots(header),
                                    tableSlots(header->digitalCapacity),
                                    yxSignalId,
                                    &DigitalSlot::YXSIGNALID,
                                    &found);
    if (!found || slot == nullptr) {
        return false;
    }
    loadDigital(slot, out);
    return true;
}

int RtdbMng::readYcBatch(const std::vector<std::int64_t> &ids,
                         std::vector<AnalogValue> *out,
                         std::vector<bool> *found) const
{
    if (out == nullptr || found == nullptr) {
        return 0;
    }
    out->assign(ids.size(), AnalogValue());
    found->assign(ids.size(), false);
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return 0;
    }
    ShmHeader *header = shmHeader(impl_->block);
    int hits = 0;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        bool hit = false;
        const AnalogSlot *slot = probe(analogSlots(header),
                                       tableSlots(header->analogCapacity),
                                       ids[i],
                                       &AnalogSlot::YCSIGNALID,
                                       &hit);
        if (hit && slot != nullptr) {
            loadAnalog(slot, &(*out)[i]);
            (*found)[i] = true;
            hits += 1;
        }
    }
    return hits;
}

int RtdbMng::readYxBatch(const std::vector<std::int64_t> &ids,
                         std::vector<DigitalValue> *out,
                         std::vector<bool> *found) const
{
    if (out == nullptr || found == nullptr) {
        return 0;
    }
    out->assign(ids.size(), DigitalValue());
    found->assign(ids.size(), false);
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return 0;
    }
    ShmHeader *header = shmHeader(impl_->block);
    int hits = 0;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        bool hit = false;
        const DigitalSlot *slot = probe(digitalSlots(header),
                                        tableSlots(header->digitalCapacity),
                                        ids[i],
                                        &DigitalSlot::YXSIGNALID,
                                        &hit);
        if (hit && slot != nullptr) {
            loadDigital(slot, &(*out)[i]);
            (*found)[i] = true;
            hits += 1;
        }
    }
    return hits;
}

int RtdbMng::readPowerBatch(const std::vector<std::int64_t> &ids,
                            std::vector<PowerValue> *out,
                            std::vector<bool> *found) const
{
    if (out == nullptr || found == nullptr) {
        return 0;
    }
    out->assign(ids.size(), PowerValue());
    found->assign(ids.size(), false);
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return 0;
    }
    ShmHeader *header = shmHeader(impl_->block);
    PowerSlot *table = reinterpret_cast<PowerSlot *>(impl_->block + header->powerOffset);
    int hits = 0;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        bool hit = false;
        const PowerSlot *slot = probe(table,
                                      tableSlots(header->powerCapacity),
                                      ids[i],
                                      &PowerSlot::YMSIGNALID,
                                      &hit);
        if (hit && slot != nullptr) {
            PowerValue &value = (*out)[i];
            value.YMSIGNALID = slot->YMSIGNALID;
            value.REALVALUE = slot->REALVALUE;
            value.STATUS = slot->STATUS;
            value.CURRENTTIMETAG = slot->CURRENTTIMETAG;
            (*found)[i] = true;
            hits += 1;
        }
    }
    return hits;
}

bool RtdbMng::popYc(AnalogValue *out)
{
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return false;
    }
    return queuePop<AnalogValue>(impl_->block, shmHeader(impl_->block)->ycOffset, out);
}

bool RtdbMng::popYx(DigitalValue *out)
{
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return false;
    }
    return queuePop<DigitalValue>(impl_->block, shmHeader(impl_->block)->yxOffset, out);
}

int RtdbMng::popYcBatch(std::vector<AnalogValue> *out, int maxCount)
{
    if (out == nullptr || maxCount <= 0) {
        return 0;
    }
    // 先在锁外预留空间，锁内只做拷贝。
    out->reserve(out->size() + static_cast<std::size_t>(maxCount));
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return 0;
    }
    return popInto(impl_->block, shmHeader(impl_->block)->ycOffset, out, maxCount);
}

int RtdbMng::popYxBatch(std::vector<DigitalValue> *out, int maxCount)
{
    if (out == nullptr || maxCount <= 0) {
        return 0;
    }
    out->reserve(out->size() + static_cast<std::size_t>(maxCount));
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return 0;
    }
    return popInto(impl_->block, shmHeader(impl_->block)->yxOffset, out, maxCount);
}

bool RtdbMng::popSoe(SoeValue *out)
{
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return false;
    }
    return queuePop<SoeValue>(impl_->block, shmHeader(impl_->block)->soeOffset, out);
}

bool RtdbMng::popCommand(CommandValue *out)
{
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return false;
    }
    return queuePop<CommandValue>(impl_->block, shmHeader(impl_->block)->cmdOffset, out);
}

int RtdbMng::queueCount(QueueKind kind) const
{
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return 0;
    }
    return depthOf(impl_->block, kind);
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

int RtdbMng::analogCount() const
{
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return 0;
    }
    return static_cast<int>(shmHeader(impl_->block)->analogCount);
}

int RtdbMng::digitalCount() const
{
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return 0;
    }
    return static_cast<int>(shmHeader(impl_->block)->digitalCount);
}

WriteStatus RtdbMng::updateYcImage(const AnalogValue &value)
{
    Impl::Access access(impl_);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    return storeYcImage(shmHeader(impl_->block), value);
}

WriteStatus RtdbMng::updateYxImage(const DigitalValue &value)
{
    Impl::Access access(impl_);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    return storeYxImage(shmHeader(impl_->block), value);
}

int RtdbMng::updateYcImages(const std::vector<AnalogValue> &values)
{
    if (values.empty()) {
        return 0;
    }
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return 0;
    }
    ShmHeader *header = shmHeader(impl_->block);
    int written = 0;
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (storeYcImage(header, values[i]) == kOk) {
            written += 1;
        }
    }
    return written;
}

int RtdbMng::updateYxImages(const std::vector<DigitalValue> &values)
{
    if (values.empty()) {
        return 0;
    }
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return 0;
    }
    ShmHeader *header = shmHeader(impl_->block);
    int written = 0;
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (storeYxImage(header, values[i]) == kOk) {
            written += 1;
        }
    }
    return written;
}

WriteStatus RtdbMng::writePower(const PowerValue &value)
{
    Impl::Access access(impl_);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    return storePowerImage(impl_->block, value);
}

int RtdbMng::writePowers(const std::vector<PowerValue> &values)
{
    if (values.empty()) {
        return 0;
    }
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return 0;
    }
    int written = 0;
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (storePowerImage(impl_->block, values[i]) == kOk) {
            written += 1;
        }
    }
    return written;
}

bool RtdbMng::readPower(std::int64_t ymSignalId, PowerValue *out) const
{
    if (out == nullptr) {
        return false;
    }
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return false;
    }
    ShmHeader *header = shmHeader(impl_->block);
    PowerSlot *table = reinterpret_cast<PowerSlot *>(impl_->block + header->powerOffset);
    bool found = false;
    const PowerSlot *slot = probe(table,
                                  tableSlots(header->powerCapacity),
                                  ymSignalId,
                                  &PowerSlot::YMSIGNALID,
                                  &found);
    if (!found || slot == nullptr) {
        return false;
    }
    out->YMSIGNALID = slot->YMSIGNALID;
    out->REALVALUE = slot->REALVALUE;
    out->STATUS = slot->STATUS;
    out->CURRENTTIMETAG = slot->CURRENTTIMETAG;
    return true;
}

WriteStatus RtdbMng::writeControlResult(const ControlResult &value)
{
    Impl::Access access(impl_);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    ShmHeader *header = shmHeader(impl_->block);
    QueueHeader *queue = queueAt(impl_->block, header->controlResultOffset);
    if (queueFull(queue)) {
        return kQueueFull;
    }
    queuePush(queue, recordsAt<ControlResult>(impl_->block, header->controlResultOffset), value);
    return kOk;
}

bool RtdbMng::popControlResult(ControlResult *out)
{
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return false;
    }
    return queuePop<ControlResult>(impl_->block, shmHeader(impl_->block)->controlResultOffset,
                                   out);
}

int RtdbMng::controlResultCount() const
{
    return queueCount(kQueueControlResult);
}

WriteStatus RtdbMng::writeControlDown(const CommandValue &value)
{
    Impl::Access access(impl_);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    ShmHeader *header = shmHeader(impl_->block);
    QueueHeader *queue = queueAt(impl_->block, header->controlDownOffset);
    if (queueFull(queue)) {
        return kQueueFull;
    }
    queuePush(queue, recordsAt<CommandValue>(impl_->block, header->controlDownOffset), value);
    return kOk;
}

bool RtdbMng::popControlDown(CommandValue *out)
{
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return false;
    }
    return queuePop<CommandValue>(impl_->block, shmHeader(impl_->block)->controlDownOffset, out);
}

int RtdbMng::controlDownCount() const
{
    return queueCount(kQueueControlDown);
}

WriteStatus RtdbMng::writeAck(const AckValue &value)
{
    Impl::Access access(impl_);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    ShmHeader *header = shmHeader(impl_->block);
    QueueHeader *queue = queueAt(impl_->block, header->ackOffset);
    if (queueFull(queue)) {
        return kQueueFull;
    }
    queuePush(queue, recordsAt<AckValue>(impl_->block, header->ackOffset), value);
    return kOk;
}

bool RtdbMng::popAck(AckValue *out)
{
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return false;
    }
    return queuePop<AckValue>(impl_->block, shmHeader(impl_->block)->ackOffset, out);
}

QueueCursor RtdbMng::cursorAtEnd(QueueKind kind) const
{
    QueueCursor cursor;
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return cursor;
    }
    const ShmHeader *header = shmHeader(impl_->block);
    std::uint32_t offset = header->ycOffset;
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
    case kQueueYm:
        offset = header->ymOffset;
        break;
    case kQueueAck:
        offset = header->ackOffset;
        break;
    case kQueueCommand:
        offset = header->cmdOffset;
        break;
    case kQueueManual:
        offset = header->manualOffset;
        break;
    case kQueueControlResult:
        offset = header->controlResultOffset;
        break;
    default:
        return cursor;
    }
    cursor.next = queueAt(impl_->block, offset)->pushed;
    return cursor;
}

int RtdbMng::readSoeSince(QueueCursor *cursor,
                          std::vector<SoeValue> *out,
                          int maxCount,
                          std::uint64_t *lost) const
{
    if (cursor == nullptr || out == nullptr || lost == nullptr || maxCount <= 0) {
        return 0;
    }
    out->assign(static_cast<std::size_t>(maxCount), SoeValue());
    *lost = 0;
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        out->clear();
        return 0;
    }
    const ShmHeader *header = shmHeader(impl_->block);
    const int count = readSince(impl_->block, header->soeOffset, &cursor->next, out->data(),
                                maxCount, lost);
    out->resize(static_cast<std::size_t>(count));
    return count;
}

int RtdbMng::readYcSince(QueueCursor *cursor,
                         std::vector<AnalogValue> *out,
                         int maxCount,
                         std::uint64_t *lost) const
{
    if (cursor == nullptr || out == nullptr || lost == nullptr || maxCount <= 0) {
        return 0;
    }
    out->assign(static_cast<std::size_t>(maxCount), AnalogValue());
    *lost = 0;
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        out->clear();
        return 0;
    }
    const ShmHeader *header = shmHeader(impl_->block);
    const int count = readSince(impl_->block, header->ycOffset, &cursor->next, out->data(),
                                maxCount, lost);
    out->resize(static_cast<std::size_t>(count));
    return count;
}

int RtdbMng::readYxSince(QueueCursor *cursor,
                         std::vector<DigitalValue> *out,
                         int maxCount,
                         std::uint64_t *lost) const
{
    if (cursor == nullptr || out == nullptr || lost == nullptr || maxCount <= 0) {
        return 0;
    }
    out->assign(static_cast<std::size_t>(maxCount), DigitalValue());
    *lost = 0;
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        out->clear();
        return 0;
    }
    const ShmHeader *header = shmHeader(impl_->block);
    const int count = readSince(impl_->block, header->yxOffset, &cursor->next, out->data(),
                                maxCount, lost);
    out->resize(static_cast<std::size_t>(count));
    return count;
}

int RtdbMng::ackCount() const
{
    return queueCount(kQueueAck);
}

WriteStatus RtdbMng::writeYm(const PowerValue &value)
{
    Impl::Access access(impl_);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    ShmHeader *header = shmHeader(impl_->block);
    QueueHeader *queue = queueAt(impl_->block, header->ymOffset);
    PowerSlot *table = reinterpret_cast<PowerSlot *>(impl_->block + header->powerOffset);
    bool found = false;
    PowerSlot *slot = probe(table,
                            tableSlots(header->powerCapacity),
                            value.YMSIGNALID,
                            &PowerSlot::YMSIGNALID,
                            &found);
    if (!found && (slot == nullptr || header->powerCount >= header->powerCapacity)) {
        return kNoSlot;
    }
    // 背压与 writeYc 相同：队列没有空位时，断面也不改。
    if (queueFull(queue)) {
        return kQueueFull;
    }
    if (!found) {
        slot->occupied = 1;
        slot->manual = 0;
        slot->YMSIGNALID = value.YMSIGNALID;
        header->powerCount += 1;
    }
    if (slot->manual == ManualStateNone) {
        slot->REALVALUE = value.REALVALUE;
        slot->STATUS = value.STATUS;
        slot->CURRENTTIMETAG = value.CURRENTTIMETAG;
    }
    queuePush(queue, recordsAt<PowerValue>(impl_->block, header->ymOffset), value);
    return kOk;
}

bool RtdbMng::popYm(PowerValue *out)
{
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return false;
    }
    return queuePop<PowerValue>(impl_->block, shmHeader(impl_->block)->ymOffset, out);
}

int RtdbMng::popYmBatch(std::vector<PowerValue> *out, int maxCount)
{
    if (out == nullptr || maxCount <= 0) {
        return 0;
    }
    out->reserve(out->size() + static_cast<std::size_t>(maxCount));
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return 0;
    }
    return popInto(impl_->block, shmHeader(impl_->block)->ymOffset, out, maxCount);
}

int RtdbMng::readYmSince(QueueCursor *cursor,
                         std::vector<PowerValue> *out,
                         int maxCount,
                         std::uint64_t *lost) const
{
    if (cursor == nullptr || out == nullptr || lost == nullptr || maxCount <= 0) {
        return 0;
    }
    out->assign(static_cast<std::size_t>(maxCount), PowerValue());
    *lost = 0;
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        out->clear();
        return 0;
    }
    const ShmHeader *header = shmHeader(impl_->block);
    const int count = readSince(impl_->block, header->ymOffset, &cursor->next, out->data(),
                                maxCount, lost);
    out->resize(static_cast<std::size_t>(count));
    return count;
}

int RtdbMng::ymCount() const
{
    return queueCount(kQueueYm);
}

int RtdbMng::powerCount() const
{
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return 0;
    }
    return static_cast<int>(shmHeader(impl_->block)->powerCount);
}

WriteStatus RtdbMng::writeManual(const ManualCommand &value)
{
    Impl::Access access(impl_);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    ShmHeader *header = shmHeader(impl_->block);
    QueueHeader *queue = queueAt(impl_->block, header->manualOffset);
    if (queueFull(queue)) {
        return kQueueFull;
    }
    queuePush(queue, recordsAt<ManualCommand>(impl_->block, header->manualOffset), value);
    return kOk;
}

bool RtdbMng::popManual(ManualCommand *out)
{
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return false;
    }
    return queuePop<ManualCommand>(impl_->block, shmHeader(impl_->block)->manualOffset, out);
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
    Impl::Access access(impl_);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    ShmHeader *header = shmHeader(impl_->block);
    const WriteStatus status = storeYcImage(header, value);
    if (status != kOk) {
        return status;
    }
    bool found = false;
    AnalogSlot *slot = probe(analogSlots(header), tableSlots(header->analogCapacity),
                             value.YCSIGNALID, &AnalogSlot::YCSIGNALID, &found);
    slot->manual = static_cast<std::uint32_t>(state);
    return kOk;
}

WriteStatus RtdbMng::setManualYx(const DigitalValue &value, int state)
{
    if (!validManualState(state)) {
        return kBadArgument;
    }
    Impl::Access access(impl_);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    ShmHeader *header = shmHeader(impl_->block);
    const WriteStatus status = storeYxImage(header, value);
    if (status != kOk) {
        return status;
    }
    bool found = false;
    DigitalSlot *slot = probe(digitalSlots(header), tableSlots(header->digitalCapacity),
                              value.YXSIGNALID, &DigitalSlot::YXSIGNALID, &found);
    slot->manual = static_cast<std::uint32_t>(state);
    return kOk;
}

WriteStatus RtdbMng::setManualPower(const PowerValue &value, int state)
{
    if (!validManualState(state)) {
        return kBadArgument;
    }
    Impl::Access access(impl_);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    const WriteStatus status = storePowerImage(impl_->block, value);
    if (status != kOk) {
        return status;
    }
    ShmHeader *header = shmHeader(impl_->block);
    PowerSlot *table = reinterpret_cast<PowerSlot *>(impl_->block + header->powerOffset);
    bool found = false;
    PowerSlot *slot = probe(table, tableSlots(header->powerCapacity), value.YMSIGNALID,
                            &PowerSlot::YMSIGNALID, &found);
    slot->manual = static_cast<std::uint32_t>(state);
    return kOk;
}

int RtdbMng::manualState(int pointType, std::int64_t pointId) const
{
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return -1;
    }
    return manualStateOf(impl_->block, pointType, pointId);
}

int RtdbMng::readManualPoints(int pointType, std::vector<std::int64_t> *ids,
                              std::vector<int> *states) const
{
    if (ids == nullptr || states == nullptr) {
        return 0;
    }
    ids->clear();
    states->clear();
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return 0;
    }
    ShmHeader *header = shmHeader(impl_->block);
    if (pointType == ManualPointAnalog) {
        return collectManual(analogSlots(header), tableSlots(header->analogCapacity),
                             &AnalogSlot::YCSIGNALID, ids, states);
    }
    if (pointType == ManualPointDigital) {
        return collectManual(digitalSlots(header), tableSlots(header->digitalCapacity),
                             &DigitalSlot::YXSIGNALID, ids, states);
    }
    if (pointType == ManualPointPower) {
        const PowerSlot *table
            = reinterpret_cast<const PowerSlot *>(impl_->block + header->powerOffset);
        return collectManual(table, tableSlots(header->powerCapacity), &PowerSlot::YMSIGNALID,
                             ids, states);
    }
    return 0;
}

WriteStatus RtdbMng::setNodeRole(int role)
{
    if (role < NodeRoleUnknown || role > NodeRoleStandby) {
        return kBadArgument;
    }
    Impl::Access access(impl_);
    if (!access.held()) {
        return kSystemError;
    }
    if (!usable()) {
        return kNotOpen;
    }
    shmHeader(impl_->block)->nodeRole = static_cast<std::uint32_t>(role);
    return kOk;
}

int RtdbMng::nodeRole() const
{
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        return -1;
    }
    return static_cast<int>(shmHeader(impl_->block)->nodeRole);
}

int RtdbMng::readAckSince(QueueCursor *cursor, std::vector<AckValue> *out, int maxCount,
                          std::uint64_t *lost) const
{
    if (cursor == nullptr || out == nullptr || lost == nullptr || maxCount <= 0) {
        return 0;
    }
    out->assign(static_cast<std::size_t>(maxCount), AckValue());
    *lost = 0;
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        out->clear();
        return 0;
    }
    const ShmHeader *header = shmHeader(impl_->block);
    const int count = readSince(impl_->block, header->ackOffset, &cursor->next, out->data(),
                                maxCount, lost);
    out->resize(static_cast<std::size_t>(count));
    return count;
}

int RtdbMng::readCommandSince(QueueCursor *cursor, std::vector<CommandValue> *out, int maxCount,
                              std::uint64_t *lost) const
{
    if (cursor == nullptr || out == nullptr || lost == nullptr || maxCount <= 0) {
        return 0;
    }
    out->assign(static_cast<std::size_t>(maxCount), CommandValue());
    *lost = 0;
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        out->clear();
        return 0;
    }
    const ShmHeader *header = shmHeader(impl_->block);
    const int count = readSince(impl_->block, header->cmdOffset, &cursor->next, out->data(),
                                maxCount, lost);
    out->resize(static_cast<std::size_t>(count));
    return count;
}

int RtdbMng::readControlResultSince(QueueCursor *cursor, std::vector<ControlResult> *out,
                                    int maxCount, std::uint64_t *lost) const
{
    if (cursor == nullptr || out == nullptr || lost == nullptr || maxCount <= 0) {
        return 0;
    }
    out->assign(static_cast<std::size_t>(maxCount), ControlResult());
    *lost = 0;
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        out->clear();
        return 0;
    }
    const ShmHeader *header = shmHeader(impl_->block);
    const int count = readSince(impl_->block, header->controlResultOffset, &cursor->next,
                                out->data(), maxCount, lost);
    out->resize(static_cast<std::size_t>(count));
    return count;
}

int RtdbMng::readManualSince(QueueCursor *cursor, std::vector<ManualCommand> *out, int maxCount,
                             std::uint64_t *lost) const
{
    if (cursor == nullptr || out == nullptr || lost == nullptr || maxCount <= 0) {
        return 0;
    }
    out->assign(static_cast<std::size_t>(maxCount), ManualCommand());
    *lost = 0;
    Impl::Access access(impl_);
    if (!access.held() || !usable()) {
        out->clear();
        return 0;
    }
    const ShmHeader *header = shmHeader(impl_->block);
    const int count = readSince(impl_->block, header->manualOffset, &cursor->next, out->data(),
                                maxCount, lost);
    out->resize(static_cast<std::size_t>(count));
    return count;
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
    if (size == 0) {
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
    const void *end = std::memchr(field, 0, size);
    const std::size_t length = end == nullptr
        ? size
        : static_cast<std::size_t>(static_cast<const char *>(end) - field);
    return std::string(field, length);
}

} // namespace rtdb
} // namespace arp
