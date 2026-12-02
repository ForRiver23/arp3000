#ifndef ARP_RTDB_CAPACITY_PLAN_H
#define ARP_RTDB_CAPACITY_PLAN_H

#include "arp/rtdb/rtdb_mng.h"

#include <cstdint>
#include <string>

namespace arp {
namespace rtdb {

// 实时库容量怎么定（arp_rtdbmng 建段时用）。
//
// 段是定长的，建好后不能扩：点数上限到了，新点写不进（kNoSlot）；队列满了，这一笔整笔拒绝
// （kQueueFull）。所以容量按配置库的点数定，并留出余量给运行中在线新增的点：
//   点数上限 = 配置库 RTANALOG、RTDIGITAL、RTPOWER 的行数的 1.5 倍（向上取整），
//              不低于 kMinAnalogPoints 等下限；
//   连不上配置库时用 defaultPointLimits()，够一般厂站用；
//   与点数有关的队列（遥测、遥信、SOE、变位确认、遥脉）各能装下全部点：通道重连后的总召、
//   事故时成片变位，scada 一时取不过来也不丢；命令类队列与点数无关，用固定深度。
// 命令行显式给的项由调用方最后覆盖，这里不管。

// 配置库里的点数。
struct PointCounts {
    std::int64_t analog;         // RTANALOG 行数
    std::int64_t digital;        // RTDIGITAL 行数
    std::int64_t power;          // RTPOWER 行数
    std::int64_t autoSetpoints;  // RTCONTROL(设点类) + ARPSET 行数

    PointCounts()
        : analog(0)
        , digital(0)
        , power(0)
        , autoSetpoints(0)
    {
    }
};

// 点数上限的下限，也是 arp_rtdbmng 原来的缺省值：配置库只有几个点时也留出这么多槽。
const int kMinAnalogPoints = 1024;
const int kMinDigitalPoints = 1024;
const int kMinPowerPoints = 256;
const int kMinAutoSetpointSlots = 256;

// 连不上配置库时的点数上限。连同跟着定的队列，共享段约 13~15 MB。
const int kDefaultAnalogPoints = 20000;
const int kDefaultDigitalPoints = 40000;
const int kDefaultPowerPoints = 5000;
const int kDefaultAutoSetpointSlots = 1024;

// 队列深度的下限（与点数有关的队列），以及命令类队列的固定深度。
const int kMinQueueDepth = 256;
const int kCommandQueueDepth = 256;
const int kControlResultQueueDepth = 256;
const int kControlDownQueueDepth = 256;
const int kVirtualDownQueueDepth = 256;
const int kManualQueueDepth = 64;

// 按配置库点数定点数上限（analogPoints、digitalPoints、powerPoints），其余项为 0。
// 负数按 0 算；超过 int 的按 int 最大值算（建段时会因为太大而失败，并报出来）。
ARP_RTDB_EXPORT Capacity pointLimitsFor(const PointCounts &counts);

// 连不上配置库时的点数上限，其余项为 0。
ARP_RTDB_EXPORT Capacity defaultPointLimits();

// 按 capacity 里的点数上限填全部队列深度（覆盖原值）。
ARP_RTDB_EXPORT void setQueueDepths(Capacity *capacity);

// 一行文字，启动输出用：analog=… digital=… power=… yc-queue=… 等，名字与 arp_rtdbmng 的选项一致。
ARP_RTDB_EXPORT std::string capacityText(const Capacity &capacity);

} // namespace rtdb
} // namespace arp

#endif
