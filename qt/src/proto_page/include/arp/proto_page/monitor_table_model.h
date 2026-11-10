#ifndef ARP_PROTO_PAGE_MONITOR_TABLE_MODEL_H
#define ARP_PROTO_PAGE_MONITOR_TABLE_MODEL_H

#include <QAbstractTableModel>

#include "arp/proto_page/aligned_record.h"

namespace arp {
namespace proto_page {

class MonitorTableModel : public QAbstractTableModel {
    Q_OBJECT

public:
    enum Column {
        kColTime = 0,
        kColDirection = 1,
        kColModule = 2,
        kColDualNet = 3,
        kColCategory = 4,
        kColHex = 5,
        kColCount = 6
    };

    explicit MonitorTableModel(QObject* parent = 0);

    int rowCount(const QModelIndex& parent = QModelIndex()) const;
    int columnCount(const QModelIndex& parent = QModelIndex()) const;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const;
    Qt::ItemFlags flags(const QModelIndex& index) const;

    void replaceRecords(const MonitorRecordList& records);
    void appendRecord(const MonitorRecord& record);
    MonitorRecord recordAt(int row) const;
    DualNetChannel dualNetAt(int row) const;

    QString displayText(const MonitorRecord& record, int column) const;

private:
    MonitorRecordList records_;
};

}  // namespace proto_page
}  // namespace arp

#endif
