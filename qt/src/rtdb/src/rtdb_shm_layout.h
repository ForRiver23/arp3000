#ifndef ARP_RTDB_RTDB_SHM_LAYOUT_H
#define ARP_RTDB_RTDB_SHM_LAYOUT_H

// 共享段的固定布局。只在本模块内部使用：rtdb_mng.cpp 按它读写段，
// 故障注入自检也直接按它改段内的锁字和队列头，模拟持锁者崩溃。
//
// 布局版本历史：
//   1  最初的断面与四条队列，锁是 QSystemSemaphore，不在段内。
//   2  头里加了锁字 lockOwner、心跳 lockBeat，以及接管记录 takeoverCount、lastTakeoverPid。
//   3  加遥脉断面（RTPOWER）和遥控结果队列；命令记录加控制阶段字段 controlStep；
//      加遥控下行队列。
//   4  遥测断面加越限状态 BREAKLIMIT；遥信断面加变位未确认标志 unacked；加确认队列。
//   5  队列头加累计入队数 pushed，供只读游标（按读者位置读，不消费）使用。
//   6  断面槽表的实际槽数改为点数上限（容量头）的两倍，点数上限另按已占用槽数检查。
//   7  加遥脉队列（ymCapacity、ymOffset），头从 128 字节变为 136 字节。
//   8  加人工操作队列（manualCapacity、manualOffset），头从 136 字节变为 144 字节；
//      三张断面槽表的 reserved 改为人工状态 manual（0 无、1 置数、2 封锁）。
//   9  头的 reserved 改为节点角色 nodeRole（主备节点写，scada 读），大小不变。
//   10～12 见 README「共享段布局」。
//   13 遥控命令记录末尾加来源 source、来源端口 sourcePort、调度通道 sourceChannel、来源名称 sourceName，
//      每条从 208 字节变为 296 字节。
//   14 头末尾加配置版本 configGeneration、configVersion 与现场数据心跳 dataBeatMs，头从 144 字节变为 168 字节。
// 版本不符的段一律拒绝附着（kBadLayout）。

#include <QtCore/qatomic.h>

#include <cstdint>
#include <type_traits>

namespace arp {
namespace rtdb {
namespace shm {

const std::uint32_t kMagic = 0x52544442u;
const std::uint32_t kVersion = 14u;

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
    // 版本 4：确认队列。人机写入变位确认，scada 消费。
    std::uint32_t ackCapacity;
    std::uint32_t ackOffset;
    // 版本 7：遥脉队列。前置写累计量（RTPOWER）时连同断面一起压入，scada 消费。
    std::uint32_t ymCapacity;
    std::uint32_t ymOffset;
    // 版本 8：人工操作队列。人机写入置数、取消置数、封锁、解除封锁，scada 消费。
    std::uint32_t manualCapacity;
    std::uint32_t manualOffset;
    // 版本 9：本机节点的运行角色（NodeRole）。主备节点写，scada 每轮读：0 未定（没有主备节点，单机照常工作），
    // 1 主，2 备。对齐的 32 位读写，读的一方不抢锁也只会看到新值或旧值。
    std::uint32_t nodeRole;
    // 版本 14：配置版本。宿主 arp_rtdbmng 定时查配置库的改库版本，与这里记的不同就写进 configVersion，
    // 并把 configGeneration 加一；各进程每轮看 configGeneration，变了再去库里查改了哪些表、重装自己用到的。
    // configGeneration 为 0 表示宿主还没读到版本（没给 --db-config，或库还连不上）。
    std::uint32_t configGeneration;
    std::uint32_t reserved14;
    std::int64_t configVersion;
    // 版本 14：现场数据心跳（纪元毫秒）。送现场数据的进程（前置，备机上的断面同步）至少每秒写一次当前时刻；
    // 0 表示还没有谁写过。人机、历史存储看它停了多久，判断现场数据是否还在刷新（前置停了、崩了）。
    std::int64_t dataBeatMs;
};

// 队列头。pushed 是累计入队条数，只增不减：第 p 条记录（从 0 计）存在 p % capacity 槽里。
// 只读游标用它判断自己是否落后到被覆盖；出队（head、count）不影响它。
struct QueueHeader {
    std::uint32_t capacity;
    std::uint32_t head;
    std::uint32_t tail;
    std::uint32_t count;
    std::uint64_t pushed;
};

struct AnalogSlot {
    std::uint32_t occupied;
    // 人工状态（ManualState）：0 无，1 置数，2 封锁。非 0 时前置的 writeYc、writeYx、writeYm
    // 照常入队但不改这个点的断面，断面只由 scada 经 setManual* 与只写断面的接口改。
    std::uint32_t manual;
    std::int64_t YCSIGNALID;
    double REALVALUE;
    std::int64_t STATUS;
    std::int64_t CURRENTTIMETAG;
    // 越限状态（RTANALOG.BREAKLIMIT）。scada 判越限时写。
    std::int64_t BREAKLIMIT;
};

struct DigitalSlot {
    std::uint32_t occupied;
    // 人工状态（ManualState）：0 无，1 置数，2 封锁。非 0 时前置的 writeYc、writeYx、writeYm
    // 照常入队但不改这个点的断面，断面只由 scada 经 setManual* 与只写断面的接口改。
    std::uint32_t manual;
    std::int64_t YXSIGNALID;
    double REALVALUE;
    std::int64_t STATUS;
    std::int64_t CURRENTTIMETAG;
    // 变位未确认标志。scada 变位时置 1，收到确认后清 0。进程间字段，不是数据库列。
    std::int64_t unacked;
};

// 遥脉断面槽。字段沿用 RTPOWER 的 REALVALUE、STATUS、CURRENTTIMETAG。
struct PowerSlot {
    std::uint32_t occupied;
    // 人工状态（ManualState）：0 无，1 置数，2 封锁。非 0 时前置的 writeYc、writeYx、writeYm
    // 照常入队但不改这个点的断面，断面只由 scada 经 setManual* 与只写断面的接口改。
    std::uint32_t manual;
    std::int64_t YMSIGNALID;
    double REALVALUE;
    std::int64_t STATUS;
    std::int64_t CURRENTTIMETAG;
};

static_assert(std::is_standard_layout<ShmHeader>::value, "ShmHeader layout");
static_assert(sizeof(ShmHeader) == 168, "ShmHeader size is part of the layout");
static_assert(sizeof(QueueHeader) % 8 == 0, "QueueHeader size");
static_assert(sizeof(AnalogSlot) % 8 == 0, "AnalogSlot size");
static_assert(sizeof(DigitalSlot) % 8 == 0, "DigitalSlot size");
static_assert(sizeof(PowerSlot) % 8 == 0, "PowerSlot size");

} // namespace shm
} // namespace rtdb
} // namespace arp

#endif
