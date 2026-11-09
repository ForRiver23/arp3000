#include "proto_monitor_page.h"

#include "demo_seed_data.h"
#include "dual_net_status_bar.h"
#include "monitor_filter_bar.h"
#include "monitor_table_model.h"
#include "monitor_view_filter.h"
#include "proto_page_style.h"
#include "record_bridge.h"

#include <QAbstractItemView>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QTableView>
#include <QVBoxLayout>

namespace arp {
namespace proto_page {

ProtoMonitorPage::ProtoMonitorPage(QWidget* parent)
    : QWidget(parent),
      status_bar_(new DualNetStatusBar(this)),
      filter_bar_(new MonitorFilterBar(this)),
      table_view_(new QTableView(this)),
      table_model_(new MonitorTableModel(this)),
      source_records_() {
    setObjectName(QLatin1String("ProtoMonitorPage"));
    applyProtoPageStyle(this);
    bindTable();

    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(8);
    layout->addWidget(filter_bar_);
    layout->addWidget(status_bar_);
    layout->addWidget(table_view_, 1);
    setLayout(layout);

    connect(table_view_->selectionModel(), SIGNAL(selectionChanged(QItemSelection,QItemSelection)),
            this, SLOT(onSelectionChanged()));
    connect(filter_bar_, SIGNAL(filterChanged()), this, SLOT(onFilterChanged()));
}

MonitorTableModel* ProtoMonitorPage::tableModel() const {
    return table_model_;
}

void ProtoMonitorPage::setReadOnlyRecords(const MonitorRecordList& records) {
    source_records_ = records;
    rebuildFilteredView();
}

void ProtoMonitorPage::appendReadOnlyRecord(const MonitorRecord& record) {
    MonitorRecord normalized = record;
    normalizeRecordForView(&normalized);
    source_records_.append(normalized);
    rebuildFilteredView();
}

void ProtoMonitorPage::loadDemoRecords() {
    setReadOnlyRecords(buildDemoMonitorRecords());
}

void ProtoMonitorPage::bindTable() {
    table_view_->setObjectName(QLatin1String("MonitorTableView"));
    table_view_->setModel(table_model_);
    table_view_->setAlternatingRowColors(true);
    table_view_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_view_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_view_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_view_->setShowGrid(true);
    table_view_->setWordWrap(true);
    table_view_->setTextElideMode(Qt::ElideRight);
    table_view_->horizontalHeader()->setStretchLastSection(true);
    table_view_->horizontalHeader()->setMinimumSectionSize(80);
    table_view_->horizontalHeader()->setDefaultSectionSize(128);
    table_view_->horizontalHeader()->setSectionResizeMode(MonitorTableModel::kColTime,
                                                         QHeaderView::ResizeToContents);
    table_view_->horizontalHeader()->setSectionResizeMode(MonitorTableModel::kColDirection,
                                                         QHeaderView::Interactive);
    table_view_->horizontalHeader()->setSectionResizeMode(MonitorTableModel::kColModule,
                                                         QHeaderView::Interactive);
    table_view_->horizontalHeader()->setSectionResizeMode(MonitorTableModel::kColDualNet,
                                                         QHeaderView::Stretch);
    table_view_->horizontalHeader()->setSectionResizeMode(MonitorTableModel::kColCategory,
                                                         QHeaderView::Interactive);
    table_view_->horizontalHeader()->resizeSection(MonitorTableModel::kColDirection, 96);
    table_view_->horizontalHeader()->resizeSection(MonitorTableModel::kColModule, 140);
    table_view_->horizontalHeader()->resizeSection(MonitorTableModel::kColCategory, 160);
    table_view_->verticalHeader()->setVisible(false);
}

void ProtoMonitorPage::onSelectionChanged() {
    refreshStatusFromSelection();
}

void ProtoMonitorPage::onFilterChanged() {
    rebuildFilteredView();
}

void ProtoMonitorPage::rebuildFilteredView() {
    table_model_->replaceRecords(filterRecords(source_records_, filter_bar_->filter()));
    refreshStatusFromSelection();
}

void ProtoMonitorPage::refreshStatusFromSelection() {
    const QItemSelectionModel* selection = table_view_->selectionModel();
    if (selection == 0 || !selection->hasSelection()) {
        status_bar_->clearStatus();
        return;
    }
    const QModelIndex index = selection->currentIndex();
    if (!index.isValid()) {
        status_bar_->clearStatus();
        return;
    }
    status_bar_->setChannelStatus(table_model_->dualNetAt(index.row()));
}

}  // namespace proto_page
}  // namespace arp
