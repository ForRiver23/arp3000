#ifndef ARP_COMMCFG_UNIT_TABLE_MODEL_H
#define ARP_COMMCFG_UNIT_TABLE_MODEL_H

#include <QAbstractTableModel>
#include <QVector>

#include "commcfg_records.h"

namespace arp {
namespace commcfg {

class CommCfgUnitTableModel : public QAbstractTableModel
{
    Q_OBJECT

public:
    explicit CommCfgUnitTableModel(QObject *parent = 0);

    void setSnapshot(const CommCfgSnapshot *snapshot);

    int rowCount(const QModelIndex &parent = QModelIndex()) const;
    int columnCount(const QModelIndex &parent = QModelIndex()) const;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const;
    Qt::ItemFlags flags(const QModelIndex &index) const;
    bool setData(const QModelIndex &index, const QVariant &value, int role = Qt::EditRole);

private:
    const CommCfgSnapshot *m_snapshot;
    QVector<RtUnitInfoRow> m_rows;
};

} // namespace commcfg
} // namespace arp

#endif // ARP_COMMCFG_UNIT_TABLE_MODEL_H
