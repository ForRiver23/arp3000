#ifndef ARP_CLIENT_SLD_SIGNS_H
#define ARP_CLIENT_SLD_SIGNS_H

#include "arp/canvas/element_info.h"

#include <QHash>
#include <QList>
#include <QtGlobal>

namespace arp {
struct HISSIGNDATA;
namespace wf {
class WfConfig;
}

namespace client {

/* 五防挂牌快照里的在挂牌（HISSIGNDATA 与模板 CFGSIGNMODEL）按设备排好，给主接线图的角标和信息卡
 * （SldView::setEquipSigns，docs/ui/sld-runtime.md 第 8.3 节）。模板已删的牌按从严口径算闭锁类。 */
QHash<qint64, QList<arp::canvas::ElementSignInfo> > signInfoByEquip(const wf::WfConfig &config);
QHash<qint64, QList<arp::canvas::ElementSignInfo> > signInfoByEquip(
    const wf::WfConfig &config, const QList<arp::HISSIGNDATA> &signs);

}  // namespace client
}  // namespace arp

#endif
