#ifndef ARP_UI_APP_ICON_PAINTER_H
#define ARP_UI_APP_ICON_PAINTER_H

#include "arp/ui/icons.h"

#include <QImage>
#include <QString>

namespace arp {
namespace ui {

/*
 * 启动图标（程序文件、任务栏、窗口标题栏上的图标）的原稿，qt/src/ui/README.md「启动图标」：
 * 48 格网格，圆角色块（四周各留 3 格，圆角 10 格，上浅下深的渐变，深一档的细边）上一个图形。
 * 有界面的程序用各自的亮色色块、白色图形；后台程序用同一种深石墨色色块，图形各用一种颜色，
 * 在任务管理器、文件夹里一眼分得出是界面程序还是后台程序、是哪一个。
 * 不画字：字库各机器不同，画出来的像素对不上。
 * 「arp_ui_icon_check --generate-app-png <icons/apps 目录>」按它重画全部启动图标的 PNG，
 * 再用 --export-ico 生成 .ico。
 */

/* 是否为独立美术设计稿产出的界面产品启动图标（PNG 资产即权威原稿，不由代码重画覆盖）。 */
bool isDesignedAppIcon(AppIcon kind);

/* 画一种启动图标，side 是边长（像素）。 */
QImage paintAppIcon(AppIcon kind, int side);

/* 按 Icons::appSides() 把代码绘制类的启动图标写到 <appsDir>/<边长>/<名字>.png（跳过独立设计图标）。 */
bool generateAppIcons(const QString &appsDir, QString *error);

}  // namespace ui
}  // namespace arp

#endif
