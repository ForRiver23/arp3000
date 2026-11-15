#ifndef ARP_HISTORY_EVENT_QUERY_H
#define ARP_HISTORY_EVENT_QUERY_H

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QPair>
#include <QString>

namespace arp {
namespace db {
class Database;
}

namespace history {

/* 事件类别（docs/ui/history-query.md 第 3 节，第 8 节第 1 条的缺省：14 类）。顺序即左栏的顺序。 */
enum class EventCategory {
    Cos,
    Soe,
    Limit,
    Protection,
    SelfCheck,
    Operation,
    System,
    UserOperation,
    UserLogin,
    Ticket,
    Vqc,
    ServerExit,
    Sign,
    ConfigChange
};
const int kEventCategoryCount = 14;

QString eventCategoryTitle(EventCategory category);
QList<EventCategory> allEventCategories();

enum class AckFilter { Any, Acked, Unacked };
/* 级别（事故、预告、告知）经 YXID 关联 RTDIGITAL.ALARMSIGNALTYPE，取值同告警窗（客户端 alarm_feed.h：
 * 0 事故、1 预告、2 告知）；只对遥信变位、SOE 有意义，选了级别时其余类别不参与。 */
enum class EventLevel { Any, Accident, Forecast, Notice };
int alarmSignalTypeOf(EventLevel level);

struct EventFilter {
    QDateTime from;
    QDateTime to;
    QList<EventCategory> categories;
    qint64 siteId = -1;
    QString siteName;
    qint64 bayId = -1;
    QString bayName;
    qint64 equipId = -1;
    QString equipName;
    EventLevel level = EventLevel::Any;
    AckFilter ack = AckFilter::Any;
    QString keyword;
    bool ascending = false;
};

/* 双击定位用：事件关联到的点。 */
enum class PointKind { None, Digital, Analog, Control };

struct EventRow {
    EventCategory category = EventCategory::System;
    QDateTime time;
    QString siteName;
    QString bayName;
    QString equipName;
    QString content;
    bool hasAck = false;
    bool acked = false;
    QString ackPerson;
    QList<QPair<QString, QString> > details;
    PointKind pointKind = PointKind::None;
    qint64 pointId = 0;
};

/* 厂站、间隔、设备的名称（CFGSITE、CFGBAY、CFGEQUIP），筛选下拉框和只带编号的表（五防操作票、
 * 挂牌记录）写名称时用。 */
struct NameLookup {
    QHash<qint64, QString> sites;
    QHash<qint64, QString> bays;
    QHash<qint64, QString> equips;
    QHash<qint64, qint64> siteOfBay;
    QHash<qint64, qint64> bayOfEquip;
};
bool loadNameLookup(db::Database *db, NameLookup *out, QString *error);

/*
 * 事件的只读查询。每类一条 SQL（表、时间列、筛选列见 event_query.cpp 的类别表），全部绑定参数。
 * 一类时直接在库里分页；多类时各类按时间排好取前 offset+count 条，界面归并后取第 offset 条起的 count 条
 * （docs/ui/history-query.md 第 6 节）。排序只按时间（正序或倒序），时间相同按毫秒列，再按类别次序。
 */
class EventQuery {
public:
    EventQuery(db::Database *db, const NameLookup *names);

    /* 这一类在这组条件下参不参与：级别只对遥信变位、SOE，确认只对有确认列的类别。 */
    static bool participates(EventCategory category, const EventFilter &filter);
    bool count(const EventFilter &filter, qint64 *total, QString *error) const;
    bool page(const EventFilter &filter, int offset, int count, QList<EventRow> *out,
              QString *error) const;

private:
    db::Database *m_db;
    const NameLookup *m_names;
};

}  // namespace history
}  // namespace arp

#endif
