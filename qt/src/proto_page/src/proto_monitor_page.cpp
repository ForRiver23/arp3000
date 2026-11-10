#include "arp/proto_page/proto_monitor_page.h"

#include "arp/proto_page/demo_seed_data.h"
#include "arp/proto_page/dual_net_status_bar.h"
#include "arp/proto_page/monitor_filter_bar.h"
#include "arp/proto_page/monitor_table_model.h"
#include "arp/proto_page/monitor_view_filter.h"
#include "arp/proto_page/proto_page_style.h"
#include "arp/proto_page/record_bridge.h"

#include <QAbstractItemView>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QScrollBar>
#include <QShowEvent>
#include <QSizePolicy>
#include <QTableView>
#include <QVBoxLayout>

namespace arp {
namespace proto_page {

class ContentTableView : public QTableView {
public:
    explicit ContentTableView(QWidget* parent)
        : QTableView(parent) {
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    }

    int chromeHeight() const {
        int headerHeight = horizontalHeader()->sizeHint().height();
        if (headerHeight < fontMetrics().lineSpacing()) {
            headerHeight = fontMetrics().lineSpacing() + 14;
        }
        int height = headerHeight + frameWidth() * 2;
        int columns = frameWidth() * 2;
        if (model() != 0) {
            for (int column = 0; column < model()->columnCount(); ++column) {
                columns += columnWidth(column);
            }
        }
        if (width() > 0 && columns > width()) {
            height += horizontalScrollBar()->sizeHint().height();
        }
        return height;
    }

    int bodyHeight() const {
        int minRow = verticalHeader()->minimumSectionSize();
        if (minRow < fontMetrics().lineSpacing()) {
            minRow = fontMetrics().lineSpacing() + 10;
        }
        const int rows = model() == 0 ? 0 : model()->rowCount();
        if (rows <= 0) {
            return minRow;
        }
        int body = 0;
        for (int row = 0; row < rows; ++row) {
            int rowHeightPx = rowHeight(row);
            if (rowHeightPx < minRow) {
                rowHeightPx = minRow;
            }
            body += rowHeightPx;
        }
        return body;
    }

    QSize sizeHint() const {
        const QSize base = QTableView::sizeHint();
        return QSize(qMax(base.width(), 480), chromeHeight() + bodyHeight());
    }

    QSize minimumSizeHint() const {
        int minRow = verticalHeader()->minimumSectionSize();
        if (minRow < fontMetrics().lineSpacing()) {
            minRow = fontMetrics().lineSpacing() + 10;
        }
        return QSize(320, chromeHeight() + minRow);
    }
};

}  // namespace proto_page
}  // namespace arp

namespace arp {
namespace proto_page {

ProtoMonitorPage::ProtoMonitorPage(QWidget* parent)
    : QWidget(parent),
      status_bar_(new DualNetStatusBar(this)),
      filter_bar_(new MonitorFilterBar(this)),
      table_view_(new ContentTableView(this)),
      table_model_(new MonitorTableModel(this)),
      source_records_() {
    setObjectName(QLatin1String("ProtoMonitorPage"));
    applyProtoPageStyle(this);
    bindTable();

    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(8);
    layout->addWidget(filter_bar_, 0);
    layout->addWidget(status_bar_, 0);
    layout->addWidget(table_view_, 0, Qt::AlignTop);
    layout->addStretch(1);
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
    table_view_->setTextElideMode(Qt::ElideNone);
    const int minRow = table_view_->fontMetrics().lineSpacing() + 10;
    table_view_->horizontalHeader()->setStretchLastSection(false);
    table_view_->horizontalHeader()->setMinimumSectionSize(72);
    table_view_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_view_->verticalHeader()->setVisible(false);
    table_view_->verticalHeader()->setMinimumSectionSize(minRow);
    table_view_->verticalHeader()->setDefaultSectionSize(minRow);
    table_view_->verticalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
}

void ProtoMonitorPage::onSelectionChanged() {
    refreshStatusFromSelection();
}

void ProtoMonitorPage::onFilterChanged() {
    rebuildFilteredView();
}

void ProtoMonitorPage::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    relayoutTable();
}

void ProtoMonitorPage::rebuildFilteredView() {
    table_model_->replaceRecords(filterRecords(source_records_, filter_bar_->filter()));
    relayoutTable();
    refreshStatusFromSelection();
}

void ProtoMonitorPage::relayoutTable() {
    table_view_->horizontalHeader()->resizeSections(QHeaderView::ResizeToContents);
    table_view_->resizeRowsToContents();
    table_view_->updateGeometry();
    if (layout() != 0) {
        layout()->invalidate();
        layout()->activate();
    }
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
