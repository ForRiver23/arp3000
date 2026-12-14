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
//   15 为多进程并发读：
//      - 头按 64 字节缓存行分三段，头从 168 字节变为 256 字节：建段后只读的容量与偏移（每次访问都读）、
//        锁字与心跳（每次加锁解锁都写）、状态字段（已占用槽数、接管记录、节点角色、配置版本、现场数据心跳）。
//        锁字不再和每次都要读的偏移挤在一个缓存行里（伪共享）；状态字段改为原子整型，读者不加段锁。
//      - 配置版本加序号锁 configSeq（偶数稳定、奇数正在写），读者无锁读出一致的 generation 与 version。
//      - 三张断面槽表的槽加序号锁 seq，occupied 改为原子整型：写者仍持段锁，读者不加段锁读断面
//        （readYc、read*Batch、manualState 等），全库扫描不再挡住前置和 scada 的写入。
//        遥测、遥信槽从 48 字节变为 56 字节，遥脉槽从 40 字节变为 48 字节。
//      - 槽表的槽数取不小于点数上限两倍的 2 的幂，定位用位与代替取模。
//      - 各块（槽表、队列）的起点按 64 字节对齐。
//   16 双机与跨进程加固（段头仍为 256 字节）：
//      - 第 2 缓存行利用预留字节加 lockOwnerStartTime（64 位进程启动时间戳），防止持锁者崩溃后
//        PID 被系统复用导致永久死锁；
//      - 第 3 缓存行利用预留字节加角色租约 roleLeaseMs（单调时钟毫秒）、roleMeta（bit31 为双机冗余标志，
//        低 31 位为角色任期号）及队列溢出代次 overflowGen（队列满但断面已刷新时递增，通知 scada 对账）。
//   17 遥控命令时效保护（段头仍为 256 字节）：
//      - CommandValue 末尾增加 CURRENTTIMETAG（Unix 纪元毫秒），每条从 296 字节变为 304 字节，
//        供 scada 与主备转发链路拦截超期滞后与重放命令。
//   18 自动控制与遥设（AGVC/EMS/ARPSET）高速通道（段头从 256 字节扩为 320 字节）：
//      - 第 1 缓存行末尾复用 reservedMeta[4] 存 autoSetpointCapacity/Offset 与 virtualDownCapacity/Offset；
//      - 新增第 4 缓存行存 autoSetpointCount、autoSetpointSeq（邮箱写门铃）、signGeneration（挂牌变更门铃）与 controlBeatMs；
//      - AnalogSlot 末尾增 rawFieldValue 与 rawFieldMonoMs（56 → 72 字节），消除 SENSITY 死区回滚对闭环采样的污染；
//      - CommandValue（304 → 312 字节）与 ControlResult（128 → 136 字节）末尾增加 targetKind（0 RTCONTROL / 1 ARPSET）；
//      - 新增第 10 条 FIFO 队列 kQueueVirtualDown 与 128 字节双缓存行 AutoSetpointSlot 邮箱槽表。
//   19 控制全链路溯源（段头仍为 320 字节）：
//      - CommandValue（312 → 448 字节）末尾增加 peerEndpoint[64]（对端 IP:Port 及 OA）与 rawFrameLen/rawFrame[64]（入站原始控制帧）；
//      - ControlResult（136 → 336 字节）末尾增加 peerEndpoint[64]（目标装置/对端地址）与 txFrame[64]/rxFrame[64]（出站与回执原始帧）。
// 版本不符的段一律拒绝附着（kBadLayout）。

#include <QtCore/qatomic.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

#ifndef Q_ATOMIC_INT64_IS_SUPPORTED
#error "arp_rtdb 的共享段头要用 64 位原子整型（配置版本、现场数据心跳）"
#endif

