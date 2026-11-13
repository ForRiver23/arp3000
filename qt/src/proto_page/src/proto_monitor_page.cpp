#include "arp/proto_page/proto_monitor_page.h"

#include "arp/proto_debug/monitor_subscriber.h"
#include "arp/proto_page/demo_seed_data.h"
#include "arp/proto_page/monitor_filter_bar.h"
#include "arp/proto_page/monitor_table_model.h"
#include "arp/proto_page/monitor_view_filter.h"
#include "arp/proto_page/proto_page_ui.h"
#include "arp/proto_page/record_bridge.h"
#include "arp/ui/metrics.h"
#include "arp/ui/status_tone.h"

#include <QAbstractItemView>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QScrollBar>
#include <QTableView>
#include <QVBoxLayout>

namespace arp {
namespace proto_page {
namespace {

// 超出上限时一次丢掉的条数：不在每条新报文到来时都整表重排。
const int kLiveTrimStep = ProtoMonitorPage::kLiveRecordLimit / 10;

}  // namespace

ProtoMonitorPage::ProtoMonitorPage(QWidget* parent)
    : QWidget(parent),
      filter_bar_(new MonitorFilterBar(this)),
      source_label_(new QLabel(this)),
      count_label_(new QLabel(this)),
      table_view_(new QTableView(this)),
      table_model_(new MonitorTableModel(this)),
      subscriber_(nullptr),
      source_records_() {
    setObjectName(QLatin1String("ProtoMonitorPage"));
    source_label_->setObjectName(QLatin1String("MonitorSourceLabel"));
    source_label_->hide();
    count_label_->setObjectName(QLatin1String("MonitorCountLabel"));
    bindTable();

    const int gap = ui::Metrics::gap();
    QHBoxLayout* top = new QHBoxLayout;
    top->setContentsMargins(0, 0, 0, 0);
    top->setSpacing(gap * 2);
    top->addWidget(filter_bar_);
    top->addStretch(1);
    top->addWidget(source_label_);
    top->addWidget(count_label_);

    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->setContentsMargins(gap * 2, gap * 2, gap * 2, gap * 2);
    layout->setSpacing(gap * 2);
    layout->addLayout(top);
    layout->addWidget(table_view_, 1);

    connect(filter_bar_, SIGNAL(filterChanged()), this, SLOT(onFilterChanged()));
    rebuildFilteredView();
}

MonitorTableModel* ProtoMonitorPage::tableModel() const {
    return table_model_;
}

void ProtoMonitorPage::attachLive(const QString& channelName) {
    source_label_->show();
    if (channelName.isEmpty()) {
        source_label_->setText(ProtoPageUi::noSourceText());
        ui::StatusColors::apply(source_label_, ui::StatusTone::CommBreak);
        return;
    }
    if (subscriber_ == nullptr) {
        subscriber_ = new proto_debug::MonitorSubscriber(this);
        connect(subscriber_, &proto_debug::MonitorSubscriber::recordsReceived, this,
                [this](const QVector<proto_debug::DebugRecord>& records) {
                    appendRecords(records);
                });
        connect(subscriber_, &proto_debug::MonitorSubscriber::connectedChanged, this,
                &ProtoMonitorPage::onLiveConnected);
    }
    onLiveConnected(false);
    subscriber_->start(channelName);
}

bool ProtoMonitorPage::liveConnected() const {
    return subscriber_ != nullptr && subscriber_->isConnected();
}

void ProtoMonitorPage::setReadOnlyRecords(const MonitorRecordList& records) {
    source_records_ = records;
    notePorts(records);
    rebuildFilteredView();
}

void ProtoMonitorPage::appendRecords(const MonitorRecordList& records) {
    MonitorRecordList added = records;
    for (int i = 0; i < added.size(); ++i) {
        normalizeRecordForView(&added[i]);
    }
    notePorts(added);
    const QScrollBar* bar = table_view_->verticalScrollBar();
    const bool following = bar->value() >= bar->maximum();
    source_records_ += added;
    if (source_records_.size() > kLiveRecordLimit) {
        source_records_.remove(0, source_records_.size() - kLiveRecordLimit + kLiveTrimStep);
        rebuildFilteredView();
    } else {
        table_model_->appendRecords(filterRecords(added, filter_bar_->filter()));
        fitColumns();
        updateCount();
    }
    if (following) {
        table_view_->scrollToBottom();
    }
}

void ProtoMonitorPage::loadDemoRecords() {
    setReadOnlyRecords(buildDemoMonitorRecords());
}

// 每条报文一行，行高统一，不折行；放不下的格子悬停看全文。
void ProtoMonitorPage::bindTable() {
    table_view_->setObjectName(QLatin1String("MonitorTableView"));
    table_view_->setModel(table_model_);
    table_view_->setAlternatingRowColors(true);
    table_view_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_view_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_view_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_view_->setWordWrap(false);
    table_view_->verticalHeader()->setVisible(false);
    table_view_->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    table_view_->verticalHeader()->setDefaultSectionSize(
        ui::Metrics::rowHeight(table_view_->fontMetrics()));
    table_view_->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    table_view_->horizontalHeader()->setStretchLastSection(true);
    table_view_->resizeColumnsToContents();
}

void ProtoMonitorPage::onFilterChanged() {
    rebuildFilteredView();
}

void ProtoMonitorPage::onLiveConnected(bool connected) {
    source_label_->setText(ProtoPageUi::sourceText(connected));
    ui::StatusColors::apply(source_label_,
                            connected ? ui::StatusTone::Normal : ui::StatusTone::CommBreak);
}

void ProtoMonitorPage::rebuildFilteredView() {
    table_model_->replaceRecords(filterRecords(source_records_, filter_bar_->filter()));
    fitColumns();
    updateCount();
}

void ProtoMonitorPage::updateCount() {
    count_label_->setText(
        tr("显示 %1 / %2 条").arg(table_model_->rowCount()).arg(source_records_.size()));
}

// 列宽只随内容加宽、不缩回：新报文带来更长的模块名时跟着放宽，筛选时列不来回跳。
// 解析列最多自动放到表宽的三分之一，余下留给十六进制原文；再宽要靠手拖，放不下的悬停看全文。
void ProtoMonitorPage::fitColumns() {
    QHeaderView* header = table_view_->horizontalHeader();
    const int parseCap = table_view_->viewport()->width() / 3;
    for (int column = 0; column + 1 < table_model_->columnCount(); ++column) {
        const int before = header->sectionSize(column);
        table_view_->resizeColumnToContents(column);
        int width = qMax(before, header->sectionSize(column));
        if (column == MonitorTableModel::kColParse) {
            width = qMin(width, qMax(before, parseCap));
        }
        header->resizeSection(column, width);
    }
}

void ProtoMonitorPage::notePorts(const MonitorRecordList& records) {
    QVector<qint64> ports;
    for (int i = 0; i < records.size(); ++i) {
        const qint64 portId = records.at(i).endpoint.portId;
        if (portId >= 0 && !ports.contains(portId)) {
            ports.append(portId);
        }
    }
    filter_bar_->addPorts(ports);
}

}  // namespace proto_page
}  // namespace arp
