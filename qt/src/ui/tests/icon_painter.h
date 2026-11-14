#ifndef ARP_UI_ICON_PAINTER_H
#define ARP_UI_ICON_PAINTER_H

#include "arp/ui/icons.h"

#include <QColor>
#include <QImage>
#include <QString>

namespace arp {
namespace ui {

/*
 * 界面图标的原稿（qt/src/ui/README.md「图标」）：24 格网格上的单色线框，圆头圆角，线条色 kIconInk，
 * 线宽在 24 像素时 1.5 像素，小图不细于 1.25 像素。颜色不表示别的意思：图标全是一种墨色，状态
 * （告警、运行、通讯中断）由状态色的控件表示，不画在图标里。
 * 「arp_ui_icon_check --generate-png <icons 目录>」按它重画全部界面图标的 PNG，换图标改这里再生成。
 */
const QColor kIconInk(48, 48, 48);

/* 画一种界面图标，side 是边长（像素）。 */
QImage paintInterfaceIcon(IconKind kind, int side);

/* 按 Icons::sides() 把全部界面图标写到 <iconsDir>/<边长>/<名字>.png。 */
bool generateInterfaceIcons(const QString &iconsDir, QString *error);

}  // namespace ui
}  // namespace arp

#endif
