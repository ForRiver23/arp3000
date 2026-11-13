#include "signal_picker_dialog.h"

#include "arp/hisstore/store_units.h"
#include "arp/report/report_cell.h"
#include "arp/report/report_constants.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSortFilterProxyModel>
#include <QStandardItemModel>
#include <QTableView>
#include <QVBoxLayout>

#include <algorithm>

namespace arp {
namespace report {

SignalPickerDialog::SignalPickerDialog(const QList<HTDAYSTORE> &registrations, QWidget *parent)
    : QDialog(parent)
    , m_registrations(registrations)
{
    setWindowTitle(tr("选择信号"));
    QVBoxLayout *layout = new QVBoxLayout(this);
    QHBoxLayout *filterRow = new QHBoxLayout;
    filterRow->addWidget(new QLabel(tr("筛选"), this));
    QLineEdit *filter = new QLineEdit(this);
    filter->setPlaceholderText(tr("名称、厂站、间隔或设备"));
    filterRow->addWidget(filter, 1);
    layout->addLayout(filterRow);

    m_model = new QStandardItemModel(0, 7, this);
    m_model->setHorizontalHeaderLabels(QStringList() << tr("登记") << tr("名称") << tr("类型") << tr("粒度")
                                                     << tr("厂站") << tr("间隔") << tr("设备"));
    for (int i = 0; i < registrations.size(); ++i) {
        const HTDAYSTORE &item = registrations.at(i);
        QList<QStandardItem *> row;
        row << new QStandardItem(QString::number(item.ID)) << new QStandardItem(item.SIGNAME)
            << new QStandardItem(item.SIGTYPE == kSigTypePower ? tr("遥脉") : tr("遥测"))
            << new QStandardItem(item.STOREMODE == hisstore::kStoreSecond ? tr("秒级") : tr("分钟级"))
            << new QStandardItem(item.SITENAME) << new QStandardItem(item.BAYNAME)
            << new QStandardItem(item.EQUIPNAME);
        row.first()->setData(i, Qt::UserRole);
        for (int c = 0; c < row.size(); ++c) {
            row.at(c)->setEditable(false);
        }
        m_model->appendRow(row);
    }
    m_proxy = new QSortFilterProxyModel(this);
    m_proxy->setSourceModel(m_model);
    m_proxy->setFilterKeyColumn(-1);
    m_proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
    m_view = new QTableView(this);
    m_view->setModel(m_proxy);
    m_view->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_view->verticalHeader()->setVisible(false);
    m_view->horizontalHeader()->setStretchLastSection(true);
    layout->addWidget(m_view, 1);

    QHBoxLayout *valueRow = new QHBoxLayout;
    valueRow->addWidget(new QLabel(tr("取值"), this));
    m_valueType = new QComboBox(this);
    const int types[] = {kValueTypeRealtime, kValueTypeMax, kValueTypeMin, kValueTypeAvg, kValueTypeSum,
                         kValueTypeCurvePoint};
    for (int i = 0; i < 6; ++i) {
        m_valueType->addItem(valueTypeTitle(types[i]), types[i]);
    }
    valueRow->addWidget(m_valueType);
    valueRow->addStretch(1);
    layout->addLayout(valueRow);

    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("铺到选区"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
    layout->addWidget(buttons);

    connect(filter, SIGNAL(textChanged(QString)), this, SLOT(onFilterChanged(QString)));
    connect(buttons, SIGNAL(accepted()), this, SLOT(accept()));
    connect(buttons, SIGNAL(rejected()), this, SLOT(reject()));
}

void SignalPickerDialog::onFilterChanged(const QString &text)
{
    m_proxy->setFilterFixedString(text);
}

QList<HTDAYSTORE> SignalPickerDialog::selected() const
{
    QModelIndexList rows = m_view->selectionModel()->selectedRows();
    std::sort(rows.begin(), rows.end(), [](const QModelIndex &a, const QModelIndex &b) {
        return a.row() < b.row();
    });
    QList<HTDAYSTORE> out;
    for (int i = 0; i < rows.size(); ++i) {
        const int index = m_proxy->mapToSource(rows.at(i)).data(Qt::UserRole).toInt();
        out.append(m_registrations.at(index));
    }
    return out;
}

int SignalPickerDialog::valueType() const
{
    return m_valueType->currentData().toInt();
}

} // namespace report
} // namespace arp
