#include "alarm_model.h"

#include <QColor>
#include <QCoreApplication>
#include <QSet>

#include <algorithm>

namespace arp {
namespace client {

namespace {

QString trAlarm(const char *text)
{
    return QCoreApplication::translate("arp::client::AlarmModel", text);
}

// 未确认行的文字色（暗金），已确认行为黑，与示例一致（docs/ui/alarm-window.md 第 1 节）。
const QColor kUnackedText(184, 134, 11);
const QColor kAckedText(0, 0, 0);

} // namespace

AlarmCategory alarmCategoryAt(int index)
{
    if (index < 0 || index >= kAlarmCategoryCount) {
        return AlarmCategory::Overview;
    }
    return static_cast<AlarmCategory>(index);
}

QString alarmCategoryTitle(AlarmCategory category)
{
    switch (category) {
    case AlarmCategory::Overview:
        return trAlarm("总览");
    case AlarmCategory::Cos:
        return QStringLiteral("COS");
    case AlarmCategory::Soe:
        return QStringLiteral("SOE");
    case AlarmCategory::Operation:
        return trAlarm("操作记录");
    case AlarmCategory::Protection:
        return trAlarm("保护事件");
    case AlarmCategory::Vqc:
        return QStringLiteral("VQC");
    case AlarmCategory::Wufang:
        return trAlarm("五防");
    case AlarmCategory::SystemComm:
        return trAlarm("系统通讯");
    case AlarmCategory::OverLimit:
        return trAlarm("越限告警");
    case AlarmCategory::Forecast:
        return trAlarm("预告");
    case AlarmCategory::Notice:
        return trAlarm("告知");
    case AlarmCategory::Accident:
        return trAlarm("事故");
    }
    return QString();
}

QString alarmCategoryKind(AlarmCategory category)
{
    switch (category) {
    case AlarmCategory::Cos:
        return trAlarm("遥信变位");
    case AlarmCategory::Soe:
        return trAlarm("SOE 事件");
    case AlarmCategory::Operation:
        return trAlarm("操作记录");
    case AlarmCategory::Protection:
        return trAlarm("保护事件");
    case AlarmCategory::Vqc:
        return trAlarm("VQC 事件");
    case AlarmCategory::Wufang:
        return trAlarm("五防事件");
    case AlarmCategory::SystemComm:
        return trAlarm("系统事件");
    case AlarmCategory::OverLimit:
        return trAlarm("越限告警");
    case AlarmCategory::Forecast:
        return trAlarm("预告信号");
    case AlarmCategory::Notice:
        return trAlarm("告知信号");
    case AlarmCategory::Accident:
        return trAlarm("事故信号");
    case AlarmCategory::Overview:
        break;
    }
    return QString();
}

AlarmModel::AlarmModel(QObject *parent)
    : QAbstractTableModel(parent),
      m_filter(AlarmCategory::Overview),
      m_paused(false),
      m_sortColumn(ColTime),
      m_sortOrder(Qt::DescendingOrder),
      m_nextId(1),
      m_maxEvents(kDefaultMaxEvents)
{
}

int AlarmModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_visible.size();
}

int AlarmModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : ColCount;
}

QString AlarmModel::timeText(const QDateTime &time)
{
    return time.toString(QStringLiteral("yyyy-MM-dd hh:mm:ss:zzz"));
}

QVariant AlarmModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_visible.size()) {
        return QVariant();
    }
    const AlarmEvent &event = m_all.at(m_visible.at(index.row()));
    if (role == Qt::ForegroundRole) {
        return event.acked ? kAckedText : kUnackedText;
    }
    if (role == Qt::TextAlignmentRole) {
        return index.column() == ColState ? int(Qt::AlignCenter) : int(Qt::AlignLeft | Qt::AlignVCenter);
    }
    if (role != Qt::DisplayRole) {
        return QVariant();
    }
    switch (index.column()) {
    case ColState:
        return event.acked ? QStringLiteral("✓") : QString();
    case ColTime:
        return timeText(event.time);
    case ColSite:
        return event.siteName;
    case ColBay:
        return event.bayName;
    case ColText:
        return event.text;
    case ColKind:
        return alarmCategoryKind(event.category);
    default:
        break;
    }
    return QVariant();
}

