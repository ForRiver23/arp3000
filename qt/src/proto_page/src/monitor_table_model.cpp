#include "arp/proto_page/monitor_table_model.h"

#include "arp/proto_page/proto_page_ui.h"

namespace arp {
namespace proto_page {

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

QString MonitorTableModel::displayText(const MonitorRecord& record, int column) const {
    switch (column) {
    case kColTime:
        return ProtoPageUi::recordTimeText(record.time);
    case kColDirection:
        return ProtoPageUi::directionText(record.direction);
    case kColModule:
        return ProtoPageUi::moduleText(record.module);
    case kColPort:
        return ProtoPageUi::portText(record.endpoint.portId);
    case kColCategory:
        return ProtoPageUi::categoryText(record.category);
    case kColDoubleNet:
        return ProtoPageUi::dualNetValueText(record.dualNet.bDoubleNet);
    case kColAbFlag:
        return ProtoPageUi::dualNetValueText(record.dualNet.abFlag);
    case kColCard1Status:
        return ProtoPageUi::dualNetValueText(record.dualNet.card1Status);
    case kColCard2Status:
        return ProtoPageUi::dualNetValueText(record.dualNet.card2Status);
    case kColBoundNet:
        return ProtoPageUi::boundNetText(record.dualNet.boundNet);
    case kColIfOpened:
        return ProtoPageUi::dualNetValueText(record.dualNet.ifOpened);
    case kColParse:
        return ProtoPageUi::parseText(record);
    case kColHex:
        if (!record.hexText.isEmpty()) {
            return record.hexText;
        }
        return formatHexText(record.raw);
    default:
        break;
    }
    return QString();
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
        return displayText(record, column);
    }
    const bool centered = column == kColPort || (column >= kColDoubleNet && column <= kColIfOpened);
    if (role == Qt::TextAlignmentRole && centered) {
        return QVariant(Qt::AlignCenter);
    }
    return QVariant();
}

QVariant MonitorTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return QAbstractTableModel::headerData(section, orientation, role);
    }
    switch (section) {
    case kColTime:
        return tr("时间");
    case kColDirection:
        return tr("方向");
    case kColModule:
        return tr("模块");
    case kColPort:
        return tr("端口");
    case kColCategory:
        return tr("报文类别");
    case kColDoubleNet:
        return tr("A/B网");
    case kColAbFlag:
        return tr("主备标志");
    case kColCard1Status:
        return tr("A网通道");
    case kColCard2Status:
        return tr("B网通道");
    case kColBoundNet:
        return tr("端口绑定");
    case kColIfOpened:
        return tr("端口打开");
    case kColParse:
        return tr("解析");
    case kColHex:
        return tr("十六进制原文");
    default:
        break;
    }
    return QVariant();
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

void MonitorTableModel::appendRecords(const MonitorRecordList& records) {
    if (records.isEmpty()) {
        return;
    }
    const int first = records_.size();
    beginInsertRows(QModelIndex(), first, first + records.size() - 1);
    records_ += records;
    endInsertRows();
}

MonitorRecord MonitorTableModel::recordAt(int row) const {
    if (row < 0 || row >= records_.size()) {
        return makeEmptyRecord();
    }
    return records_.at(row);
}

}  // namespace proto_page
}  // namespace arp
