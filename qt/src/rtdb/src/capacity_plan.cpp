#include "arp/rtdb/capacity_plan.h"

#include <algorithm>
#include <limits>
#include <sstream>

namespace arp {
namespace rtdb {

namespace {

// 点数的 1.5 倍（向上取整），不低于下限，不超过 int。
int limitFor(std::int64_t count, int minimum)
{
    const std::int64_t intMax = std::numeric_limits<int>::max();
    const std::int64_t points = std::max<std::int64_t>(count, 0);
    // 先比较再乘，免得溢出：点数超过 int 的三分之二时上限一定封顶。
    if (points > intMax / 3 * 2) {
        return std::numeric_limits<int>::max();
    }
    const std::int64_t withHeadroom = points + (points + 1) / 2;
    return static_cast<int>(std::max<std::int64_t>(withHeadroom, minimum));
}

} // namespace

Capacity pointLimitsFor(const PointCounts &counts)
{
    Capacity capacity;
    capacity.analogPoints = limitFor(counts.analog, kMinAnalogPoints);
    capacity.digitalPoints = limitFor(counts.digital, kMinDigitalPoints);
    capacity.powerPoints = limitFor(counts.power, kMinPowerPoints);
    capacity.autoSetpointSlots = limitFor(counts.autoSetpoints, kMinAutoSetpointSlots);
    return capacity;
}

Capacity defaultPointLimits()
{
    Capacity capacity;
    capacity.analogPoints = kDefaultAnalogPoints;
    capacity.digitalPoints = kDefaultDigitalPoints;
    capacity.powerPoints = kDefaultPowerPoints;
    capacity.autoSetpointSlots = kDefaultAutoSetpointSlots;
    return capacity;
}

void setQueueDepths(Capacity *capacity)
{
    if (capacity == nullptr) {
        return;
    }
    // 遥测、遥信、遥脉队列各装得下全部点（一次总召）；SOE 与变位确认按遥信点数：
    // 事故时成片变位、全部确认时每个遥信最多一条。
    capacity->ycQueue = std::max(capacity->analogPoints, kMinQueueDepth);
    capacity->yxQueue = std::max(capacity->digitalPoints, kMinQueueDepth);
    capacity->soeQueue = std::max(capacity->digitalPoints, kMinQueueDepth);
    capacity->ackQueue = std::max(capacity->digitalPoints, kMinQueueDepth);
    capacity->ymQueue = std::max(capacity->powerPoints, kMinQueueDepth);
    capacity->commandQueue = kCommandQueueDepth;
    capacity->controlResultQueue = kControlResultQueueDepth;
    capacity->controlDownQueue = kControlDownQueueDepth;
    capacity->virtualDownQueue = kVirtualDownQueueDepth;
    capacity->manualQueue = kManualQueueDepth;
}

std::string capacityText(const Capacity &capacity)
{
    std::ostringstream out;
    out << "analog=" << capacity.analogPoints << " digital=" << capacity.digitalPoints
        << " power=" << capacity.powerPoints << " yc-queue=" << capacity.ycQueue
        << " yx-queue=" << capacity.yxQueue << " soe-queue=" << capacity.soeQueue
        << " ack-queue=" << capacity.ackQueue << " ym-queue=" << capacity.ymQueue
        << " command-queue=" << capacity.commandQueue
        << " control-result-queue=" << capacity.controlResultQueue
        << " control-down-queue=" << capacity.controlDownQueue
        << " manual-queue=" << capacity.manualQueue
        << " auto-setpoint-slots=" << capacity.autoSetpointSlots
        << " virtual-down-queue=" << capacity.virtualDownQueue;
    return out.str();
}

} // namespace rtdb
} // namespace arp
