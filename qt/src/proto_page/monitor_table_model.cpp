#include "monitor_table_model.h"

#include <QStringList>

namespace arp {
namespace proto_page {
namespace {

QString columnTitle(int column) {
    switch (column) {
    case MonitorTableModel::kColTime:
        return QString::fromUtf8("时间");
    case MonitorTableModel::kColDirection:
        return QString::fromUtf8("方向");
    case MonitorTableModel::kColModule:
        return QString::fromUtf8("模块");
    case MonitorTableModel::kColDualNet:
        return QString::fromUtf8("A/B 网");
    case MonitorTableModel::kColCategory:
        return QString::fromUtf8("报文类别");
    case MonitorTableModel::kColHex:
        return QString::fromUtf8("十六进制原文");
    default:
        break;
    }
    return QString();
}

QString cellText(const MonitorRecord& record, int column) {
    switch (column) {
    case MonitorTableModel::kColTime:
        return formatRecordTime(record.time);
    case MonitorTableModel::kColDirection:
        return QString::fromUtf8(messageDirectionLabel(record.direction));
    case MonitorTableModel::kColModule:
        return QString::fromUtf8(monitorModuleLabel(record.module));
    case MonitorTableModel::kColDualNet:
        return formatDualNetColumn(record.dualNet);
    case MonitorTableModel::kColCategory:
        return QString::fromUtf8(messageCategoryLabel(record.category));
    case MonitorTableModel::kColHex:
        if (!record.hexText.isEmpty()) {
            return record.hexText;
        }
        return formatHexText(record.raw);
    default:
        break;
    }
    return QString();
}

}  // namespace

MonitorTableModel::MonitorTableModel(QObject* parent)
    : QAbstractTableModel(parent),
      records_() {
}

int MonitorTableModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return records_.size();
}

int MonitorTableModel::columnCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return kColCount;
}

QVariant MonitorTableModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid()) {
        return QVariant();
    }
    const int row = index.row();
    const int column = index.column();
    if (row < 0 || row >= records_.size() || column < 0 || column >= kColCount) {
        return QVariant();
    }
    const MonitorRecord& record = records_.at(row);
    if (role == Qt::DisplayRole || role == Qt::ToolTipRole) {
        return cellText(record, column);
    }
    if (role == Qt::TextAlignmentRole && column == kColHex) {
        return QVariant(Qt::AlignLeft | Qt::AlignVCenter);
    }
    return QVariant();
}

QVariant MonitorTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return QAbstractTableModel::headerData(section, orientation, role);
    }
    if (section < 0 || section >= kColCount) {
        return QVariant();
    }
    return columnTitle(section);
}

Qt::ItemFlags MonitorTableModel::flags(const QModelIndex& index) const {
    if (!index.isValid()) {
        return Qt::NoItemFlags;
    }
    return Qt::ItemIsSelectable | Qt::ItemIsEnabled;
}

void MonitorTableModel::replaceRecords(const MonitorRecordList& records) {
    beginResetModel();
    records_ = records;
    endResetModel();
}

void MonitorTableModel::appendRecord(const MonitorRecord& record) {
    const int row = records_.size();
    beginInsertRows(QModelIndex(), row, row);
    records_.append(record);
    endInsertRows();
}

MonitorRecord MonitorTableModel::recordAt(int row) const {
    if (row < 0 || row >= records_.size()) {
        return makeEmptyRecord();
    }
    return records_.at(row);
}

DualNetChannel MonitorTableModel::dualNetAt(int row) const {
    return recordAt(row).dualNet;
}

}  // namespace proto_page
}  // namespace arp
