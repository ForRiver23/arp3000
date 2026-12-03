#include "dbmaint_model.h"

#include "dbmaint_text.h"

namespace arp {
namespace dbmaint {

GridModel::GridModel(QObject *parent)
    : QAbstractTableModel(parent) {
}

void GridModel::setGrid(const QStringList &sqlNames,
                        const QStringList &headers,
                        const QVector<QStringList> &rows)
{
    beginResetModel();
    m_keys = sqlNames;
    m_headers = headers;
    m_rows = rows;
    endResetModel();
}

int GridModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return m_rows.size();
}

int GridModel::columnCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return m_headers.size();
}

QVariant GridModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size() || index.column() >= m_headers.size()) {
        return QVariant();
    }
    if (role == Qt::DisplayRole || role == Qt::ToolTipRole) {
        const QStringList row = m_rows.at(index.row());
        if (index.column() < row.size()) {
            return row.at(index.column());
        }
        return QString();
    }
    if (role == Qt::UserRole && index.column() < m_keys.size()) {
        return m_keys.at(index.column());
    }
    return QVariant();
}

QVariant GridModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (role != Qt::DisplayRole) {
        return QVariant();
    }
    if (orientation == Qt::Horizontal) {
        if (section >= 0 && section < m_headers.size()) {
            return m_headers.at(section);
        }
        return QVariant();
    }
    return section + 1;
}

QString GridModel::columnKey(int section) const
{
    if (section < 0 || section >= m_keys.size()) {
        return QString();
    }
    return m_keys.at(section);
}

CleanupModel::CleanupModel(QObject *parent)
    : QAbstractTableModel(parent) {
}

void CleanupModel::setRows(const QVector<Row> &rows)
{
    beginResetModel();
    m_rows = rows;
    endResetModel();
}

QStringList CleanupModel::checkedTables() const
{
    QStringList tables;
    for (int i = 0; i < m_rows.size(); ++i) {
        if (m_rows.at(i).selectable && m_rows.at(i).checked) {
            tables.append(m_rows.at(i).table);
        }
    }
    return tables;
}

int CleanupModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return m_rows.size();
}

int CleanupModel::columnCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return 5;
}

QVariant CleanupModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size()) {
        return QVariant();
    }
    const Row &row = m_rows.at(index.row());
    if (role == Qt::CheckStateRole && index.column() == 0) {
        if (!row.selectable) {
            return QVariant();
        }
        return row.checked ? Qt::Checked : Qt::Unchecked;
    }
    if (role == Qt::DisplayRole || role == Qt::ToolTipRole) {
        if (index.column() == 1) {
            return row.title;
        }
        if (index.column() == 2) {
            return row.note;
        }
        if (index.column() == 3) {
            return row.totalCount;
        }
        if (index.column() == 4) {
            return row.deleteCount;
        }
    }
    if (role == Qt::UserRole) {
        return row.table;
    }
    return QVariant();
}

bool CleanupModel::setData(const QModelIndex &index, const QVariant &value, int role)
{
    if (!index.isValid() || index.row() >= m_rows.size() || index.column() != 0 || role != Qt::CheckStateRole) {
        return false;
    }
    if (!m_rows.at(index.row()).selectable) {
        return false;
    }
    m_rows[index.row()].checked = value.toInt() == Qt::Checked;
    emit dataChanged(index, index, QVector<int>() << Qt::CheckStateRole);
    return true;
}

Qt::ItemFlags CleanupModel::flags(const QModelIndex &index) const
{
    Qt::ItemFlags itemFlags = QAbstractTableModel::flags(index);
    if (!index.isValid() || index.row() >= m_rows.size()) {
        return itemFlags;
    }
    if (index.column() == 0 && m_rows.at(index.row()).selectable) {
        itemFlags |= Qt::ItemIsUserCheckable;
    }
    return itemFlags;
}

QVariant CleanupModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (role != Qt::DisplayRole || orientation != Qt::Horizontal) {
        return QVariant();
    }
    if (section == 0) {
        return trLine("清理");
    }
    if (section == 1) {
        return trLine("历史数据");
    }
    if (section == 2) {
        return trLine("说明");
    }
    if (section == 3) {
        return trLine("当前行数");
    }
    if (section == 4) {
        return trLine("待清理");
    }
    return QVariant();
}

} // namespace dbmaint
} // namespace arp
