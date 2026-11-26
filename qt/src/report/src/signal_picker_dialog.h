#ifndef ARP_REPORT_SIGNAL_PICKER_DIALOG_H
#define ARP_REPORT_SIGNAL_PICKER_DIALOG_H

#include "arp/report/report_constants.h"
#include "arp/report/report_schema.h"

#include <QDialog>
#include <QList>
#include <QtGlobal>

class QButtonGroup;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QSpinBox;
class QTreeWidget;
class QTreeWidgetItem;
class QWidget;

namespace arp {
namespace report {

/*
 * 选信号窗（docs/ui/rpt-window.md 第 3 节 + NS3000-S 47 种统计码）：
 * 左边按 厂站 → 间隔 → 设备 → 点 的树从历史登记里勾选，支持按名称、遥测/遥脉、分钟/秒级过滤；
 * 右边是已选的点，按铺的顺序排，可上移、下移；
 * 下面按报表周期与信号类型联动列出 NS3000-S 统计码、起始偏移、合格率上下限（仅合格率/越限率启用）与小数位。
 */
class SignalPickerDialog : public QDialog {
    Q_OBJECT

public:
    explicit SignalPickerDialog(const QList<HTDAYSTORE> &registrations, QWidget *parent = nullptr,
                                int reportType = kReportTypeDaily);

    /* 已选的登记，按右边列表的顺序。 */
    QList<HTDAYSTORE> selected() const;
    int statType() const;
    int valueType() const;
    qint64 startOffset() const;
    int decimals() const;
    bool hasLimits() const;
    double upLimit() const;
    double lowLimit() const;

    /* 自检用：按登记编号勾选（加到已选列表末尾）、按名称筛选、调整顺序。 */
    void check(qint64 registrationId, bool on);
    void setFilterText(const QString &text);
    void moveSelected(int row, int delta);
    /* 树里看得见的点数。 */
    int visiblePoints() const;

private:
    void buildTree();
    void applyFilter();
    void refreshStatTypes();
    void refreshStatOptions();
    void onItemChanged(QTreeWidgetItem *item);
    void refreshChosen();
    int indexOf(qint64 registrationId) const;

    QList<HTDAYSTORE> m_registrations;
    int m_reportType;
    QList<int> m_chosen;
    QLineEdit *m_filter;
    QButtonGroup *m_kind;
    QButtonGroup *m_mode;
    QTreeWidget *m_tree;
    QListWidget *m_list;
    QComboBox *m_valueType;
    QLabel *m_offsetLabel;
    QSpinBox *m_startOffset;
    QSpinBox *m_decimals;
    QWidget *m_limitRow;
    QDoubleSpinBox *m_lowLimit;
    QDoubleSpinBox *m_upLimit;
    bool m_updating;
};

} // namespace report
} // namespace arp

#endif
