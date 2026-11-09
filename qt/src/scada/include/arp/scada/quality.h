#ifndef ARP_SCADA_QUALITY_H
#define ARP_SCADA_QUALITY_H

#include <QtGlobal>

namespace arp {
namespace scada {
namespace quality {

// 品质打在已有列 RTDIGITAL.STATUS / RTANALOG.STATUS 上。
// 低字节对齐 IEC 60870-5-101 品质描述词，Test 留给 61850 测试位。
constexpr qint64 Overflow = 0x01;
constexpr qint64 Blocked = 0x10;
constexpr qint64 Substituted = 0x20;
constexpr qint64 NonTopical = 0x40;
constexpr qint64 Invalid = 0x80;
constexpr qint64 Test = 0x100;
constexpr qint64 Mask = Overflow | Blocked | Substituted | NonTopical | Invalid | Test;

inline qint64 merge(qint64 status, qint64 incoming)
{
    return (status & ~Mask) | (incoming & Mask);
}

inline bool blocksValue(qint64 status)
{
    return (status & (Blocked | NonTopical | Invalid)) != 0;
}

inline bool suppressesAlarm(qint64 status)
{
    return (status & (Blocked | NonTopical | Invalid | Substituted | Test | Overflow)) != 0;
}

inline bool enteredBlockedValue(qint64 before, qint64 after)
{
    return blocksValue(after) && !blocksValue(before);
}

}  // namespace quality
}  // namespace scada
}  // namespace arp

#endif
