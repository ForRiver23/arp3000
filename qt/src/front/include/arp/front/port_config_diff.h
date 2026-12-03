#ifndef ARP_FRONT_PORT_CONFIG_DIFF_H
#define ARP_FRONT_PORT_CONFIG_DIFF_H

#include <QtCore/QByteArray>
#include <QtCore/QVector>

#include "arp/front/export.h"
#include "arp/front/port_config.h"

namespace arp {
namespace front {

// 前置运行中重装配置（按端口）：库里改了配置以后，只停、重建改到的端口，没改的端口照常运行、
// 链路不断。比较按端口号（对上转发通道按 CFGHOST.ID）。

// 端口配置的指纹：一个端口用到的全部配置按固定次序写成字节，两份指纹相同就是这个端口没改。
// 以后 PortConfig 和它里面的结构加字段时这里跟着加，不然只改那一项时运行中重装认不出来。
ARP_FRONT_IO_EXPORT QByteArray portConfigFingerprint(const PortConfig& config);

// 比较用的键：对上转发通道是 hostId（CFGHOST.ID），采集端口是 PORTID。
ARP_FRONT_IO_EXPORT qint64 portKeyOf(const PortConfig& config);

// 重装计划：各项是 portKeyOf 的值，按新配置里的次序（removed 按旧配置里的次序）。
struct PortReloadPlan {
    QVector<qint64> removed;    // 新配置里没有了：停掉
    QVector<qint64> changed;    // 改了：停掉，按新配置重建
    QVector<qint64> added;      // 新加的：起来
    QVector<qint64> unchanged;  // 没改：照常运行
};

ARP_FRONT_IO_EXPORT PortReloadPlan planPortReload(const QVector<PortConfig>& running, const QVector<PortConfig>& next);

}  // namespace front
}  // namespace arp

#endif