namespace arp {
namespace rtdb {
namespace shm {

const std::uint32_t kMagic = 0x52544442u;
const std::uint32_t kVersion = 19u;
// 缓存行长度。x86-64 与常见 ARM64 都是 64 字节。
const std::uint32_t kCacheLine = 64u;
// roleMeta 高位：1 表示本实时库运行在双机冗余模式下，段头角色未定或租约过期一律按备机处理（fail-safe）。
const std::uint32_t kRoleFlagRedundant = 0x80000000u;
const std::uint32_t kRoleEpochMask = 0x7fffffffu;

struct ShmHeader {
    // 第 0、1 缓存行：建段时写定、之后只读。每次读写都要读这些偏移和容量。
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
    std::uint32_t analogOffset;
    std::uint32_t digitalOffset;
    std::uint32_t ycOffset;
    std::uint32_t yxOffset;
    std::uint32_t soeOffset;
    std::uint32_t cmdOffset;
    // 版本 3：遥脉断面与遥控结果队列。
    std::uint32_t powerCapacity;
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
    // 版本 18：自动遥调邮箱槽表与虚装置下行队列。
    std::uint32_t autoSetpointCapacity;
    std::uint32_t autoSetpointOffset;
    std::uint32_t virtualDownCapacity;
    std::uint32_t virtualDownOffset;

    // 第 2 缓存行：锁字与心跳，每次加锁、解锁都写，单独占一行。
    // 锁字：0 表示空闲，否则是持锁进程的进程号。用 CAS 抢占，跨进程有效。
    QBasicAtomicInt lockOwner;
    // 心跳计数：每次加锁和解锁都加一。等待方看它是否还在动。
    QBasicAtomicInt lockBeat;
    // 版本 16：持锁进程的 64 位系统启动时间戳（Windows CreationTime，Linux /proc/<pid>/stat 第 22 项），
    // 防止崩溃后 PID 被快速复用导致误判存活、永久死锁。
    QBasicAtomicInteger<qint64> lockOwnerStartTime;
    std::uint32_t reservedLock[12];

    // 第 3 缓存行：状态字段。写者持段锁改（心跳、节点角色是单字，无锁写），读者无锁原子读。
    // 计数与序号都用无符号 32 位原子整型：绕回合法，不触发有符号溢出未定义行为。
    // 断面已占用槽数。
    QBasicAtomicInteger<quint32> analogCount;
    QBasicAtomicInteger<quint32> digitalCount;
    QBasicAtomicInteger<quint32> powerCount;
    // 接管次数，以及最近一次被接管的持锁进程号。接管时写，用于告警。
    QBasicAtomicInteger<quint32> takeoverCount;
    std::uint32_t lastTakeoverPid;
    // 版本 9：本机节点的运行角色（NodeRole）。主备节点写，scada 每轮经 nodeRole() / effectiveNodeRole() 读：
    // 0 未定，1 主，2 备。双机模式下未定或租约过期一律按备机处理。
    QBasicAtomicInt nodeRole;
    // 版本 15：配置版本的序号锁。宿主持段锁写配置版本前加一成奇数，写完再加一成偶数；读者两次读到同一个
    // 偶数才用这两个值。写到一半崩溃留下的奇数由接管修复改回偶数。
    QBasicAtomicInteger<quint32> configSeq;
    // 版本 14：配置版本。宿主 arp_rtdbmng 定时查配置库的改库版本，与这里记的不同就写进 configVersion，
    // 并把 configGeneration 加一；各进程每轮看 configGeneration，变了再去库里查改了哪些表、重装自己用到的。
    // configGeneration 为 0 表示宿主还没读到版本（没给 --db-config，或库还连不上）。
    QBasicAtomicInteger<quint32> configGeneration;
    QBasicAtomicInteger<qint64> configVersion;
    // 版本 14：现场数据心跳（纪元毫秒）。送现场数据的进程（前置，备机上的断面同步）至少每秒写一次当前时刻；
    // 0 表示还没有谁写过。人机、历史存储看它停了多久，判断现场数据是否还在刷新（前置停了、崩了）。
    QBasicAtomicInteger<qint64> dataBeatMs;
    // 版本 16：角色租约（本机系统单调时钟毫秒，由 arp_standby 周期续写；0 表示未续约）。
    QBasicAtomicInteger<qint64> roleLeaseMs;
    // 版本 16：bit31 = kRoleFlagRedundant（是否双机冗余模式），低 31 位 = 角色任期号（单调递增）。
    QBasicAtomicInteger<quint32> roleMeta;
    // 版本 16：队列满导致未入队但断面已更新时的溢出代次，scada 发现变化后按断面补对账。
    QBasicAtomicInteger<quint32> overflowGen;

