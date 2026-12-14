#include "binding_model.h"

namespace arp {
namespace realtime {

namespace {

const int kBindingColumns = 4;

} // namespace

BindingModel::BindingModel(MemoryStore *store, QObject *parent)
    : QAbstractTableModel(parent),
      store_(store),
      rows_(signalBindings(store))
{
    if (store_ != 0) {
        connect(store_, &MemoryStore::tableReset, this, &BindingModel::onTableReset);
    }
}

void BindingModel::onTableReset(int tableKind)
{
    // 信号绑定只来自遥测、遥信、遥脉的 CALCID，忽略越限记录等表重置，避免越限刷新每秒重扫三张大点表。
    const TableKind kind = static_cast<TableKind>(tableKind);
    if (kind != TableKind::Analog && kind != TableKind::Digital && kind != TableKind::Power) {
        return;
    }
    reload();
}

// 点表整表换过（配置库装入），绑定按新的 CALCID 重新列。
void BindingModel::reload()
{
    beginResetModel();
    rows_ = signalBindings(store_);
    endResetModel();
}

int BindingModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return rows_.size();
}

int BindingModel::columnCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return kBindingColumns;
}

QVariant BindingModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= rows_.size()) {
        return QVariant();
    }
    const SignalBinding &row = rows_.at(index.row());
    if (role == Qt::DisplayRole) {
        switch (index.column()) {
        case 0:
            return tableTitle(row.tableName);
        case 1:
            return QString::number(row.signalId);
        case 2:
            return row.signalName;
        case 3:
            return QString::number(row.calcId);
        default:
            break;
        }
    }
    if (role == Qt::ToolTipRole) {
        // 提示用业务名称，不出现表名和列名。
        switch (index.column()) {
        case 0:
            return tableTitle(row.tableName);
        case 1:
            return tr("信号标识");
        case 2:
            return tr("信号名称");
        case 3:
            return tr("计算公式标识");
        default:
            break;
        }
    }
    if (role == Qt::UserRole) {
        switch (index.column()) {
        case 0:
            return row.tableName;
        case 1:
            return row.idColumn;
        case 2:
            return row.nameColumn;
        case 3:
            return QStringLiteral("CALCID");
        default:
            break;
        }
    }
    if (role == Qt::TextAlignmentRole) {
        if (index.column() == 1 || index.column() == 3) {
            return int(Qt::AlignRight | Qt::AlignVCenter);
        }
        return int(Qt::AlignLeft | Qt::AlignVCenter);
    }
    return QVariant();
}

QVariant BindingModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation == Qt::Vertical) {
        if (role == Qt::DisplayRole) {
            return section + 1;
        }
        return QVariant();
    }
    if (role != Qt::DisplayRole && role != Qt::ToolTipRole) {
        return QVariant();
    }
    switch (section) {
    case 0:
        return role == Qt::DisplayRole ? tr("信号类别") : tr("信号所属的类别");
    case 1:
        return role == Qt::DisplayRole ? tr("信号标识") : tr("该表的信号标识");
    case 2:
        return role == Qt::DisplayRole ? tr("信号名称") : tr("该表的信号名称");
    case 3:
        return role == Qt::DisplayRole ? tr("计算公式标识") : QStringLiteral("CALCID");
    default:
        break;
    }
    return QVariant();
}

Qt::ItemFlags BindingModel::flags(const QModelIndex &index) const
{
    if (!index.isValid()) {
        return Qt::NoItemFlags;
    }
    return Qt::ItemIsEnabled | Qt::ItemIsSelectable;
}

QString BindingModel::tableTitle(const QString &tableName) const
{
    if (tableName == QLatin1String("RTANALOG")) {
        return tr("遥测");
    }
    if (tableName == QLatin1String("RTDIGITAL")) {
        return tr("遥信");
    }
    if (tableName == QLatin1String("RTPOWER")) {
        return tr("遥脉");
    }
    return tableName;
}

} // namespace realtime
} // namespace arp
