#ifndef ARP_DBMAINT_STYLE_H
#define ARP_DBMAINT_STYLE_H

#include <QString>

class QLabel;
class QLayout;
class QPushButton;
class QTableView;
class QWidget;

namespace arp {
namespace dbmaint {

/* 数据库维护页的版面：边距、字宽和表格列宽。颜色、字体、状态色、文字角色都用 arp_ui 的统一定义。 */
class DbMaintStyle {
public:
    static int gap();
    static int textWidth(const QString &text);
    static void polish(QLayout *layout);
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
