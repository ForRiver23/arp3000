#ifndef ARP_CANVAS_GRAPHICS_SECTION_H
#define ARP_CANVAS_GRAPHICS_SECTION_H

#include "arp/studio/navigator_section.h"

namespace arp {
namespace canvas {

/*
 * 配置导航的「图形组态」分区，四个页签和参考图一致：
 *   图形：画面树，按厂站分组（PICFILEINFO、SCENEFILEINFO），右键新建、导入、导出接线图，重命名、删除、复制画面；
 *   信号：厂站 → 间隔 → 装置 → 遥测、遥信、遥控、遥调、遥脉、遥设，信号可以拖到画布上；
 *   设备：图元库，按符号组分类（SYMBOLGRPINFO、SYMBOLFILEINFO，库里没有时用内置目录）；
 *         图元关联一次设备（CFGEQUIP）在属性窗「设备」一栏选（equip_picker.h）；
 *   模板：自己用基本图形组合的模板图元（template_palette.h）。
 */
class GraphicsSection : public arp::studio::NavigatorSection {
public:
    QString title() const override;
    QWidget *createWidget(arp::studio::StudioContext *context, QWidget *parent) override;
    QString selectedPageKey(QWidget *widget) const override;
};

}  // namespace canvas
}  // namespace arp

#endif
