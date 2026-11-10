#include "arp/rtdb/rtdb_mng.h"

#include <QMutex>
#include <QMutexLocker>
#include <QSharedMemory>
#include <QString>
#include <QSystemSemaphore>

#include <cstddef>
#include <cstring>
#include <limits>
#include <new>
#include <type_traits>

namespace arp {
namespace rtdb {
namespace {

const std::uint32_t kMagic = 0x52544442u;
const std::uint32_t kVersion = 1u;
const std::size_t kMaxInstanceName = 64;

// 固定布局的头。进程内块和共享段用同一份布局。
// 容量头记录断面槽数和四条队列深度。附着方据此重算布局，
// 再与头里记录的偏移和总长逐项比对，不一致就拒绝附着。
struct ShmHeader {
    std::uint32_t magic;
    std::uint32_t version;
    std::uint32_t headerBytes;
    std::uint32_t totalBytes;
    std::uint32_t analogCapacity;
    std::uint32_t digitalCapacity;
    std::uint32_t ycCapacity;
    std::uint32_t yxCapacity;
    std::uint32_t soeCapacity;
    std::uint32_t commandCapacity;
    std::uint32_t analogCount;
    std::uint32_t digitalCount;
    std::uint32_t analogOffset;
    std::uint32_t digitalOffset;
    std::uint32_t ycOffset;
    std::uint32_t yxOffset;
    std::uint32_t soeOffset;
    std::uint32_t cmdOffset;
    std::uint32_t reserved[2];
};

struct QueueHeader {
    std::uint32_t capacity;
    std::uint32_t head;
    std::uint32_t tail;
    std::uint32_t count;
};

struct AnalogSlot {
    std::uint32_t occupied;
    std::uint32_t reserved;
    std::int64_t YCSIGNALID;
    double REALVALUE;
    std::int64_t STATUS;
    std::int64_t CURRENTTIMETAG;
};

struct DigitalSlot {
    std::uint32_t occupied;
    std::uint32_t reserved;
    std::int64_t YXSIGNALID;
    double REALVALUE;
    std::int64_t STATUS;
    std::int64_t CURRENTTIMETAG;
};

struct Layout {
    std::uint32_t total;
    std::uint32_t analogOffset;
    std::uint32_t digitalOffset;
    std::uint32_t ycOffset;
    std::uint32_t yxOffset;
    std::uint32_t soeOffset;
    std::uint32_t cmdOffset;
};

static_assert(std::is_trivial<ShmHeader>::value, "ShmHeader");
static_assert(std::is_standard_layout<ShmHeader>::value, "ShmHeader layout");
static_assert(sizeof(ShmHeader) == 80, "ShmHeader size is part of the layout");
static_assert(std::is_trivial<QueueHeader>::value, "QueueHeader");
static_assert(sizeof(QueueHeader) % 8 == 0, "QueueHeader size");
static_assert(std::is_trivial<AnalogValue>::value, "AnalogValue");
static_assert(std::is_standard_layout<AnalogValue>::value, "AnalogValue layout");
static_assert(sizeof(AnalogValue) % 8 == 0, "AnalogValue size");
static_assert(std::is_trivial<DigitalValue>::value, "DigitalValue");
static_assert(sizeof(DigitalValue) % 8 == 0, "DigitalValue size");
static_assert(std::is_trivial<SoeValue>::value, "SoeValue");
static_assert(sizeof(SoeValue) % 8 == 0, "SoeValue size");
static_assert(std::is_trivial<CommandValue>::value, "CommandValue");
static_assert(sizeof(CommandValue) % 8 == 0, "CommandValue size");
static_assert(std::is_trivial<AnalogSlot>::value, "AnalogSlot");
static_assert(sizeof(AnalogSlot) % 8 == 0, "AnalogSlot size");
static_assert(alignof(AnalogSlot) <= 8, "AnalogSlot align");
static_assert(std::is_trivial<DigitalSlot>::value, "DigitalSlot");
static_assert(sizeof(DigitalSlot) % 8 == 0, "DigitalSlot size");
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

bool tableBytes(int count, std::uint64_t stride, std::uint64_t *out)
{
    if (count < 0 || out == nullptr) {
        return false;
    }
    const std::uint64_t limit = ~static_cast<std::uint64_t>(0);
    const std::uint64_t n = static_cast<std::uint64_t>(count);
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
    if (!tableBytes(capacity.analogPoints, sizeof(AnalogSlot), &analogBytes)
        || !tableBytes(capacity.digitalPoints, sizeof(DigitalSlot), &digitalBytes)
        || !queueBytes<AnalogValue>(capacity.ycQueue, &ycBytes)
        || !queueBytes<DigitalValue>(capacity.yxQueue, &yxBytes)
        || !queueBytes<SoeValue>(capacity.soeQueue, &soeBytes)
        || !queueBytes<CommandValue>(capacity.commandQueue, &cmdBytes)) {
        return false;
    }
    std::uint64_t cursor = sizeof(ShmHeader);
    if (!place(&cursor, analogBytes, &layout->analogOffset)
        || !place(&cursor, digitalBytes, &layout->digitalOffset)
        || !place(&cursor, ycBytes, &layout->ycOffset)
        || !place(&cursor, yxBytes, &layout->yxOffset)
        || !place(&cursor, soeBytes, &layout->soeOffset)
        || !place(&cursor, cmdBytes, &layout->cmdOffset)) {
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
    }
    return static_cast<int>(queueAt(block, offset)->count);
}

// 按布局写入头并清空队列。调用方须已持有锁，且整块已清零。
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
    header->reserved[0] = 0;
    header->reserved[1] = 0;
    initQueue(block, layout.ycOffset, capacity.ycQueue);
    initQueue(block, layout.yxOffset, capacity.yxQueue);
    initQueue(block, layout.soeOffset, capacity.soeQueue);
    initQueue(block, layout.cmdOffset, capacity.commandQueue);
}

bool fitsInt(std::uint32_t value)
{
    return value <= static_cast<std::uint32_t>(std::numeric_limits<int>::max());
}

// 容量头重算出的布局必须与头里记录的总长、偏移一致，已占用槽数不能超过槽数。
bool layoutMatches(const ShmHeader *header)
{
    if (!fitsInt(header->analogCapacity) || !fitsInt(header->digitalCapacity)
        || !fitsInt(header->ycCapacity) || !fitsInt(header->yxCapacity)
        || !fitsInt(header->soeCapacity) || !fitsInt(header->commandCapacity)) {
        return false;
    }
    Capacity capacity;
    capacity.analogPoints = static_cast<int>(header->analogCapacity);
    capacity.digitalPoints = static_cast<int>(header->digitalCapacity);
    capacity.ycQueue = static_cast<int>(header->ycCapacity);
    capacity.yxQueue = static_cast<int>(header->yxCapacity);
    capacity.soeQueue = static_cast<int>(header->soeCapacity);
    capacity.commandQueue = static_cast<int>(header->commandCapacity);
    Layout expected;
    std::memset(&expected, 0, sizeof(expected));
    if (!plan(capacity, &expected)) {
        return false;
    }
    if (expected.total != header->totalBytes
        || expected.analogOffset != header->analogOffset
        || expected.digitalOffset != header->digitalOffset
        || expected.ycOffset != header->ycOffset
        || expected.yxOffset != header->yxOffset
        || expected.soeOffset != header->soeOffset
        || expected.cmdOffset != header->cmdOffset) {
        return false;
    }
    return header->analogCount <= header->analogCapacity
        && header->digitalCount <= header->digitalCapacity;
}

// 四条队列头的容量要与容量头一致，计数和读写指针都要在范围内。
bool queuesMatch(unsigned char *block, const ShmHeader *header)
{
    const std::uint32_t offsets[4] = {
        header->ycOffset, header->yxOffset, header->soeOffset, header->cmdOffset
    };
    const std::uint32_t capacities[4] = {
        header->ycCapacity, header->yxCapacity, header->soeCapacity, header->commandCapacity
    };
    for (int i = 0; i < 4; ++i) {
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

// 附着时的头校验。mappedBytes 是段的实际大小。调用方须已持有跨进程锁。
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
}

void loadDigital(const DigitalSlot *slot, DigitalValue *out)
{
    out->YXSIGNALID = slot->YXSIGNALID;
    out->REALVALUE = slot->REALVALUE;
    out->STATUS = slot->STATUS;
    out->CURRENTTIMETAG = slot->CURRENTTIMETAG;
}

// 跨进程共享段名与锁名。段名 arp3000.<实例名>.rtdb，锁名在其后加 .lock。
QString segmentName(const std::string &instanceName)
{
    return QStringLiteral("arp3000.") + QString::fromStdString(instanceName)
        + QStringLiteral(".rtdb");
}

} // namespace

struct RtdbMng::Impl {
    // 每次访问前后的守卫：先进程内 QMutex，共享后端再持有跨进程锁。
    // 锁获取失败时 held() 为 false，调用方直接返回错误，不碰共享数据。
    class Access {
    public:
        explicit Access(Impl *impl)
            : m_impl(impl)
            , m_held(false)
        {
            m_impl->mutex.lock();
            m_held = (m_impl->lock == nullptr) || m_impl->lock->acquire();
        }

