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
 * 历史与曲线查询窗口（docs/ui/history-query.md）：内置「采样值」「事件」页签，并支持嵌入曲线页签
 * （setTrendWidget），让历史查询与曲线查询在同一窗口内无缝切换。
 */
class HistoryWindow : public QWidget {
    Q_OBJECT

public:
    explicit HistoryWindow(QWidget *parent = nullptr);

    /* 库由宿主持有，必须比窗口活得久；为空时两页都写明没有接入数据库。 */
    void setDatabase(db::Database *db);
    SamplePage *samplePage() const;
    EventPage *eventPage() const;
    /* 嵌入曲线查询页（如 arp::trend::TrendWindow），归本窗口页签托管。 */
    void setTrendWidget(QWidget *trendWidget);
    QWidget *trendWidget() const;
    void showTrendTab();
    QTabWidget *tabWidget() const;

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
    QWidget *m_trend;
};

}  // namespace history
}  // namespace arp

#endif
