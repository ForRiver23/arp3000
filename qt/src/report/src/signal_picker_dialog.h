#ifndef ARP_REPORT_SIGNAL_PICKER_DIALOG_H
#define ARP_REPORT_SIGNAL_PICKER_DIALOG_H

#include "arp/report/report_schema.h"

#include <QDialog>
#include <QList>

class QButtonGroup;
class QComboBox;
class QLineEdit;
class QListWidget;
class QSpinBox;
class QTreeWidget;
class QTreeWidgetItem;

namespace arp {
namespace report {

/*
 * 选信号窗（docs/ui/rpt-window.md 第 3 节）：左边按 厂站 → 间隔 → 设备 → 点 的树从历史登记里勾选，
 * 上面按名称筛选、按遥测或遥脉、分钟级或秒级过滤；右边是已选的点，按铺的顺序排，可上移、下移。
 * 下面选取值类型和小数位，对这一批生效。报表页内部用。
 */
class SignalPickerDialog : public QDialog {
    Q_OBJECT

public:
    SignalPickerDialog(const QList<HTDAYSTORE> &registrations, QWidget *parent = nullptr);

    /* 已选的登记，按右边列表的顺序。 */
    QList<HTDAYSTORE> selected() const;
    int valueType() const;
    int decimals() const;

    /* 自检用：按登记编号勾选（加到已选列表末尾）、按名称筛选、调整顺序。 */
    void check(qint64 registrationId, bool on);
    void setFilterText(const QString &text);
    void moveSelected(int row, int delta);
    /* 树里看得见的点数。 */
    int visiblePoints() const;

private:
    void buildTree();
    void applyFilter();
    void onItemChanged(QTreeWidgetItem *item);
    void refreshChosen();
    int indexOf(qint64 registrationId) const;

    QList<HTDAYSTORE> m_registrations;
    QList<int> m_chosen;  // m_registrations 的下标，按铺的顺序
    QLineEdit *m_filter;
    QButtonGroup *m_kind;
    QButtonGroup *m_mode;
    QTreeWidget *m_tree;
    QListWidget *m_list;
    QComboBox *m_valueType;
    QSpinBox *m_decimals;
    bool m_updating;
};

} // namespace report
} // namespace arp

#endif
