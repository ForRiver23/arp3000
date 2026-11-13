#ifndef ARP_PROTO_PAGE_MONITOR_TABLE_MODEL_H
#define ARP_PROTO_PAGE_MONITOR_TABLE_MODEL_H

#include <QAbstractTableModel>

#include "arp/proto_page/aligned_record.h"

namespace arp {
namespace proto_page {

class MonitorTableModel : public QAbstractTableModel {
    Q_OBJECT

public:
    // 双网通道的六项各占一列，照原值列出（见 DualNetChannel），端口绑定写成 A网、B网；
    // 解析是规约助记符的一行；十六进制原文放最后，随窗口伸缩。
    enum Column {
        kColTime = 0,
        kColDirection = 1,
        kColModule = 2,
        kColPort = 3,
        kColCategory = 4,
        kColDoubleNet = 5,
        kColAbFlag = 6,
        kColCard1Status = 7,
        kColCard2Status = 8,
        kColBoundNet = 9,
        kColIfOpened = 10,
        kColParse = 11,
        kColHex = 12,
        kColCount = 13
    };

    explicit MonitorTableModel(QObject* parent = 0);

    int rowCount(const QModelIndex& parent = QModelIndex()) const;
    int columnCount(const QModelIndex& parent = QModelIndex()) const;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const;
    Qt::ItemFlags flags(const QModelIndex& index) const;

    void replaceRecords(const MonitorRecordList& records);
    void appendRecords(const MonitorRecordList& records);
    MonitorRecord recordAt(int row) const;

    QString displayText(const MonitorRecord& record, int column) const;

private:
    MonitorRecordList records_;
};

}  // namespace proto_page
}  // namespace arp

#endif
