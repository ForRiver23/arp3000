#ifndef ARP_RTDB_RTDB_SHM_LAYOUT_H
#define ARP_RTDB_RTDB_SHM_LAYOUT_H

// 共享段的固定布局。只在本模块内部使用：rtdb_mng.cpp 按它读写段，
// 故障注入自检也直接按它改段内的锁字和队列头，模拟持锁者崩溃。
//
// 布局版本历史：
//   1  最初的断面与四条队列，锁是 QSystemSemaphore，不在段内。
//   2  头里加了锁字 lockOwner、心跳 lockBeat，以及接管记录 takeoverCount、lastTakeoverPid。
//   3  加遥脉断面（RTPOWER）和遥控结果队列；命令记录加控制阶段字段 controlStep。
// 版本不符的段一律拒绝附着（kBadLayout）。

#include <QtCore/qatomic.h>

#include <cstdint>
#include <type_traits>

namespace arp {
namespace rtdb {
namespace shm {

const std::uint32_t kMagic = 0x52544442u;
const std::uint32_t kVersion = 3u;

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
    // 锁字：0 表示空闲，否则是持锁进程的进程号。用 CAS 抢占，跨进程有效。
    QBasicAtomicInt lockOwner;
    // 心跳计数：每次加锁和解锁都加一。等待方看它是否还在动。
    QBasicAtomicInt lockBeat;
    // 接管次数，以及最近一次被接管的持锁进程号。接管时写，用于告警。
    std::uint32_t takeoverCount;
    std::uint32_t lastTakeoverPid;
    // 版本 3：遥脉断面与遥控结果队列。
    std::uint32_t powerCapacity;
    std::uint32_t powerCount;
    std::uint32_t powerOffset;
    std::uint32_t controlResultCapacity;
    std::uint32_t controlResultOffset;
    // 遥控下行队列：scada 通过状态机的命令写进来，前置取走下发。
    std::uint32_t controlDownCapacity;
    std::uint32_t controlDownOffset;
    std::uint32_t reserved;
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

// 遥脉断面槽。字段沿用 RTPOWER 的 REALVALUE、STATUS、CURRENTTIMETAG。
struct PowerSlot {
    std::uint32_t occupied;
    std::uint32_t reserved;
    std::int64_t YMSIGNALID;
    double REALVALUE;
    std::int64_t STATUS;
    std::int64_t CURRENTTIMETAG;
};

static_assert(std::is_standard_layout<ShmHeader>::value, "ShmHeader layout");
static_assert(sizeof(ShmHeader) == 120, "ShmHeader size is part of the layout");
static_assert(sizeof(QueueHeader) % 8 == 0, "QueueHeader size");
static_assert(sizeof(AnalogSlot) % 8 == 0, "AnalogSlot size");
static_assert(sizeof(DigitalSlot) % 8 == 0, "DigitalSlot size");
static_assert(sizeof(PowerSlot) % 8 == 0, "PowerSlot size");

} // namespace shm
} // namespace rtdb
} // namespace arp

#endif
