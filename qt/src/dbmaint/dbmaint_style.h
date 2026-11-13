#ifndef ARP_DBMAINT_STYLE_H
#define ARP_DBMAINT_STYLE_H

#include <QString>

class QLayout;
class QTableView;

namespace arp {
namespace dbmaint {

/* 数据库维护页的版面：边距、字宽和表格列宽。颜色、字体、状态色、文字角色都用 arp_ui 的统一定义。 */
class DbMaintStyle {
public:
    static int gap();
    static int textWidth(const QString &text);
    static void polish(QLayout *layout);
    static void prepareView(QTableView *view);
};

} // namespace dbmaint
} // namespace arp

#endif
