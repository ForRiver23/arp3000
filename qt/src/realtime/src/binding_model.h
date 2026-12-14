#ifndef ARP_REALTIME_BINDING_MODEL_H
#define ARP_REALTIME_BINDING_MODEL_H

#include "arp/realtime/export.h"

#include "arp/realtime/memory_store.h"

#include <QAbstractTableModel>

namespace arp {
namespace realtime {

class ARP_REALTIME_EXPORT BindingModel : public QAbstractTableModel {
    Q_OBJECT

public:
    explicit BindingModel(MemoryStore *store, QObject *parent = 0);

    int rowCount(const QModelIndex &parent = QModelIndex()) const;
    int columnCount(const QModelIndex &parent = QModelIndex()) const;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const;
    Qt::ItemFlags flags(const QModelIndex &index) const;

public slots:
    void reload();

private slots:
    void onTableReset(int tableKind);

private:
    QString tableTitle(const QString &tableName) const;

    MemoryStore *store_;
    QVector<SignalBinding> rows_;
};

} // namespace realtime
} // namespace arp

#endif
