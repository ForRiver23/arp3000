#include "preview_table_model.h"

namespace arp {
namespace import {

PreviewTableModel::PreviewTableModel(QObject *parent)
    : QAbstractTableModel(parent)
    , maxPreviewRows_(200)
{
}

void PreviewTableModel::setDocument(const ImportDocument &document)
{
    beginResetModel();
    document_ = document;
    endResetModel();
}

int PreviewTableModel::maxPreviewRows() const
{
    return maxPreviewRows_;
}

void PreviewTableModel::setMaxPreviewRows(int rows)
{
    maxPreviewRows_ = rows;
}

int PreviewTableModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    const int total = document_.rows().size();
    return total < maxPreviewRows_ ? total : maxPreviewRows_;
}

int PreviewTableModel::columnCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return document_.previewHeaders().size();
}

QVariant PreviewTableModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || role != Qt::DisplayRole) {
        return QVariant();
    }
    const QList<QStringList> lines = document_.previewLines(maxPreviewRows_);
    if (index.row() >= lines.size()) {
        return QVariant();
    }
  const QStringList &line = lines.at(index.row());
    if (index.column() >= line.size()) {
        return QVariant();
    }
    return line.at(index.column());
}

QVariant PreviewTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (role != Qt::DisplayRole || orientation != Qt::Horizontal) {
        return QVariant();
    }
    const QStringList headers = document_.previewHeaders();
    if (section < 0 || section >= headers.size()) {
        return QVariant();
    }
    return headers.at(section);
}

} // namespace import
} // namespace arp
