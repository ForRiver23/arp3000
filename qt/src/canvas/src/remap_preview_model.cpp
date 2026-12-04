#include "arp/canvas/remap_preview_model.h"

#include "arp/ui/status_tone.h"

#include <QBrush>

namespace arp {
namespace canvas {

namespace {

const int kColumnCount = 6;

}  // namespace

RemapPreviewModel::RemapPreviewModel(QObject *parent) : QAbstractTableModel(parent) {}

void RemapPreviewModel::setRows(const QList<SameModelRemapRow> &rows) {
    beginResetModel();
    m_rows = rows;
    endResetModel();
}

int RemapPreviewModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : m_rows.size();
}

int RemapPreviewModel::columnCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : kColumnCount;
}

QVariant RemapPreviewModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid()) {
        return QVariant();
    }
    const SameModelRemapRow &row = m_rows.at(index.row());
    if (role == Qt::ForegroundRole && !row.ok) {
        // 对不上的点用状态色里的告警红（白底上的字色），同状态行。
        return QBrush(arp::ui::StatusColors::paperForeground(arp::ui::StatusTone::Alarm, true));
    }
    if (role != Qt::DisplayRole) {
        return QVariant();
    }
    switch (index.column()) {
    case 0:
        return row.elementLabel;
    case 1:
        if (row.tableName == QLatin1String("RTANALOG")) {
            return tr("遥测");
        }
        if (row.tableName == QLatin1String("RTDIGITAL")) {
            return tr("遥信");
        }
        if (row.tableName == QLatin1String("RTCONTROL")) {
            return tr("遥控");
        }
        if (row.tableName == QLatin1String("RTPOWER")) {
            return tr("遥脉");
        }
        if (row.tableName == QLatin1String("ARPSET")) {
            return tr("遥设");
        }
        return row.tableName;
    case 2:
        return row.sourceSignalId;
    case 3:
        return row.ok ? QVariant::fromValue(row.targetSignalId) : QVariant();
    case 4:
        return row.targetPointId;
    case 5:
        return row.ok ? tr("正常") : row.errorText;
    default:
        break;
    }
    return QVariant();
}

QVariant RemapPreviewModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return QVariant();
    }
    switch (section) {
    case 0:
        return tr("图元");
    case 1:
        return tr("信号类型");
    case 2:
        return tr("源信号号");
    case 3:
        return tr("目标信号号");
    case 4:
        return tr("点号");
    case 5:
        return tr("状态");
    default:
        break;
    }
    return QVariant();
}

}  // namespace canvas
}  // namespace arp
