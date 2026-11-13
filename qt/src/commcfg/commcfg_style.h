#ifndef ARP_COMMCFG_STYLE_H
#define ARP_COMMCFG_STYLE_H

class QGroupBox;
class QLayout;
class QTableView;

namespace arp {
namespace commcfg {

/* 通讯组态页的紧凑版面。颜色、字体、状态色都用 arp_ui 的统一定义（Palette、StatusColors、TextRoles），
 * 这里只管边距和表格列宽。 */
class CommCfgStyle
{
public:
    static void polish(QLayout *layout);
    static void tightenGroup(QGroupBox *box);
    static void prepareDataGrid(QTableView *view);
};

} // namespace commcfg
} // namespace arp

#endif // ARP_COMMCFG_STYLE_H
