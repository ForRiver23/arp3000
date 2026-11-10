#ifndef ARP_CLIENT_ALARM_FEED_H
#define ARP_CLIENT_ALARM_FEED_H

#include "alarm_model.h"

#include <QHash>
#include <QList>
#include <QString>

namespace arp {

namespace db { class Database; }

namespace realtime {
class LiveDataSource;
}

namespace client {

/* RTDIGITAL.ALARMSIGNALTYPE 的取值（告警信号类型，三个选项：事故告警、预告告警、告知报警）。
 * 数值暂定，按组态工具下拉框序号推断，待现场确认；只在这一处定义。 */
const int kSignalTypeAccident = 0;
const int kSignalTypeForecast = 1;
const int kSignalTypeNotice = 2;

/* COS 行的分类：信号类型为事故、预告、告知时进对应页签；空值或其它只进 COS。
 * 越限、SOE、操作记录不看这一列。 */
AlarmCategory categoryOfCos(bool hasSignalType, int signalType);

/* 告警流：把事件表的新行变成 AlarmEvent，交给 AlarmModel::addEvent。 */
class AlarmFeed {
public:
    virtual ~AlarmFeed();

    /* 取上次之后的新事件，按各表的 LOCALID 增量。 */
    virtual QList<AlarmEvent> poll() = 0;
};

/* 从 HTCOSLOG、HTSOELOG、HTBREAKLIMITLOG、HTOPERATIONLOG 增量读取。
 * COS 确认写确认队列（与主接线图的单击确认走同一条路）。 */
class DbAlarmFeed : public AlarmFeed {
public:
    /* signalTypeByYx 为 RTDIGITAL.ALARMSIGNALTYPE 的映射，没有键的遥信视为空值。 */
    DbAlarmFeed(arp::db::Database *db, const QHash<qint64, int> &signalTypeByYx,
                arp::realtime::LiveDataSource *ackSource);

    QList<AlarmEvent> poll() override;

    /* 确认一条 COS：写确认队列。localId 是 HTCOSLOG.LOCALID（即事件的 id 去掉表标记后的值）。 */
    bool acknowledgeCos(qint64 eventId, const QString &person);

private:
    struct CosRef {
        qint64 yxId;
        qint64 timeTag;
    };

    arp::db::Database *m_db;
    QHash<qint64, int> m_signalTypes;
    arp::realtime::LiveDataSource *m_ackSource;
    qint64 m_lastCos;
    qint64 m_lastSoe;
    qint64 m_lastBreakLimit;
    qint64 m_lastOperation;
    QHash<qint64, CosRef> m_cos;
};

} // namespace client
} // namespace arp

#endif
