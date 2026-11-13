#ifndef ARP_PROTO_PAGE_PROTO_MONITOR_PAGE_H
#define ARP_PROTO_PAGE_PROTO_MONITOR_PAGE_H

#include <QWidget>

#include "arp/proto_page/aligned_record.h"

class QLabel;
class QTableView;

namespace arp {
namespace proto_debug {
class MonitorSubscriber;
}

namespace proto_page {

class MonitorFilterBar;
class MonitorTableModel;

// 报文监视：顶上一行筛选、报文来源和条数，下面是报文表（每条一行，端口、双网通道各项分列，
// 解析和十六进制原文在最后）。
// 接上前置进程的监视通道（attachLive）后，新报文追加到表尾；看着表尾时跟着滚动，往上翻看时不动。
// 最多留 kLiveRecordLimit 条，超出时丢掉最旧的一批。
class ProtoMonitorPage : public QWidget {
    Q_OBJECT

public:
    static const int kLiveRecordLimit = 20000;

    explicit ProtoMonitorPage(QWidget* parent = 0);

    MonitorTableModel* tableModel() const;

    // 订阅前置进程的报文监视通道（proto_debug::monitorChannelName(实时库实例名)）。
    // 通道名为空表示没有接入实时库，来源处写明没有报文来源。
    void attachLive(const QString& channelName);
    bool liveConnected() const;

    void setReadOnlyRecords(const MonitorRecordList& records);
    void appendRecords(const MonitorRecordList& records);
    void loadDemoRecords();

private slots:
    void onFilterChanged();
    void onLiveConnected(bool connected);

private:
    void bindTable();
    void rebuildFilteredView();
    void updateCount();
    void fitColumns();
    void notePorts(const MonitorRecordList& records);

    MonitorFilterBar* filter_bar_;
    QLabel* source_label_;
    QLabel* count_label_;
    QTableView* table_view_;
    MonitorTableModel* table_model_;
    proto_debug::MonitorSubscriber* subscriber_;
    MonitorRecordList source_records_;
};

}  // namespace proto_page
}  // namespace arp

#endif