QVariant AlarmModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return QVariant();
    }
    switch (section) {
    case ColState:
        return trAlarm("状态");
    case ColTime:
        return trAlarm("时间");
    case ColSite:
        return trAlarm("厂站名");
    case ColBay:
        return trAlarm("间隔名");
    case ColText:
        return trAlarm("信息");
    case ColKind:
        return trAlarm("类别");
    default:
        break;
    }
    return QVariant();
}

void AlarmModel::sort(int column, Qt::SortOrder order)
{
    m_sortColumn = column;
    m_sortOrder = order;
    beginResetModel();
    rebuildVisible();
    endResetModel();
}

void AlarmModel::addEvent(AlarmEvent event)
{
    QList<AlarmEvent> batch;
    batch.append(event);
    addEvents(batch);
}

void AlarmModel::addEvents(const QList<AlarmEvent> &events)
{
    if (events.isEmpty()) {
        return;
    }
    if (m_paused) {
        m_pending.reserve(m_pending.size() + events.size());
        for (int i = 0; i < events.size(); ++i) {
            AlarmEvent event = events.at(i);
            /* 调用方给了 id 就保留（告警流用表的 LOCALID 派生，便于确认时找回），没给才由模型编号。 */
            if (event.id == 0) {
                event.id = m_nextId++;
            } else if (event.id >= m_nextId) {
                m_nextId = event.id + 1;
            }
            m_pending.append(event);
        }
        trimToLimit(&m_pending);
        emit countsChanged();
        return;
    }
    beginResetModel();
    m_all.reserve(m_all.size() + events.size());
    for (int i = 0; i < events.size(); ++i) {
        AlarmEvent event = events.at(i);
        if (event.id == 0) {
            event.id = m_nextId++;
        } else if (event.id >= m_nextId) {
            m_nextId = event.id + 1;
        }
        m_all.append(event);
    }
    trimToLimit(&m_all);
    rebuildVisible();
    endResetModel();
    emit countsChanged();
}

void AlarmModel::setMaxEvents(int maxEvents)
{
    m_maxEvents = qMax(1, maxEvents);
    if (m_all.size() > m_maxEvents) {
        beginResetModel();
        trimToLimit(&m_all);
        rebuildVisible();
        endResetModel();
        emit countsChanged();
    }
    trimToLimit(&m_pending);
}

void AlarmModel::trimToLimit(QList<AlarmEvent> *list) const
{
    if (list == nullptr || list->size() <= m_maxEvents) {
        return;
    }
    const int excess = list->size() - m_maxEvents;
    int ackedToDrop = 0;
    for (int i = 0; i < list->size() && ackedToDrop < excess; ++i) {
        if (list->at(i).acked) {
            ++ackedToDrop;
        }
    }
    int unackedToDrop = excess - ackedToDrop;
    QList<AlarmEvent> kept;
    kept.reserve(m_maxEvents);
    for (int i = 0; i < list->size(); ++i) {
        const AlarmEvent &event = list->at(i);
        if (event.acked && ackedToDrop > 0) {
            --ackedToDrop;
            continue;
        }
        if (!event.acked && unackedToDrop > 0) {
            --unackedToDrop;
            continue;
        }
        kept.append(event);
    }
    *list = kept;
}

void AlarmModel::clear()
{
    beginResetModel();
    m_all.clear();
    m_pending.clear();
    m_visible.clear();
    m_nextId = 1;
    endResetModel();
    emit countsChanged();
}

