#include "monitor_table_model.h"

#include "proto_page_ui.h"

#include <QApplication>
#include <QFontMetrics>
#include <QSize>
#include <QStringList>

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
    case kColDualNet:
        return ProtoPageUi::dualNetColumnText(record.dualNet);
    case kColCategory:
        return ProtoPageUi::categoryText(record.category);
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

QSize dualNetCellSize(const QString& text) {
    const QFontMetrics metrics(QApplication::font());
    int tokenWidth = metrics.horizontalAdvance(QString::fromUtf8("端口打开=00"));
    const QStringList parts = text.split(QLatin1Char(' '));
    for (int i = 0; i < parts.size(); ++i) {
        const int partWidth = metrics.horizontalAdvance(parts.at(i));
        if (partWidth > tokenWidth) {
            tokenWidth = partWidth;
        }
    }
    const int textWidth = tokenWidth * 2 + metrics.averageCharWidth() * 2;
    const int hintWidth = textWidth + 40;
    const QRect bounds = metrics.boundingRect(0,
                                             0,
                                             textWidth,
                                             4000,
                                             Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap,
                                             text);
    int height = bounds.height() + 20;
    const int minHeight = metrics.lineSpacing() + 10;
    if (height < minHeight) {
        height = minHeight;
    }
    return QSize(hintWidth, height);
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
    if (role == Qt::SizeHintRole && column == kColDualNet) {
        return dualNetCellSize(displayText(record, column));
    }
    if (role == Qt::TextAlignmentRole && column == kColDualNet) {
        return QVariant(Qt::AlignLeft | Qt::AlignTop);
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
    switch (section) {
    case kColTime:
        return tr("时间");
    case kColDirection:
        return tr("方向");
    case kColModule:
        return tr("模块");
    case kColDualNet:
        return tr("A/B 网");
    case kColCategory:
        return tr("报文类别");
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
