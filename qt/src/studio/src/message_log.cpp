#include "arp/studio/message_log.h"

#include "arp/ui/status_tone.h"

#include <QCoreApplication>

namespace arp {
namespace studio {

const int MessageLog::kMaxEntries;

namespace {

QString trLog(const char *text) {
    return QCoreApplication::translate("arp::studio::MessageLog", text);
}

}  // namespace

MessageLog::MessageLog(QObject *parent) : QAbstractTableModel(parent), m_nextSequence(1) {}

void MessageLog::append(MessageLevel level, const QString &module, const QString &text,
                        const QString &pageKey, const QString &objectKey) {
    if (m_entries.size() >= kMaxEntries) {
        beginRemoveRows(QModelIndex(), 0, 0);
        m_entries.removeFirst();
        endRemoveRows();
    }
    MessageEntry entry;
    entry.sequence = m_nextSequence++;
    entry.time = QDateTime::currentDateTime();
    entry.level = level;
    entry.module = module;
    entry.text = text;
    entry.pageKey = pageKey;
    entry.objectKey = objectKey;
    const int row = m_entries.size();
    beginInsertRows(QModelIndex(), row, row);
    m_entries.append(entry);
    endInsertRows();
    emit appended(row);
}

void MessageLog::clear() {
    beginResetModel();
    m_entries.clear();
    endResetModel();
}

const MessageEntry &MessageLog::entry(int row) const {
    static const MessageEntry kEmpty;
    if (row < 0 || row >= m_entries.size()) {
        return kEmpty;
    }
    return m_entries.at(row);
}

int MessageLog::count(MessageLevel level) const {
    int total = 0;
    for (int i = 0; i < m_entries.size(); ++i) {
        if (m_entries.at(i).level == level) {
            ++total;
        }
    }
    return total;
}

QString MessageLog::levelText(MessageLevel level) {
    switch (level) {
    case MessageLevel::Info:
        return trLog("提示");
    case MessageLevel::Warning:
        return trLog("警告");
    case MessageLevel::Error:
        return trLog("错误");
    }
    return QString();
}

int MessageLog::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : m_entries.size();
}

int MessageLog::columnCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : int(ColumnCount);
}

QVariant MessageLog::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_entries.size()) {
        return QVariant();
    }
    const MessageEntry &item = m_entries.at(index.row());
    if (role == Qt::DisplayRole) {
        switch (index.column()) {
        case ColumnSequence:
            return item.sequence;
        case ColumnTime:
            return item.time.toString(QStringLiteral("HH:mm:ss"));
        case ColumnLevel:
            return levelText(item.level);
        case ColumnModule:
            return item.module;
        case ColumnText:
            return item.text;
        default:
            return QVariant();
        }
    }
    if (role == Qt::ToolTipRole && index.column() == ColumnTime) {
        return item.time.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
    }
    if (role == Qt::ToolTipRole && index.column() == ColumnText) {
        return item.text;
    }
    /* 只给级别一列上色：警告用超下限色，错误用告警色；提示不着色。 */
    if ((role == Qt::BackgroundRole || role == Qt::ForegroundRole) &&
        index.column() == ColumnLevel && item.level != MessageLevel::Info) {
        const arp::ui::StatusTone tone = item.level == MessageLevel::Error
                                             ? arp::ui::StatusTone::Alarm
                                             : arp::ui::StatusTone::LowAlarm;
        return role == Qt::BackgroundRole ? arp::ui::StatusColors::paperBackground(tone, true)
                                          : arp::ui::StatusColors::paperForeground(tone, true);
    }
    if (role == Qt::TextAlignmentRole && index.column() == ColumnSequence) {
        return int(Qt::AlignRight | Qt::AlignVCenter);
    }
    return QVariant();
}

QVariant MessageLog::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return QVariant();
    }
    switch (section) {
    case ColumnSequence:
        return trLog("序号");
    case ColumnTime:
        return trLog("时间");
    case ColumnLevel:
        return trLog("级别");
    case ColumnModule:
        return trLog("模块");
    case ColumnText:
        return trLog("信息内容");
    default:
        return QVariant();
    }
}

}  // namespace studio
}  // namespace arp
