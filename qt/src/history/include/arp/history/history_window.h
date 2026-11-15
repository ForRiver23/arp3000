#ifndef ARP_HISTORY_HISTORY_WINDOW_H
#define ARP_HISTORY_HISTORY_WINDOW_H

#include "arp/history/event_query.h"
#include "arp/history/sample_data.h"

#include <QDateTime>
#include <QList>
#include <QWidget>

class QTabWidget;

namespace arp {
namespace db {
class Database;
}

namespace history {

class EventPage;
class SamplePage;

/*
 * 历史查询窗口（docs/ui/history-query.md）：「采样值」「事件」两个页签。客户端的工具窗，只开一个；
 * 从告警窗、曲线查询打开时切到对应页签、换上带来的条件并查询。
 */
class HistoryWindow : public QWidget {
    Q_OBJECT

public:
    explicit HistoryWindow(QWidget *parent = nullptr);

    /* 库由宿主持有，必须比窗口活得久；为空时两页都写明没有接入数据库。 */
    void setDatabase(db::Database *db);
    SamplePage *samplePage() const;
    EventPage *eventPage() const;

    /* 打开「事件」页：时间缺省今日，勾这些类别、选这个级别，查第一页。 */
    void showEvents(const QList<EventCategory> &categories, EventLevel level);
    /* 打开「采样值」页：勾这些登记，换上时间和粒度并查询。 */
    void showSamples(const QList<qint64> &registrationIds, const QDateTime &from,
                     const QDateTime &to, Granularity granularity);

signals:
    void curveRequested(const QList<qint64> &registrationIds, const QDateTime &from,
                        const QDateTime &to, int granularity);
    void locateRequested(int pointKind, qint64 pointId);

private:
    QTabWidget *m_tabs;
    SamplePage *m_samples;
    EventPage *m_events;
};

}  // namespace history
}  // namespace arp

#endif
