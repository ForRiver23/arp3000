#ifndef ARP_REALTIME_TABLE_MODEL_H
#define ARP_REALTIME_TABLE_MODEL_H

#include "column_spec.h"

#include <QAbstractTableModel>

namespace arp {

class MemoryStore;

class RealtimeTableModel : public QAbstractTableModel {
    Q_OBJECT

public:
    RealtimeTableModel(MemoryStore *store, TableKind kind, QObject *parent = 0);

    int rowCount(const QModelIndex &parent = QModelIndex()) const;
    int columnCount(const QModelIndex &parent = QModelIndex()) const;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const;
    Qt::ItemFlags flags(const QModelIndex &index) const;

public slots:
    void onRowUpdated(int tableKind, int row);

private:
    QString displayText(int row, int column) const;
    bool tintAlarm(int row) const;

    MemoryStore *store_;
    TableKind kind_;
};

} // namespace arp

#endif
