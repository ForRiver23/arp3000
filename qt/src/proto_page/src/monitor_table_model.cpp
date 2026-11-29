#include "arp/proto_page/monitor_table_model.h"

#include "arp/proto_page/port_directory.h"
#include "arp/proto_page/proto_page_ui.h"
#include "arp/ui/icons.h"
#include "arp/ui/status_tone.h"

#include <QBrush>
#include <QGuiApplication>

namespace arp {
namespace proto_page {
namespace {

// 模块和双网通道六项缺省隐藏；需要时表头右键勾出来。答复后只改这里。
const bool kDualNetShownByDefault = false;

}  // namespace

MonitorTableModel::MonitorTableModel(QObject *parent)
    : QAbstractTableModel(parent), m_directory(nullptr) {}

int MonitorTableModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : m_records.size();
}

int MonitorTableModel::columnCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : kColCount;
}

bool MonitorTableModel::hiddenByDefault(int column) {
    return column >= kColModule && column < kColCount && !kDualNetShownByDefault;
}

bool MonitorTableModel::startsNewDay(int row) const {
    if (row == 0) {
        return true;
    }
    return m_records.at(row).time.toLocalTime().date() !=
           m_records.at(row - 1).time.toLocalTime().date();
}

QString MonitorTableModel::displayText(int row, int column) const {
    if (row < 0 || row >= m_records.size()) {
        return QString();
    }
    const MonitorRecord &record = m_records.at(row);
    switch (column) {
    case kColTime:
        return startsNewDay(row) ? ProtoPageUi::recordDayTimeText(record.time)
                                 : ProtoPageUi::recordTimeText(record.time);
    case kColDirection:
        return ProtoPageUi::directionMark(record.direction);
    case kColPort:
        return ProtoPageUi::recordPortText(record, m_directory);
    case kColCategory:
        return ProtoPageUi::categoryText(record.category);
    case kColParse:
        return ProtoPageUi::parseText(record);
    case kColLength:
        return QString::number(record.raw.size());
    case kColModule:
        return ProtoPageUi::moduleText(record.module);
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
    default:
        break;
    }
    return QString();
}

QVariant MonitorTableModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_records.size() || index.column() >= kColCount) {
        return QVariant();
    }
    const MonitorRecord &record = m_records.at(index.row());
    const int column = index.column();
    const bool failed = ProtoPageUi::parseFailed(record);
    switch (role) {
        case Qt::DisplayRole:
            return displayText(index.row(), column);
        case Qt::ToolTipRole:
            // 端口列悬停写端口挂在哪里（节点、板卡、端口名）。
            if (column == kColPort && hasPort(record.endpoint.portId)) {
                return ProtoPageUi::portPlaceText(record.endpoint.portId, m_directory);
            }
            return displayText(index.row(), column);
        case Qt::ForegroundRole:
            if (column == kColDirection) {
                return QBrush(ProtoPageUi::directionColor(record.direction));
            }
            break;
        case Qt::BackgroundRole:
            if (failed) {
                return QBrush(ui::StatusColors::background(QGuiApplication::palette(),
                                                           ui::StatusTone::LowAlarm, true));
            }
            break;
        case Qt::DecorationRole:
            if (failed && column == kColLength) {
                return ui::Icons::icon(ui::IconKind::Alarm);
            }
            break;
        case Qt::TextAlignmentRole:
            if (column == kColLength) {
                return QVariant(Qt::AlignRight | Qt::AlignVCenter);
            }
            if (column >= kColDoubleNet) {
                return QVariant(Qt::AlignCenter);
            }
            break;
        default:
            break;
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
    case kColPort:
        return tr("端口");
    case kColCategory:
        return tr("类别");
    case kColParse:
        return tr("解析");
    case kColLength:
        return tr("长度");
    case kColModule:
        return tr("模块");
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
    default:
        break;
    }
    return QVariant();
}

Qt::ItemFlags MonitorTableModel::flags(const QModelIndex &index) const {
    return index.isValid() ? Qt::ItemIsSelectable | Qt::ItemIsEnabled : Qt::NoItemFlags;
}

void MonitorTableModel::setPortDirectory(const PortDirectory *directory) {
    m_directory = directory;
    if (!m_records.isEmpty()) {
        emit dataChanged(index(0, kColPort), index(m_records.size() - 1, kColPort));
    }
}

void MonitorTableModel::replaceRecords(const MonitorRecordList &records) {
    beginResetModel();
    m_records = records;
    endResetModel();
}

void MonitorTableModel::appendRecords(const MonitorRecordList &records) {
    if (records.isEmpty()) {
        return;
    }
    const int first = m_records.size();
    beginInsertRows(QModelIndex(), first, first + records.size() - 1);
    m_records += records;
    endInsertRows();
}

MonitorRecord MonitorTableModel::recordAt(int row) const {
    if (row < 0 || row >= m_records.size()) {
        return makeEmptyRecord();
    }
    return m_records.at(row);
}

const MonitorRecordList &MonitorTableModel::records() const { return m_records; }

}  // namespace proto_page
}  // namespace arp
