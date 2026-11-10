#ifndef ARP_MAPPING_TABLE_MODEL_H
#define ARP_MAPPING_TABLE_MODEL_H

#include "column_mapper.h"

#include <QAbstractTableModel>

namespace arp {
namespace import {

class MappingTableModel : public QAbstractTableModel {
    Q_OBJECT

public:
    explicit MappingTableModel(QObject *parent = 0);

    void setMapper(ColumnMapper *mapper);

    int rowCount(const QModelIndex &parent) const;
    int columnCount(const QModelIndex &parent) const;
    QVariant data(const QModelIndex &index, int role) const;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const;
    Qt::ItemFlags flags(const QModelIndex &index) const;
    bool setData(const QModelIndex &index, const QVariant &value, int role);

private:
    ColumnMapper *mapper_;
};

} // namespace import
} // namespace arp

#endif
