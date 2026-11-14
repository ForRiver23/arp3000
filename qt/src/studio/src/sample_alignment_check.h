#ifndef ARP_STUDIO_SAMPLE_ALIGNMENT_CHECK_H
#define ARP_STUDIO_SAMPLE_ALIGNMENT_CHECK_H

#include <QString>

namespace arp {
namespace studio {

class StudioStore;

/*
 * 核对组态工具的示例数据与图形组态的合成主接线图是同一套点：
 * 主接线图样例的每个点（遥测、遥信、遥控、遥脉、遥设）在缓存里都有，编号、厂站、间隔、设备、
 * 装置、点号一致，行数相同；画面上每个关联都能查到厂站名、间隔名、设备和装置。
 * 不一致时返回 false，failure 里写第一处不同。
 */
bool checkSampleAlignment(const StudioStore &store, QString *failure);

}  // namespace studio
}  // namespace arp

#endif  // ARP_STUDIO_SAMPLE_ALIGNMENT_CHECK_H
