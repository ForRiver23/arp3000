#ifndef ARP_REPORT_SIGNAL_PICKER_DIALOG_H
#define ARP_REPORT_SIGNAL_PICKER_DIALOG_H

#include "arp/report/report_schema.h"

#include <QDialog>
#include <QList>

class QComboBox;
class QSortFilterProxyModel;
class QStandardItemModel;
class QTableView;

namespace arp {
namespace report {

/* 从 HTDAYSTORE 登记里选信号（可多选、可按名称筛选），并选取值类型。报表页内部用。 */
class SignalPickerDialog : public QDialog {
    Q_OBJECT

public:
    SignalPickerDialog(const QList<HTDAYSTORE> &registrations, QWidget *parent = nullptr);

    /* 选中的登记，按表格里的顺序。 */
    QList<HTDAYSTORE> selected() const;
    int valueType() const;

private slots:
    void onFilterChanged(const QString &text);

private:
    QList<HTDAYSTORE> m_registrations;
    QStandardItemModel *m_model;
    QSortFilterProxyModel *m_proxy;
    QTableView *m_view;
    QComboBox *m_valueType;
};

} // namespace report
} // namespace arp

#endif
