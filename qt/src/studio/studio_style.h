#ifndef ARP_STUDIO_STYLE_H
#define ARP_STUDIO_STYLE_H

#include <QColor>
#include <QString>

class QApplication;
class QLayout;
class QTableView;
class QWidget;
namespace arp {
namespace studio {


enum class StudioTone {
    None = 0,
    Normal = 1,
    Alarm = 2,
    Maintenance = 3
};

/* 组态工具的外观转接 arp_ui（零 QSS，docs/ui/studio-frame.md 第 2 节）：
 * Fusion、共享深色 QPalette、统一字体字号和间距，状态色取 arp::ui::StatusColors。
 * 在 QApplication 上调用一次 apply()。页面对每个 QLayout 调 polish()，对每个 QTableView 调 prepareView()，
 * 状态着色用 applyTone()。不对页面调用 setStyleSheet，不给文字控件设固定宽度。
 * 「正常」不着色：background(Normal) 与 foreground(Normal) 返回无效色，单元格和标签保持调色板原色。
 */
class StudioStyle {
public:
    static int pointSize();
    static QString fontFamily();
    static int gap();
    static int fieldWidth();
    static int textWidth(const QString& text);

    static QColor background(StudioTone tone);
    static QColor foreground(StudioTone tone);
    static QString toneKey(StudioTone tone);

    static bool fusionApplied();
    static void apply(QApplication* app);
    static void polish(QLayout* layout);
    static void prepareView(QTableView* view);
    static void applyTone(QWidget* widget, StudioTone tone);
};


}  // namespace studio
}  // namespace arp

#endif
