#ifndef ARP_DBMAINT_STYLE_H
#define ARP_DBMAINT_STYLE_H

#include <QString>

class QLabel;
class QLayout;
class QPushButton;
class QTableView;
class QVBoxLayout;
class QWidget;

namespace arp {
namespace dbmaint {

/*
 * 数据库维护页的版面：边距、字宽和表格列宽。颜色、字体、状态色、文字角色都用 arp_ui 的统一定义。
 * 一页从上到下是标题、说明、表单、按钮、表格、结果（用户 2026-11-26 截图「优化界面设计」）：
 * 表单放在限宽的一栏里，大屏上输入框不拉满整页；说明、结果按页宽换行，表格占满页宽。间距同系统维护的
 * 连接配置页。
 */
class DbMaintStyle {
public:
    static int gap();
    static int textWidth(const QString &text);
    /* 页的外层布局：四周留三个间距，各块之间两个间距。 */
    static QVBoxLayout *page(QWidget *page);
    /* 里层的行和表单：不留边距（不再层层缩进），行内隔两个间距；表单的标签左对齐，和输入框隔三个
     * 间距，行距两个间距，只有 Expanding 的输入框（单行输入框）拉宽。 */
    static void polish(QLayout *layout);
    /* 说明和表单那一栏的宽度上限：约 40 个汉字宽（同系统维护的连接配置页）。 */
    static int columnWidth();
    /* 把表单或一行控件放进限宽的一栏（不给对齐，靠左，按栏宽上限和页宽取小的）。栏里不放自动换行的
     * 文字：布局按整页宽替它算换行后的高，栏比页窄时会少算几行，文字被挤掉。 */
    static QWidget *column(QLayout *layout, QWidget *parent);
    static void prepareView(QTableView *view);

    /* 页上常用的几种控件：标题、说明、结果、按钮（primary 为主操作）。 */
    static QLabel *title(const QString &text, QWidget *parent);
    static QLabel *hint(const QString &text, QWidget *parent);
    static QLabel *result(QWidget *parent);
    static QPushButton *button(const QString &text, bool primary, QWidget *parent);
    /* 结果文字按成败着色（正常色、告警色）。 */
    static void showResult(QLabel *label, bool ok, const QString &text);
};

} // namespace dbmaint
} // namespace arp

#endif
