#include "record_model.h"

#include "column_labels.h"
#include "field_rules.h"
#include "schema.h"
#include "store.h"

namespace arp {
namespace studio {

RecordModel::RecordModel(StudioStore* store, QObject* parent)
    : QAbstractTableModel(parent),
      m_store(store),
      m_mode(FilterNone),
      m_hideAddresses(false) {}

void RecordModel::rebuildColumns() {
    m_columnMap.clear();
    const TableDef* def = findTable(m_table);
    if (def == nullptr) {
        return;
    }
    for (int i = 0; i < def->columns.size(); ++i) {
        if (m_hideAddresses && isHiddenAddress(m_table, def->columns.at(i).name)) {
            continue;
        }
        m_columnMap.append(i);
    }
}

bool RecordModel::visible(int source) const {
    if (m_store == nullptr) {
        return false;
    }
    if (m_mode == FilterNone) {
        return true;
    }
    if (m_mode == FilterSite) {
        if (!m_selection.hasSite) {
            return true;
        }
        return m_store->cell(m_table, source, QLatin1String("SITEID")) == m_selection.siteId;
    }
    if (m_mode == FilterPoints) {
        if (m_scope.all) {
            return true;
        }
        const QString unitId = m_store->cell(m_table, source, QLatin1String("UNITID"));
        return m_scope.unitIds.contains(unitId);
    }
    if (m_table == QLatin1String("CFGSITE")) {
        if (!m_selection.hasSite) {
            return true;
        }
        return m_store->cell(m_table, source, QLatin1String("SITEID")) == m_selection.siteId;
    }
    if (m_table == QLatin1String("CFGBAY")) {
        if (m_selection.hasBay) {
            return m_store->cell(m_table, source, QLatin1String("BAYID")) == m_selection.bayId;
        }
        if (m_selection.hasSite) {
            return m_store->cell(m_table, source, QLatin1String("SITEID")) == m_selection.siteId;
        }
        return true;
    }
    if (m_table == QLatin1String("CFGEQUIP")) {
        if (m_selection.hasEquip) {
            return m_store->cell(m_table, source, QLatin1String("EQUIPID")) == m_selection.equipId;
        }
        if (m_selection.hasBay) {
            return m_store->cell(m_table, source, QLatin1String("BAYID")) == m_selection.bayId;
        }
        if (m_selection.hasSite) {
            const QString bayId = m_store->cell(m_table, source, QLatin1String("BAYID"));
            const int bays = m_store->rowCount(QLatin1String("CFGBAY"));
            for (int bay = 0; bay < bays; ++bay) {
                if (m_store->cell(QLatin1String("CFGBAY"), bay, QLatin1String("BAYID")) == bayId
                    && m_store->cell(QLatin1String("CFGBAY"), bay, QLatin1String("SITEID")) == m_selection.siteId) {
                    return true;
                }
            }
            return false;
        }
        return true;
    }
    return true;
}

void RecordModel::rebuildRows() {
    m_sourceRows.clear();
    if (m_store == nullptr) {
        return;
    }
    const int count = m_store->rowCount(m_table);
    for (int row = 0; row < count; ++row) {
        if (visible(row)) {
            m_sourceRows.append(row);
        }
    }
}

void RecordModel::setTable(const QString& table, int filterMode, bool hideAddresses) {
    beginResetModel();
    m_table = table;
    m_mode = filterMode;
    m_hideAddresses = hideAddresses;
    rebuildColumns();
    rebuildRows();
    endResetModel();
}

void RecordModel::setContext(const AssetSelection& selection, const UnitScope& scope) {
    beginResetModel();
    m_selection = selection;
    m_scope = scope;
    rebuildRows();
    endResetModel();
}

void RecordModel::refresh() {
    beginResetModel();
    rebuildRows();
    endResetModel();
}

int RecordModel::sourceRow(int visual) const {
    if (visual < 0 || visual >= m_sourceRows.size()) {
        return -1;
    }
    return m_sourceRows.at(visual);
}

int RecordModel::visualRow(int source) const {
    for (int i = 0; i < m_sourceRows.size(); ++i) {
        if (m_sourceRows.at(i) == source) {
            return i;
        }
    }
    return -1;
}

QString RecordModel::columnName(int section) const {
    const TableDef* def = findTable(m_table);
    if (def == nullptr || section < 0 || section >= m_columnMap.size()) {
        return QString();
    }
    return def->columns.at(m_columnMap.at(section)).name;
}

void RecordModel::retranslateHeaders() {
    const int count = columnCount();
    if (count > 0) {
        emit headerDataChanged(Qt::Horizontal, 0, count - 1);
    }
}

int RecordModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return m_sourceRows.size();
}

int RecordModel::columnCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return m_columnMap.size();
}

QVariant RecordModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || m_store == nullptr) {
        return QVariant();
    }
    const TableDef* def = findTable(m_table);
    if (def == nullptr) {
        return QVariant();
    }
    const int source = m_sourceRows.at(index.row());
    const int schemaColumn = m_columnMap.at(index.column());
    const ColumnDef& column = def->columns.at(schemaColumn);
    const QString stored = m_store->cell(m_table, source, schemaColumn);
    if (role == Qt::DisplayRole) {
        return presentationText(column, m_table, stored);
    }
    if (role == Qt::BackgroundRole || role == Qt::ForegroundRole) {
        const StudioTone tone = toneForCell(column.name, stored);
        if (tone == StudioTone::None) {
            return QVariant();
        }
        if (role == Qt::BackgroundRole) {
            return StudioStyle::background(tone);
        }
        return StudioStyle::foreground(tone);
    }
    if (role == Qt::TextAlignmentRole) {
        if (column.kind == ColumnKind::Number) {
            return int(Qt::AlignRight | Qt::AlignVCenter);
        }
        return int(Qt::AlignLeft | Qt::AlignVCenter);
    }
    return QVariant();
}

QVariant RecordModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (role != Qt::DisplayRole || orientation != Qt::Horizontal) {
        return QVariant();
    }
    const QString key = columnName(section);
    if (key.isEmpty()) {
        return QVariant();
    }
    return columnLabel(key);
}

Qt::ItemFlags RecordModel::flags(const QModelIndex& index) const {
    if (!index.isValid()) {
        return Qt::NoItemFlags;
    }
    return Qt::ItemIsEnabled | Qt::ItemIsSelectable;
}

}  // namespace studio
}  // namespace arp

