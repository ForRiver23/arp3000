#ifndef ARP_REALTIME_COMMAND_TRACE_MODEL_H
#define ARP_REALTIME_COMMAND_TRACE_MODEL_H

#include <QAbstractTableModel>

namespace arp {

class MemoryStore;

class CommandTraceModel : public QAbstractTableModel {
    Q_OBJECT

public:
    explicit CommandTraceModel(MemoryStore *store, QObject *parent = 0);

    int rowCount(const QModelIndex &parent = QModelIndex()) const;
    int columnCount(const QModelIndex &parent = QModelIndex()) const;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const;
    Qt::ItemFlags flags(const QModelIndex &index) const;

public slots:
    void onChanged();

private:
    QString stepText(int step) const;

    MemoryStore *store_;
    int rows_;
};

} // namespace arp

#endif
