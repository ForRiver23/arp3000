#ifndef ARP_CANVAS_EQUIP_PICKER_H
#define ARP_CANVAS_EQUIP_PICKER_H

#include <QDialog>
#include <QtGlobal>

class QLineEdit;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace arp {
namespace studio {
class StudioStore;
}
}  // namespace arp

namespace arp {
namespace canvas {

/*
 * 图元属性窗「设备」一栏的「选择…」弹出的选设备窗（模态）：厂站 → 间隔 → 一次设备，上面的搜索框
 * 按名称或设备号筛选（用户 2026-11-19「设备页只显示图元」：组态导航设备页签不再放设备树，图元关联
 * 设备改在这里选）。设备取 CFGEQUIP，按它的 BAYID 挂到 CFGBAY、再按 CFGBAY.SITEID 挂到 CFGSITE；
 * 库里没有的间隔、厂站照样列出（名称用编号）。设备类型名取 STDEQUIPTYPE，放在提示里。
 */
class EquipPickerDialog : public QDialog {
    Q_OBJECT
public:
    explicit EquipPickerDialog(const arp::studio::StudioStore *store, QWidget *parent = nullptr);

    QTreeWidget *tree() const;
    /* 选中的设备号；没有选中设备时返回 0。 */
    qint64 selectedEquip() const;
    /* 选中某台设备（打开时定位到已关联的设备，也给自检用）；没有这台设备时返回 false。 */
    bool selectEquip(qint64 equipId);

private:
    void fill(const arp::studio::StudioStore *store);
    void applyFilter();
    bool filterItem(QTreeWidgetItem *item, const QString &needle);

    QLineEdit *m_search;
    QTreeWidget *m_tree;
    QPushButton *m_ok;
};

}  // namespace canvas
}  // namespace arp

#endif
