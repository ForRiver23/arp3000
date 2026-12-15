#ifndef ARP_UI_ICONS_H
#define ARP_UI_ICONS_H

#include "arp/ui/export.h"

#include <QIcon>
#include <QList>
#include <QPalette>
#include <QString>

class QAction;

namespace arp {
namespace ui {

/* 界面图标。图片是 src/ui/icons/<边长>/<名字>.png，每种图标各边长一张（见 Icons::sides()），
 * 按纸面配色画好；禁用态由 Qt 按样式自动变灰（见 README「图标」）。 */
enum class IconKind {
    New,
    Open,
    Save,
    Undo,
    Redo,
    Cut,
    Copy,
    Paste,
    Delete,
    Check,
    AlignLeft,
    AlignRight,
    AlignTop,
    AlignBottom,
    AlignHorizontalCenter,
    AlignVerticalCenter,
    DistributeHorizontal,
    DistributeVertical,
    Rotate,
    FlipHorizontal,
    FlipVertical,
    ZoomIn,
    ZoomOut,
    ZoomFit,
    ZoomActual,
    Grid,
    Snap,
    Ruler,
    Preview,
    AddRow,
    CopyRow,
    RemoveRow,
    RecordDetail,
    Export,
    Import,
    Reload,
    AcknowledgeAll,
    Pause,
    Print,
    History,
    Settings,
    Hide,
    Sort,
    Table,
    Diagram,
    Alarm,
    Monitor,
    Studio,
    Apps,
    User,
    Power,
    // 任务栏的静音开关；导航树的分组节点（文件夹）和页节点（文档）。
    Mute,
    Folder,
    Document,
    // 画面编辑的绘图工具（基本图形）。
    ShapeLine,
    ShapePolyline,
    ShapeRect,
    ShapeRoundRect,
    ShapeEllipse,
    ShapeArc,
    ShapePolygon,
    ShapeText,
    ShapeImage,
    ShapeButton,
    ShapeValue,
    // 画面编辑格式工具栏的粗体、斜体、下划线。
    TextBold,
    TextItalic,
    TextUnderline,
};

/* 产品程序的启动图标：可执行文件（Windows 资源 IDI_ICON1）、窗口和任务栏都用它。
 * 图片是 src/ui/icons/apps/<边长>/<名字>.png（见 Icons::appSides()）；icons/apps/<名字>.ico 由
 * arp_ui_icon_check --export-ico 从这些 PNG 生成。 */
enum class AppIcon {
    // 界面与配置程序：珠光白双层高光圆角瓷片底座 + 简洁高辨识度几何色块。
    Client,
    Studio,
    Launcher,
    DbConfig,
    Maint,
    FepView,
    // 后台程序：深石墨色色块，图形各一种颜色。
    RealtimeDb,
    Front,
    Scada,
    Calc,
    History,
    Standby,
    Sound,
    Archive,
};

class ARP_UI_EXPORT Icons {
public:
    /* 按程序当前的调色板取图：纸面上是原图；深色底上把单色墨线染成 Palette::iconInkFor 的亮色。 */
    static QIcon icon(IconKind kind);
    /* 同上，按给定调色板的明暗取图（深色底的局部窗口、自检用）。 */
    static QIcon icon(IconKind kind, const QPalette &palette);
    static QList<IconKind> all();
    static QIcon appIcon(AppIcon kind);
    static QList<AppIcon> allApps();
    /* 提供图片的边长（像素），从小到大。 */
    static QList<int> sides();
    static QList<int> appSides();
    /* 图片文件名（不带目录和扩展名）。 */
    static QString fileName(IconKind kind);
    static QString fileName(AppIcon kind);
    /* 某个边长那张图片的资源路径（:/arp/ui/icons/...），可直接给 QImage、QPixmap 读。 */
    static QString resource(IconKind kind, int side);
    static QString resource(AppIcon kind, int side);

    /* 工具条按钮只显示图标，鼠标悬停显示文字：给动作配图标，并把悬停提示设成
     * 「文字（去掉助记符和省略号）+ 快捷键」。动作已有自定的提示时保留提示，只补快捷键。
     * 文字会在运行中变的动作（如撤销、重做）只配图标，提示交给 Qt 跟随文字。 */
    static void attach(QAction *action, IconKind kind);
    static QString plainText(const QString &actionText);
};

} // namespace ui
} // namespace arp

#endif