void AlarmModel::setPaused(bool paused)
{
    if (m_paused == paused) {
        return;
    }
    m_paused = paused;
    if (!paused && !m_pending.isEmpty()) {
        beginResetModel();
        m_all.append(m_pending);
        m_pending.clear();
        trimToLimit(&m_all);
        rebuildVisible();
        endResetModel();
    }
    emit countsChanged();
}

void AlarmModel::setFilter(AlarmCategory category)
{
    beginResetModel();
    m_filter = category;
    rebuildVisible();
    endResetModel();
    emit countsChanged();
}

int AlarmModel::rowOfId(qint64 id) const
{
    for (int row = 0; row < m_visible.size(); ++row) {
        if (m_all.at(m_visible.at(row)).id == id) {
            return row;
        }
    }
    return -1;
}

qint64 AlarmModel::idAtRow(int row) const
{
    if (row < 0 || row >= m_visible.size()) {
        return 0;
    }
    return m_all.at(m_visible.at(row)).id;
}

void AlarmModel::ackRow(int row)
{
    if (row < 0 || row >= m_visible.size()) {
        return;
    }
    AlarmEvent &event = m_all[m_visible.at(row)];
    if (event.acked) {
        return;
    }
    event.acked = true;
    emit dataChanged(index(row, 0), index(row, ColCount - 1));
    emit countsChanged();
}

QList<qint64> AlarmModel::ackSignals(const QList<qint64> &signalIds) {
    QList<qint64> acked;
    QList<AlarmEvent> *lists[] = {&m_all, &m_pending};
    for (int l = 0; l < 2; ++l) {
        for (int i = 0; i < lists[l]->size(); ++i) {
            AlarmEvent &event = (*lists[l])[i];
            if (!event.acked && event.signalId > 0 && signalIds.contains(event.signalId)) {
                event.acked = true;
                acked.append(event.id);
            }
        }
    }
    if (!acked.isEmpty()) {
        if (!m_visible.isEmpty()) {
            emit dataChanged(index(0, 0), index(m_visible.size() - 1, ColCount - 1));
        }
        emit countsChanged();
    }
    return acked;
}

QList<qint64> AlarmModel::ackAll(bool signalsOnly) {
    QList<qint64> acked;
    QList<AlarmEvent> *lists[] = {&m_all, &m_pending};
    for (int l = 0; l < 2; ++l) {
        for (int i = 0; i < lists[l]->size(); ++i) {
            AlarmEvent &event = (*lists[l])[i];
            if (!event.acked && (!signalsOnly || event.signalId > 0)) {
                event.acked = true;
                acked.append(event.id);
            }
        }
    }
    if (!acked.isEmpty()) {
        if (!m_visible.isEmpty()) {
            emit dataChanged(index(0, 0), index(m_visible.size() - 1, ColCount - 1));
        }
        emit countsChanged();
    }
    return acked;
}

QList<qint64> AlarmModel::unackedIds(bool signalsOnly) const {
    QList<qint64> ids;
    const QList<AlarmEvent> *lists[] = {&m_all, &m_pending};
    for (int l = 0; l < 2; ++l) {
        for (int i = 0; i < lists[l]->size(); ++i) {
            const AlarmEvent &event = lists[l]->at(i);
            if (!event.acked && (!signalsOnly || event.signalId > 0)) {
                ids.append(event.id);
            }
        }
    }
    return ids;
}

QList<AlarmEvent> AlarmModel::unackedOfSignals(const QList<qint64> &signalIds) const {
    QList<AlarmEvent> found;
    const QList<AlarmEvent> *lists[] = {&m_all, &m_pending};
    for (int l = 0; l < 2; ++l) {
        for (int i = 0; i < lists[l]->size(); ++i) {
            const AlarmEvent &event = lists[l]->at(i);
            if (!event.acked && event.signalId > 0 && signalIds.contains(event.signalId)) {
                found.append(event);
            }
        }
    }
    std::sort(found.begin(), found.end(),
              [](const AlarmEvent &a, const AlarmEvent &b) { return a.time < b.time; });
    return found;
}

