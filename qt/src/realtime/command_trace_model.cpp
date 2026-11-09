#include "command_trace_model.h"

#include "memory_store.h"

namespace arp {

namespace {

const int kTraceColumns = 6;

} // namespace

CommandTraceModel::CommandTraceModel(MemoryStore *store, QObject *parent)
    : QAbstractTableModel(parent),
      store_(store),
      rows_(store == 0 ? 0 : store->commandTraceCount())
{
}

int CommandTraceModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return rows_;
}

int CommandTraceModel::columnCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return kTraceColumns;
}

QVariant CommandTraceModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || store_ == 0 || index.row() < 0 || index.row() >= store_->commandTraceCount()) {
        return QVariant();
    }
    const CommandTraceRow row = store_->commandTraceAt(index.row());
    if (role == Qt::DisplayRole || role == Qt::ToolTipRole) {
        switch (index.column()) {
        case 0:
            return QString::number(row.CTRLSIGNALID);
        case 1:
            return row.CTRLSIGNALNAME;
        case 2:
            return row.actionText;
        case 3:
            return stepText(static_cast<int>(row.step));
        case 4:
            return row.CURRENTTIMETAG.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        case 5:
            return row.inQueue ? tr("在队列中") : tr("已出队，未执行");
        default:
            break;
        }
    }
    if (role == Qt::UserRole) {
        switch (index.column()) {
        case 0:
            return QStringLiteral("CTRLSIGNALID");
        case 1:
            return QStringLiteral("CTRLSIGNALNAME");
        case 3:
            return int(static_cast<int>(row.step));
        case 5:
            return row.inQueue;
        default:
            break;
        }
    }
    if (role == Qt::TextAlignmentRole && index.column() == 0) {
        return int(Qt::AlignRight | Qt::AlignVCenter);
    }
    return QVariant();
}

QVariant CommandTraceModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation == Qt::Vertical) {
        if (role == Qt::DisplayRole) {
            return section + 1;
        }
        return QVariant();
    }
    if (role != Qt::DisplayRole) {
        return QVariant();
    }
    switch (section) {
    case 0:
        return tr("遥控标识");
    case 1:
        return tr("遥控名称");
    case 2:
        return tr("操作");
    case 3:
        return tr("步骤");
    case 4:
        return tr("时间");
    case 5:
        return tr("队列状态");
    default:
        break;
    }
    return QVariant();
}

Qt::ItemFlags CommandTraceModel::flags(const QModelIndex &index) const
{
    if (!index.isValid()) {
        return Qt::NoItemFlags;
    }
    return Qt::ItemIsEnabled | Qt::ItemIsSelectable;
}

void CommandTraceModel::onChanged()
{
    const int count = store_ == 0 ? 0 : store_->commandTraceCount();
    if (count != rows_) {
        beginResetModel();
        rows_ = count;
        endResetModel();
        return;
    }
    if (count > 0) {
        emit dataChanged(index(0, 0), index(count - 1, columnCount() - 1));
    }
}

QString CommandTraceModel::stepText(int step) const
{
    switch (step) {
    case static_cast<int>(CommandStep::Select):
        return tr("选择");
    case static_cast<int>(CommandStep::Execute):
        return tr("执行");
    case static_cast<int>(CommandStep::Cancel):
        return tr("撤销");
    default:
        break;
    }
    return QString::number(step);
}

} // namespace arp
