#include "mapping_table_model.h"

namespace arp {
namespace import {

MappingTableModel::MappingTableModel(QObject *parent)
    : QAbstractTableModel(parent)
    , mapper_(0)
{
}

void MappingTableModel::setMapper(ColumnMapper *mapper)
{
    beginResetModel();
    mapper_ = mapper;
    endResetModel();
}

int MappingTableModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid() || mapper_ == 0) {
        return 0;
    }
    return mapper_->sourceColumns().size();
}

int MappingTableModel::columnCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return 2;
}

QVariant MappingTableModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || mapper_ == 0 || (role != Qt::DisplayRole && role != Qt::EditRole)) {
        return QVariant();
    }
    const QStringList cols = mapper_->sourceColumns();
    if (index.row() < 0 || index.row() >= cols.size()) {
        return QVariant();
    }
    const QString source = cols.at(index.row());
    if (index.column() == 0) {
        return source;
    }
    if (index.column() == 1) {
        return mapper_->targetForSource(source);
    }
    return QVariant();
}

QVariant MappingTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (role != Qt::DisplayRole || orientation != Qt::Horizontal) {
        return QVariant();
    }
    if (section == 0) {
        return tr("源列");
    }
    if (section == 1) {
        return tr("目标列");
    }
    return QVariant();
}

Qt::ItemFlags MappingTableModel::flags(const QModelIndex &index) const
{
    Qt::ItemFlags f = QAbstractTableModel::flags(index);
    if (index.column() == 1) {
        f |= Qt::ItemIsEditable;
    }
    return f;
}

bool MappingTableModel::setData(const QModelIndex &index, const QVariant &value, int role)
{
    if (!index.isValid() || mapper_ == 0 || role != Qt::EditRole || index.column() != 1) {
        return false;
    }
    const QStringList cols = mapper_->sourceColumns();
    if (index.row() < 0 || index.row() >= cols.size()) {
        return false;
    }
    mapper_->setMapping(cols.at(index.row()), value.toString());
    emit dataChanged(index, index);
    return true;
}

} // namespace import
} // namespace arp
