#ifndef ARP_PROTO_DEBUG_DEBUG_FILTER_H
#define ARP_PROTO_DEBUG_DEBUG_FILTER_H

#include "arp/proto_debug/export.h"

#include "arp/proto_debug/monitor_types.h"

namespace arp {
namespace proto_debug {

// 监视过滤与直连 103 的发送间隔配置。
// 过滤项：
// 1. 监视模块
// 2. 报文类别，含直连装置的三类
// 3. 方向
// 4. 双网通道：BOUNDNET、CARD1STATUS、CARD2STATUS、BDOUBLENET，负数表示不限
// 5. 端口、节点、板卡、规约编号（负数表示不限）
// 6. 61850 五项调试开关，默认关闭
// 发送间隔不参与 accept，也不启动定时器，不生成报文。
// accept 不修改记录，记录里也没有可写的实时值。
class ARP_PROTO_DEBUG_EXPORT DebugFilter {
public:
    DebugFilter();

    bool setModuleEnabled(MonitorModule module, bool enabled);
    bool moduleEnabled(MonitorModule module) const;

    bool setCategoryEnabled(MessageCategory category, bool enabled);
    bool categoryEnabled(MessageCategory category) const;

    // directionOrAny 取 kMatchAny、kDirReceive 或 kDirSend。
    bool setDirectionFilter(int directionOrAny);
    int directionFilter() const;

    // 下面四个都取库里的原值。仅 kMatchAny（-1）表示不按该项过滤。
    bool setBoundNetFilter(qint64 boundNetOrAny);
    qint64 boundNetFilter() const;
    bool setCard1StatusFilter(qint64 statusOrAny);
    qint64 card1StatusFilter() const;
    bool setCard2StatusFilter(qint64 statusOrAny);
    qint64 card2StatusFilter() const;
    bool setDoubleNetFilter(qint64 valueOrAny);
    qint64 doubleNetFilter() const;

    // 整体替换编号约束。某字段为 kMatchAny（-1）时不按该字段过滤；小于 -1 的负端口号（如 61850 合成口）按精确值匹配。
    void setEndpointConstraint(const PortNodeRef& constraint);
    void clearEndpointConstraint();
    const PortNodeRef& endpointConstraint() const;

    bool setIec61850Enabled(Iec61850DebugItem item, bool enabled);
    bool iec61850Enabled(Iec61850DebugItem item) const;

    // 小于等于 0 时拒绝修改。单位毫秒，默认 500。
    bool setDirect103SendIntervalMs(int milliseconds);
    int direct103SendIntervalMs() const;

    bool accept(const DebugRecord& record) const;

private:
    bool m_moduleEnabled[kModuleCount];
    bool m_categoryEnabled[kCatCount];
    int m_direction;
    qint64 m_boundNet;
    qint64 m_card1Status;
    qint64 m_card2Status;
    qint64 m_bDoubleNet;
    PortNodeRef m_endpoint;
    bool m_iec61850Enabled[kIec61850DebugCount];
    int m_direct103SendIntervalMs;
};

}  // namespace proto_debug
}  // namespace arp

#endif