    // 第 4 缓存行（版本 18）：自动遥调邮箱已用槽数、邮箱写门铃、挂牌变更门铃与控制引擎心跳。
    QBasicAtomicInteger<quint32> autoSetpointCount;
    QBasicAtomicInteger<quint32> autoSetpointSeq;
    QBasicAtomicInteger<quint32> signGeneration;
    std::uint32_t reservedState2Pad;
    QBasicAtomicInteger<qint64> controlBeatMs;
    std::uint32_t reservedState2[10];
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

// 断面槽的头两个字与载荷（布局 15）：
//   occupied  0 空槽，1 已用。建槽时先写全主键与值，最后 release 置 1；无锁读者 acquire 读到 1 才读主键。
//             槽一旦占用就不再空出（没有删除），主键也不再变，故主键保持普通 int64_t。
//   seq       无符号序号锁。写者持段锁改已占用的槽前加一成奇数，改完 release 加一成偶数；无锁读者在前后两次
//             读到同一个偶数时才采用读出的副本，否则重读。写者崩在半路留下的奇数由接管修复改回偶数。
//   载荷字段  manual、REALVALUE（按 IEEE-754 位模式存进 64 位原子整型）、STATUS、CURRENTTIMETAG、
//             BREAKLIMIT / unacked 均用原子整型 relaxed 读写，避免 C++11 并发非原子数据竞争（UB），
//             并使序号锁的 release / acquire 栅栏在强弱序架构上都严格成立。
// 人工状态 manual：0 无，1 置数，2 封锁（ManualState）。非 0 时前置的 writeYc、writeYx、writeYm
// 照常入队但不改这个点的断面，断面只由 scada 经 setManual* 与只写断面的接口改。
struct AnalogSlot {
    QBasicAtomicInteger<quint32> occupied;
    QBasicAtomicInteger<quint32> seq;
    QBasicAtomicInteger<quint32> manual;
    // 队列溢出兜底写保护标志（原 4 字节 reserved，不改槽大小）：为 1 时阻止 scada 消费旧队列样本反向覆盖断面最新值。
    QBasicAtomicInteger<quint32> overflowPending;
    std::int64_t YCSIGNALID;
    QBasicAtomicInteger<qint64> REALVALUE;
    QBasicAtomicInteger<qint64> STATUS;
    QBasicAtomicInteger<qint64> CURRENTTIMETAG;
    // 越限状态（RTANALOG.BREAKLIMIT）。scada 判越限时写。
    QBasicAtomicInteger<qint64> BREAKLIMIT;
    // 版本 18：前置原始无死区工程值（IEEE-754 位模式）与采集单调时钟（毫秒）。
    // 仅前置现场写入更新，scada 回写断面（updateYcImage）绝不覆写。
    QBasicAtomicInteger<qint64> rawFieldValue;
    QBasicAtomicInteger<qint64> rawFieldMonoMs;
};

// 自动遥调邮箱槽（版本 18，128 字节 = 2 个独立 64B 缓存行，消除控制进程写请求与前置写回执间的伪共享）。
struct AutoSetpointSlot {
    // 缓存行 0：请求半区（控制引擎持段锁写，前置无锁序号锁读）。
    QBasicAtomicInteger<quint32> occupied;
    QBasicAtomicInteger<quint32> reqSeqLock;
    std::int64_t targetKind;
    std::int64_t targetId;
    QBasicAtomicInteger<qint64> valueBits;
    QBasicAtomicInteger<quint64> reqSeq;
    QBasicAtomicInteger<qint64> validUntilMonoMs;
    QBasicAtomicInteger<quint32> issuerEpoch;
    QBasicAtomicInteger<qint32> controlType;
    QBasicAtomicInteger<qint32> objectId;
    QBasicAtomicInteger<quint32> priorityAndFlags;