        ~Access()
        {
            if (m_held && m_impl->lock != nullptr) {
                m_impl->lock->release();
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
    };

    Impl()
        : mutex()
        , block(nullptr)
        , bytes(0)
        , open(false)
        , shared(false)
        , lock(nullptr)
    {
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
            delete lock;
            lock = nullptr;
        } else {
            delete [] block;
        }
        block = nullptr;
        bytes = 0;
        open = false;
        shared = false;
    }

    QMutex mutex;
    unsigned char *block;
    std::uint32_t bytes;
    bool open;
    bool shared;
    QSharedMemory segment;
    QSystemSemaphore *lock;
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
    if (!plan(capacity, &layout)
        || !fitsInt(layout.total)) {
        return kBadArgument;
    }
    const QString name = segmentName(instanceName);
    // 锁在段创建之前就绪。创建段、清零、写头都在锁内完成，
    // 附着方拿到锁时要么看不到段，要么看到写完的头。
    QSystemSemaphore *lock = new (std::nothrow)
        QSystemSemaphore(name + QStringLiteral(".lock"), 1);
    if (lock == nullptr) {
        return kNoMemory;
    }
    QMutexLocker locker(&impl_->mutex);
    if (impl_->open) {
        delete lock;
        return kAlreadyOpen;
    }
    if (!lock->acquire()) {
        delete lock;
        return kSystemError;
    }
    impl_->segment.setKey(name);
    if (!impl_->segment.create(static_cast<int>(layout.total))) {
        const bool exists = impl_->segment.error() == QSharedMemory::AlreadyExists;
        lock->release();
        delete lock;
        return exists ? kAlreadyOpen : kSystemError;
    }
    unsigned char *block = static_cast<unsigned char *>(impl_->segment.data());
    if (block == nullptr) {
        impl_->segment.detach();
        lock->release();
        delete lock;
        return kSystemError;
    }
    std::memset(block, 0, layout.total);
    publish(block, capacity, layout);
    lock->release();
    impl_->block = block;
    impl_->bytes = layout.total;
    impl_->open = true;
    impl_->shared = true;
    impl_->lock = lock;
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
    if (!impl_->segment.attach()) {
        const bool missing = impl_->segment.error() == QSharedMemory::NotFound;
        return missing ? kNoSegment : kSystemError;
    }
    QSystemSemaphore *lock = new (std::nothrow)
        QSystemSemaphore(name + QStringLiteral(".lock"), 1);
    if (lock == nullptr) {
        impl_->segment.detach();
        return kNoMemory;
    }
    if (!lock->acquire()) {
        impl_->segment.detach();
        delete lock;
        return kSystemError;
    }
    unsigned char *block = static_cast<unsigned char *>(impl_->segment.data());
    const int size = impl_->segment.size();
    const std::uint64_t mapped = size > 0 ? static_cast<std::uint64_t>(size) : 0;
    const bool valid = headerUsable(block, mapped);
    const std::uint32_t total = valid ? shmHeader(block)->totalBytes : 0;
    lock->release();
    if (!valid) {
        impl_->segment.detach();
        delete lock;
        return kBadLayout;
    }
    impl_->block = block;
    impl_->bytes = total;
    impl_->open = true;
    impl_->shared = true;
    impl_->lock = lock;
    return kOk;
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
                             header->analogCapacity,
                             value.YCSIGNALID,
                             &AnalogSlot::YCSIGNALID,
                             &found);
    if (!found && slot == nullptr) {
        return kNoSlot;
    }
    // 背压：队列没有空位时，断面也不改。
    if (queueFull(queue)) {
        return kQueueFull;
    }
    if (!found) {
        slot->occupied = 1;
        slot->reserved = 0;
        slot->YCSIGNALID = value.YCSIGNALID;
        header->analogCount += 1;
    }
    slot->REALVALUE = value.REALVALUE;
    slot->STATUS = value.STATUS;
    slot->CURRENTTIMETAG = value.CURRENTTIMETAG;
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
                              header->digitalCapacity,
                              value.YXSIGNALID,
                              &DigitalSlot::YXSIGNALID,
                              &found);
    if (!found && slot == nullptr) {
        return kNoSlot;
    }
    if (queueFull(queue)) {
        return kQueueFull;
    }
    if (!found) {
        slot->occupied = 1;
        slot->reserved = 0;
        slot->YXSIGNALID = value.YXSIGNALID;
        header->digitalCount += 1;
    }
    slot->REALVALUE = value.REALVALUE;
    slot->STATUS = value.STATUS;
    slot->CURRENTTIMETAG = value.CURRENTTIMETAG;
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
                                   header->analogCapacity,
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
                                    header->digitalCapacity,
                                    yxSignalId,
                                    &DigitalSlot::YXSIGNALID,
                                    &found);
    if (!found || slot == nullptr) {
        return false;
    }
    loadDigital(slot, out);
    return true;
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

} // namespace rtdb
} // namespace arp
