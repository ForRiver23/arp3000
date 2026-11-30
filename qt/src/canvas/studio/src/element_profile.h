#ifndef ARP_CANVAS_ELEMENT_PROFILE_H
#define ARP_CANVAS_ELEMENT_PROFILE_H

#include "arp/canvas/canvas_scene_data.h"

#include <QList>
#include <QString>

namespace arp {
namespace canvas {

/* 图元属性窗的页签。 */
enum class PropertyTab {
    Basic,               // 基本属性
    SymbolDecision,      // 图符决策：各状态换图符
    ColorDecision,       // 颜色决策：各状态的图形颜色、显示与否
    BackgroundDecision,  // 背景决策：各状态的底色、闪烁
    DisplayDecision,     // 显示决策：各状态显示与否（数值量）
    Chart,  // 曲线配置：曲线、统计图元件的标题、坐标轴、各条曲线（chart_config_panel.h）
    Table,  // 表格配置：信号表格的列、行数、各行关联的信号（table_config_panel.h，用户 2026-11-23）
};

/* 「基本属性」页的分组。 */
enum class PropertyGroup {
    Device,  // 设备
    Value,   // 属性（数值量的显示格式、对齐、前后缀、正负号、显示数值）
    Naming,  // 属性（名称）
    Graphic,   // 图形
    Text,      // 文字
    Stroke,    // 样式（线色、线宽、线型、填充）
    Image,     // 图片
    Jump,      // 控件（文字、动态数据连接：画面跳转或系统量）
    Link,      // 关联，标题见 linkTitle
    HideLink,  // 隐藏关联
    DualNet,   // 双网（型号、按装置或节点带出、A网和 B网信号）
    Gauge,  // 新能源动态元件的辅助遥测（充放电功率、风速）和量程（额定容量、辐照度上限）
};

/* 关联路径的写法：设备是「表.厂站.间隔.信号.字段」，数值量是「表.厂站.装置.间隔.信号.字段」
 * （两种都照 NS3000 原界面的截图）。 */
enum class LinkPath { SiteBaySignal, SiteUnitBaySignal };

/*
 * 一种图元的属性窗长什么样：标题、页签、基本属性页的分组、关联分组的标题和能链接的点表。
 * 「设备」（一次设备）和「数值量」（遥测显示）照 NS3000 原界面截图；
 * 其余种类按同一风格设计，待用户确认。
 */
struct ElementProfile {
    QString key;    // 自检、对象名用的英文键：device、analog、lamp……
    QString title;  // 窗口标题
    QList<PropertyTab> tabs;
    QList<PropertyGroup> groups;
    QString linkTitle;
    LinkPath linkPath = LinkPath::SiteBaySignal;
    QList<PointTableKind> linkKinds;
    // 「图形」组带「设置图形」「设置文字」两个按钮。
    bool graphicButtons = false;
    // 开关类：颜色由位置决定（红合绿分），颜色决策只能设显示与否。
    bool switchKind = false;
    // 变压器：另有低压侧电压等级。
    bool transformer = false;
    // 断路器：可设手车。
    bool handcart = false;
    // 变压器的绕组数（2 或 3）：「设备」组里每侧一个接线方式下拉；其余为 0。
    int windings = 0;
    // 无源一次设备：「设备」组里一行灰字说明为什么没有关联组和决策页；其余为空。
    QString passiveNote;
};

ElementProfile elementProfile(const CanvasElement &element);
QString propertyTabTitle(PropertyTab tab);
/* 自检、对象名用的页签键：basic、symbol、color、background、display、chart、table。 */
QString propertyTabKey(PropertyTab tab);

}  // namespace canvas
}  // namespace arp

#endif
