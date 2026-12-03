#ifndef ARP_REPORT_SIGNAL_PICKER_DIALOG_H
#define ARP_REPORT_SIGNAL_PICKER_DIALOG_H

#include "arp/report/export.h"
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
class QPushButton;
class QSpinBox;
class QTreeWidget;
class QTreeWidgetItem;
class QWidget;

namespace arp {
namespace report {

/*
 * 选信号窗（docs/ui/rpt-window.md 第 4 节 + NS3000-S 47 种统计码），同原报表工具的信号关联：
 * 按 厂站 → 间隔 → 设备 → 点 的树从历史登记里选一个信号，支持按名称、遥测/遥脉、分钟/秒级过滤；
 * 选区不止一列（行）时，从它起按所在设备的信号表（树里同设备、同类、同存储周期的点的次序）
 * 往后依次取（signalsFrom）。
 * 下面按报表周期与信号类型联动列出 NS3000-S 统计码、起始偏移、合格率上下限（仅合格率/越限率启用）与小数位。
 */
class ARP_REPORT_EXPORT SignalPickerDialog : public QDialog {
    Q_OBJECT

public:
    explicit SignalPickerDialog(const QList<HTDAYSTORE> &registrations, QWidget *parent = nullptr,
                                int reportType = kReportTypeDaily);

    bool hasSignal() const;
    /* 选的信号。 */
    HTDAYSTORE signal() const;
    /*
     * 从选的信号起，按它所在设备的信号表往后取 count 个（同遥测/遥脉、同存储周期，按树里的次序），
     * 不够时取到末尾；available 写从它起一共有几个。
     */
    QList<HTDAYSTORE> signalsFrom(int count, int *available) const;
    int statType() const;
    int valueType() const;
    qint64 startOffset() const;
    int decimals() const;
    bool hasLimits() const;
    double upLimit() const;
    double lowLimit() const;

    /* 自检用：按登记编号选信号、按名称筛选。 */
    void selectSignal(qint64 registrationId);
    void setFilterText(const QString &text);
    /* 树里看得见的点数。 */
    int visiblePoints() const;

private:
    void buildTree();
    void applyFilter();
    void refreshStatTypes();
    void refreshStatOptions();
    void onCurrentChanged(QTreeWidgetItem *item);
    QTreeWidgetItem *pointItem(int index) const;

    QList<HTDAYSTORE> m_registrations;
    int m_reportType;
    int m_current;
    QLineEdit *m_filter;
    QButtonGroup *m_kind;
    QButtonGroup *m_mode;
    QTreeWidget *m_tree;
    QLabel *m_chosen;
    QPushButton *m_ok;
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
