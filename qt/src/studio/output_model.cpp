#include "output_model.h"

#include "studio_ui.h"

#include "arp/ui/status_tone.h"

#include <QBrush>

namespace arp {
namespace studio {

namespace {

// 留最近的这么多条，早的丢掉，长时间开着也不无限增长。
const int kKeptEntries = 2000;

}  // namespace

OutputModel::OutputModel(QObject* parent)
    : QAbstractTableModel(parent),
      m_nextSerial(1) {
}

int OutputModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : m_entries.size();
}

int OutputModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : kColumnCount;
}

QVariant OutputModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() >= m_entries.size()) {
        return QVariant();
    }
    const OutputEntry& entry = m_entries.at(index.row());
    if (role == Qt::DisplayRole || role == Qt::ToolTipRole) {
        switch (index.column()) {
        case ColumnSerial:
            return entry.serial;
        case ColumnTime:
            return entry.time.toString(QStringLiteral("hh:mm:ss"));
        case ColumnLevel:
            return levelText(entry.level);
        case ColumnModule:
            return entry.module;
        case ColumnText:
            return entry.text;
        default:
            return QVariant();
        }
    }
    if (role == Qt::TextAlignmentRole && index.column() == ColumnSerial) {
        return int(Qt::AlignRight | Qt::AlignVCenter);
    }
    if ((role == Qt::BackgroundRole || role == Qt::ForegroundRole) && index.column() == ColumnLevel
        && entry.level != OutputLevel::Info) {
        const arp::ui::StatusTone tone =
            entry.level == OutputLevel::Error ? arp::ui::StatusTone::Alarm : arp::ui::StatusTone::LowAlarm;
        return QBrush(role == Qt::BackgroundRole ? arp::ui::StatusColors::background(tone, true)
                                                 : arp::ui::StatusColors::foreground(tone, true));
    }
    return QVariant();
}

QVariant OutputModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return QVariant();
    }
    switch (section) {
    case ColumnSerial:
        return StudioUi::tr("序号");
    case ColumnTime:
        return StudioUi::tr("时间");
    case ColumnLevel:
        return StudioUi::tr("级别");
    case ColumnModule:
        return StudioUi::tr("模块");
    case ColumnText:
        return StudioUi::tr("信息内容");
    default:
        return QVariant();
    }
}

void OutputModel::append(OutputLevel level, const QString& module, const QString& text, int page) {
    if (m_entries.size() >= kKeptEntries) {
        beginRemoveRows(QModelIndex(), 0, 0);
        m_entries.remove(0);
        endRemoveRows();
    }
    OutputEntry entry;
    entry.serial = m_nextSerial++;
    entry.time = QDateTime::currentDateTime();
    entry.level = level;
    entry.module = module;
    entry.text = text;
    entry.page = page;
    beginInsertRows(QModelIndex(), m_entries.size(), m_entries.size());
    m_entries.append(entry);
    endInsertRows();
}

void OutputModel::clear() {
    beginResetModel();
    m_entries.clear();
    endResetModel();
}

const OutputEntry& OutputModel::entryAt(int row) const {
    return m_entries.at(row);
}

QString OutputModel::levelText(OutputLevel level) {
    switch (level) {
    case OutputLevel::Warning:
        return StudioUi::tr("警告");
    case OutputLevel::Error:
        return StudioUi::tr("错误");
    case OutputLevel::Info:
        break;
    }
    return StudioUi::tr("提示");
}

}  // namespace studio
}  // namespace arp
