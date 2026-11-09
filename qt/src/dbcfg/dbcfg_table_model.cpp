#include "dbcfg_table_model.h"
#include "dbcfg_column_header.h"

#include <QBrush>
#include <QColor>

namespace arp {
namespace dbcfg {

DbcfgTableModel::DbcfgTableModel(QObject *parent)
    : QAbstractTableModel(parent) {
}

void DbcfgTableModel::resetPage(const SchemaTable &schema, const DbTablePage &page)
{
    beginResetModel();
    m_schema = schema;
    m_rows = page.rows;
    endResetModel();
}

QStringList DbcfgTableModel::columnNames() const
{
    QStringList names;
    for (int i = 0; i < m_schema.columns.size(); ++i) {
        names.append(m_schema.columns.at(i).name);
    }
    return names;
}

QVector<QStringList> DbcfgTableModel::rowsSnapshot() const
{
    return m_rows;
}

int DbcfgTableModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return m_rows.size();
}

int DbcfgTableModel::columnCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return m_schema.columns.size();
}

bool DbcfgTableModel::isPasswordColumn(int column) const
{
    if (column < 0 || column >= m_schema.columns.size()) {
        return false;
    }
    return m_schema.columns.at(column).name.compare(QLatin1String("PASSWORD"), Qt::CaseInsensitive) == 0;
}

QString DbcfgTableModel::displayForCell(int row, int column) const
{
    if (row < 0 || row >= m_rows.size()) {
        return QString();
    }
    const QStringList &line = m_rows.at(row);
    if (column < 0 || column >= line.size()) {
        return QString();
    }
  const QString value = line.at(column);
    if (isPasswordColumn(column)) {
        if (value.trimmed().isEmpty()) {
            return tr("未设置");
        }
        return tr("已设置");
    }
    return value;
}

QVariant DbcfgTableModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid()) {
        return QVariant();
    }
    if (role == Qt::DisplayRole || role == Qt::EditRole) {
        if (role == Qt::EditRole && isPasswordColumn(index.column())) {
            return QVariant();
        }
        return displayForCell(index.row(), index.column());
    }
    if (role == Qt::BackgroundRole && isPasswordColumn(index.column())) {
        return QBrush(QColor(245, 245, 245));
    }
    if (role == Qt::ToolTipRole && isPasswordColumn(index.column())) {
        return tr("口令列不可在此浏览或编辑");
    }
    return QVariant();
}

QVariant DbcfgTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (role != Qt::DisplayRole && role != Qt::ToolTipRole) {
        return QVariant();
    }
    if (orientation == Qt::Horizontal) {
        if (section < 0 || section >= m_schema.columns.size()) {
            return QVariant();
        }
        bool found = false;
        const QString label = DbcfgColumnHeader::text(m_schema.columns.at(section).name, &found);
        if (!found) {
            return tr("字段 %1").arg(section + 1);
        }
        return label;
    }
    return QVariant();
}

Qt::ItemFlags DbcfgTableModel::flags(const QModelIndex &index) const
{
    if (!index.isValid()) {
        return Qt::NoItemFlags;
    }
    Qt::ItemFlags result = Qt::ItemIsSelectable | Qt::ItemIsEnabled;
    if (!isPasswordColumn(index.column())) {
        const SchemaColumnKind kind = m_schema.columns.at(index.column()).kind;
        if (kind != SchemaColumnKind::Binary) {
            result |= Qt::ItemIsEditable;
        }
    }
    return result;
}

bool DbcfgTableModel::setData(const QModelIndex &index, const QVariant &value, int role)
{
    if (role != Qt::EditRole || !index.isValid() || isPasswordColumn(index.column())) {
        return false;
    }
    if (index.row() < 0 || index.row() >= m_rows.size()) {
        return false;
    }
    QStringList &line = m_rows[index.row()];
    while (line.size() <= index.column()) {
        line.append(QString());
    }
    line[index.column()] = value.toString();
    emit dataChanged(index, index, QVector<int>() << role);
    return true;
}

} // namespace dbcfg
} // namespace arp