void AlarmModel::ackAllVisible()
{
    bool changed = false;
    for (int i = 0; i < m_visible.size(); ++i) {
        AlarmEvent &event = m_all[m_visible.at(i)];
        if (!event.acked) {
            event.acked = true;
            changed = true;
        }
    }
    if (changed && !m_visible.isEmpty()) {
        emit dataChanged(index(0, 0), index(m_visible.size() - 1, ColCount - 1));
        emit countsChanged();
    }
}

void AlarmModel::ackIds(const QList<qint64> &ids)
{
    QSet<qint64> wanted;
    for (int i = 0; i < ids.size(); ++i) {
        wanted.insert(ids.at(i));
    }
    bool changed = false;
    QList<AlarmEvent> *lists[] = {&m_all, &m_pending};
    for (int l = 0; l < 2; ++l) {
        for (int i = 0; i < lists[l]->size(); ++i) {
            AlarmEvent &event = (*lists[l])[i];
            if (!event.acked && wanted.contains(event.id)) {
                event.acked = true;
                changed = true;
            }
        }
    }
    if (changed) {
        if (!m_visible.isEmpty()) {
            emit dataChanged(index(0, 0), index(m_visible.size() - 1, ColCount - 1));
        }
        emit countsChanged();
    }
}

bool AlarmModel::matches(const AlarmEvent &event, AlarmCategory category) const
{
    return category == AlarmCategory::Overview || event.category == category;
}

int AlarmModel::unackedCount(AlarmCategory category) const
{
    int n = 0;
    for (int i = 0; i < m_all.size(); ++i) {
        if (!m_all.at(i).acked && matches(m_all.at(i), category)) {
            ++n;
        }
    }
    for (int i = 0; i < m_pending.size(); ++i) {
        if (!m_pending.at(i).acked && matches(m_pending.at(i), category)) {
            ++n;
        }
    }
    return n;
}

int AlarmModel::ackedCount(AlarmCategory category) const
{
    int n = 0;
    for (int i = 0; i < m_all.size(); ++i) {
        if (m_all.at(i).acked && matches(m_all.at(i), category)) {
            ++n;
        }
    }
    return n;
}

QList<AlarmEvent> AlarmModel::visibleEvents() const
{
    QList<AlarmEvent> out;
    for (int i = 0; i < m_visible.size(); ++i) {
        out.append(m_all.at(m_visible.at(i)));
    }
    return out;
}

void AlarmModel::rebuildVisible()
{
    m_visible.clear();
    for (int i = 0; i < m_all.size(); ++i) {
        if (matches(m_all.at(i), m_filter)) {
            m_visible.append(i);
        }
    }
    const QList<AlarmEvent> &all = m_all;
    const int column = m_sortColumn;
    // 严格弱序：按列比较，相同时按时间、再按序号，保证顺序稳定。
    auto less = [&all, column](int a, int b) {
        const AlarmEvent &x = all.at(a);
        const AlarmEvent &y = all.at(b);
        switch (column) {
        case ColState:
            if (x.acked != y.acked) {
                return x.acked < y.acked;
            }
            break;
        case ColSite:
            if (x.siteName != y.siteName) {
                return x.siteName < y.siteName;
            }
            break;
        case ColBay:
            if (x.bayName != y.bayName) {
                return x.bayName < y.bayName;
            }
            break;
        case ColText:
            if (x.text != y.text) {
                return x.text < y.text;
            }
            break;
        case ColKind:
            if (x.category != y.category) {
                return static_cast<int>(x.category) < static_cast<int>(y.category);
            }
            break;
        default:
            break;
        }
        if (x.time != y.time) {
            return x.time < y.time;
        }
        return x.id < y.id;
    };
    if (m_sortOrder == Qt::DescendingOrder) {
        std::stable_sort(m_visible.begin(), m_visible.end(), [&less](int a, int b) { return less(b, a); });
    } else {
        std::stable_sort(m_visible.begin(), m_visible.end(), less);
    }
}

} // namespace client
} // namespace arp