    // 缓存行 1：响应半区（前置持段锁写，控制引擎无锁序号锁读）。
    QBasicAtomicInteger<quint32> ackSeqLock;
    QBasicAtomicInteger<quint32> state;
    QBasicAtomicInteger<quint64> ackReqSeq;
    QBasicAtomicInteger<qint64> resultCode;
    QBasicAtomicInteger<qint64> lastSentValueBits;
    QBasicAtomicInteger<qint64> ackMonoMs;
    std::uint64_t reservedAck[3];
};

struct DigitalSlot {
    QBasicAtomicInteger<quint32> occupied;
    QBasicAtomicInteger<quint32> seq;
    QBasicAtomicInteger<quint32> manual;
    // 队列溢出兜底写保护标志（原 4 字节 reserved，不改槽大小）：为 1 时阻止 scada 消费旧队列样本反向覆盖断面最新值。
    QBasicAtomicInteger<quint32> overflowPending;
    std::int64_t YXSIGNALID;
    QBasicAtomicInteger<qint64> REALVALUE;
    QBasicAtomicInteger<qint64> STATUS;
    QBasicAtomicInteger<qint64> CURRENTTIMETAG;
    // 变位未确认标志。scada 变位时置 1，收到确认后清 0。进程间字段，不是数据库列。
    QBasicAtomicInteger<qint64> unacked;
};

// 遥脉断面槽。字段沿用 RTPOWER 的 REALVALUE、STATUS、CURRENTTIMETAG。
struct PowerSlot {
    QBasicAtomicInteger<quint32> occupied;
    QBasicAtomicInteger<quint32> seq;
    QBasicAtomicInteger<quint32> manual;
    std::uint32_t reserved;
    std::int64_t YMSIGNALID;
    QBasicAtomicInteger<qint64> REALVALUE;
    QBasicAtomicInteger<qint64> STATUS;
    QBasicAtomicInteger<qint64> CURRENTTIMETAG;
};

static_assert(std::is_standard_layout<ShmHeader>::value, "ShmHeader layout");
static_assert(std::is_standard_layout<AnalogSlot>::value, "AnalogSlot layout");
static_assert(std::is_standard_layout<DigitalSlot>::value, "DigitalSlot layout");
static_assert(std::is_standard_layout<PowerSlot>::value, "PowerSlot layout");
static_assert(std::is_standard_layout<AutoSetpointSlot>::value, "AutoSetpointSlot layout");
static_assert(sizeof(ShmHeader) == 320, "ShmHeader size is part of the layout");
static_assert(offsetof(ShmHeader, lockOwner) == 2 * kCacheLine, "lock words start a cache line");
static_assert(offsetof(ShmHeader, analogCount) == 3 * kCacheLine, "state words start a cache line");
static_assert(offsetof(ShmHeader, autoSetpointCount) == 4 * kCacheLine,
              "auto control state words start cache line 4");
static_assert(offsetof(ShmHeader, configVersion) % 8 == 0, "64-bit atomics are 8-byte aligned");
static_assert(offsetof(ShmHeader, lockOwnerStartTime) % 8 == 0, "lockOwnerStartTime is 8-byte aligned");
static_assert(offsetof(ShmHeader, roleLeaseMs) % 8 == 0, "roleLeaseMs is 8-byte aligned");
static_assert(offsetof(ShmHeader, controlBeatMs) % 8 == 0, "controlBeatMs is 8-byte aligned");
static_assert(sizeof(QBasicAtomicInt) == 4, "QBasicAtomicInt is one 32-bit word");
static_assert(sizeof(QBasicAtomicInteger<quint32>) == 4, "32-bit unsigned atomic is 4 bytes");
static_assert(sizeof(QBasicAtomicInteger<qint64>) == 8, "64-bit atomic is one 64-bit word");
static_assert(sizeof(QBasicAtomicInteger<quint64>) == 8, "64-bit unsigned atomic is one 64-bit word");
static_assert(sizeof(double) == sizeof(qint64), "double fits in 64-bit atomic");
static_assert(sizeof(QueueHeader) % 8 == 0, "QueueHeader size");
static_assert(sizeof(AnalogSlot) == 72, "AnalogSlot size is part of the layout");
static_assert(sizeof(DigitalSlot) == 56, "DigitalSlot size is part of the layout");
static_assert(sizeof(PowerSlot) == 48, "PowerSlot size is part of the layout");
static_assert(sizeof(AutoSetpointSlot) == 128, "AutoSetpointSlot size is 2 cache lines");
static_assert(offsetof(AutoSetpointSlot, ackSeqLock) == kCacheLine,
              "AutoSetpointSlot response half starts on cache line 1");

} // namespace shm
} // namespace rtdb
} // namespace arp

#endif
