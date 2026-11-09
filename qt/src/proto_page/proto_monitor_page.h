#ifndef ARP_PROTO_PAGE_PROTO_MONITOR_PAGE_H
#define ARP_PROTO_PAGE_PROTO_MONITOR_PAGE_H

#include <QWidget>

#include "aligned_record.h"

class QResizeEvent;
class QShowEvent;
class QTableView;

namespace arp {
namespace proto_page {

class DualNetStatusBar;
class MonitorFilterBar;
class MonitorTableModel;

class ProtoMonitorPage : public QWidget {
    Q_OBJECT

public:
    explicit ProtoMonitorPage(QWidget* parent = 0);

    MonitorTableModel* tableModel() const;

    void setReadOnlyRecords(const MonitorRecordList& records);
    void appendReadOnlyRecord(const MonitorRecord& record);
    void loadDemoRecords();

protected:
    void showEvent(QShowEvent* event);
    void resizeEvent(QResizeEvent* event);

private slots:
    void onSelectionChanged();
    void onFilterChanged();

private:
    void bindTable();
    void refreshStatusFromSelection();
    void rebuildFilteredView();
    void relayoutTable();

    DualNetStatusBar* status_bar_;
    MonitorFilterBar* filter_bar_;
    QTableView* table_view_;
    MonitorTableModel* table_model_;
    MonitorRecordList source_records_;
    bool fitting_table_;
};

}  // namespace proto_page
}  // namespace arp

#endif
