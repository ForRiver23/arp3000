#include "realtime_table_model.h"

#include "memory_store.h"
#include "realtime_style.h"

#include <QBrush>
#include <QColor>

namespace arp {

namespace {

QString formatReal(double value)
{
    QString text = QString::number(value, 'f', 3);
    while (text.contains(QLatin1Char('.')) && (text.endsWith(QLatin1Char('0')) || text.endsWith(QLatin1Char('.')))) {
        const bool decimal = text.endsWith(QLatin1Char('.'));
        text.chop(1);
        if (decimal) {
            break;
        }
    }
    return text;
}

bool tintColumn(TableKind kind, const char *name)
{
    if (kind == TableKind::Analog) {
        return qstrcmp(name, "REALVALUE") == 0 || qstrcmp(name, "BREAKLIMIT") == 0;
    }
    if (kind == TableKind::BreakLimit) {
        return qstrcmp(name, "EVENTNAME") == 0
            || qstrcmp(name, "BREAKVALUE") == 0
            || qstrcmp(name, "RECOVERD") == 0
            || qstrcmp(name, "FLAGACK") == 0;
    }
    return false;
}

} // namespace

RealtimeTableModel::RealtimeTableModel(MemoryStore *store, TableKind kind, QObject *parent)
    : QAbstractTableModel(parent),
      store_(store),
      kind_(kind)
{
}

int RealtimeTableModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid() || store_ == 0) {
        return 0;
    }
    return store_->rowCount(kind_);
}

int RealtimeTableModel::columnCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return tableSpec(kind_).columnCount;
}

QVariant RealtimeTableModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || store_ == 0) {
        return QVariant();
    }
    const int row = index.row();
    const int column = index.column();
    if (row < 0 || column < 0 || row >= rowCount() || column >= columnCount()) {
        return QVariant();
    }

    const QVariant raw = store_->cell(kind_, row, column);
    if (role == Qt::UserRole) {
        return raw;
    }
    if (role == Qt::DisplayRole || role == Qt::ToolTipRole) {
        const QString text = displayText(row, column);
        return text;
    }
    if (role == Qt::TextAlignmentRole) {
        const ColumnKind kind = tableSpec(kind_).columns[column].kind;
        if (kind == ColumnKind::Integer || kind == ColumnKind::Real) {
            return int(Qt::AlignRight | Qt::AlignVCenter);
        }
        return int(Qt::AlignLeft | Qt::AlignVCenter);
    }
    if (role == Qt::BackgroundRole || role == Qt::ForegroundRole) {
        if (!tintColumn(kind_, tableSpec(kind_).columns[column].name)) {
            return QVariant();
        }
        const bool alarm = tintAlarm(row);
        if (role == Qt::BackgroundRole) {
            return QBrush(alarm ? realtimeAlarmBackground() : realtimeNormalBackground());
        }
        return QBrush(alarm ? realtimeAlarmForeground() : realtimeNormalForeground());
    }
    return QVariant();
}

QVariant RealtimeTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation == Qt::Vertical) {
        if (role == Qt::DisplayRole) {
            return section + 1;
        }
        return QVariant();
    }
    if (section < 0 || section >= columnCount()) {
        return QVariant();
    }
    const ColumnSpec &field = tableSpec(kind_).columns[section];
    if (role == Qt::DisplayRole) {
        return tr(field.header);
    }
    if (role == Qt::ToolTipRole || role == Qt::UserRole) {
        return QString::fromLatin1(field.name);
    }
    return QVariant();
}

Qt::ItemFlags RealtimeTableModel::flags(const QModelIndex &index) const
{
    if (!index.isValid()) {
        return Qt::NoItemFlags;
    }
    return Qt::ItemIsEnabled | Qt::ItemIsSelectable;
}

void RealtimeTableModel::onRowUpdated(int tableKind, int row)
{
    if (tableKind != static_cast<int>(kind_)) {
        return;
    }
    if (row < 0 || row >= rowCount() || columnCount() <= 0) {
        return;
    }
    emit dataChanged(index(row, 0), index(row, columnCount() - 1));
}

QString RealtimeTableModel::displayText(int row, int column) const
{
    const ColumnSpec &field = tableSpec(kind_).columns[column];
    const QVariant value = store_->cell(kind_, row, column);
    if (field.kind == ColumnKind::Blob) {
        const QByteArray bytes = value.toByteArray();
        if (bytes.isEmpty()) {
            return tr("未配置");
        }
        return tr("已配置（%1 字节）").arg(bytes.size());
    }
    if (field.kind == ColumnKind::Time) {
        const QDateTime time = value.toDateTime();
        if (!time.isValid()) {
            return QString();
        }
        return time.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    }
    if (field.kind == ColumnKind::Real) {
        return formatReal(value.toDouble());
    }
    if (field.kind == ColumnKind::Text) {
        return value.toString();
    }
    const qint64 number = value.toLongLong();
    if (qstrcmp(field.name, "FLAGACK") == 0) {
        if (number == 0) {
            return tr("未确认");
        }
        if (number == 1) {
            return tr("已确认");
        }
    }
    if (qstrcmp(field.name, "RECOVERD") == 0) {
        if (number == 0) {
            return tr("未恢复");
        }
        if (number == 1) {
            return tr("已恢复");
        }
    }
    return QString::number(number);
}

bool RealtimeTableModel::tintAlarm(int row) const
{
    if (kind_ == TableKind::Analog) {
        return store_->cellByName(kind_, row, "BREAKLIMIT").toLongLong() != 0;
    }
    if (kind_ == TableKind::BreakLimit) {
        return store_->cellByName(kind_, row, "RECOVERD").toLongLong() == 0;
    }
    return false;
}

} // namespace arp
