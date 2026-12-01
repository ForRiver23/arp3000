#ifndef ARP_CLIENT_ALARM_FEED_H
#define ARP_CLIENT_ALARM_FEED_H

#include "alarm_model.h"

#include <QHash>
#include <QList>
#include <QQueue>
#include <QString>

namespace arp {

namespace db {
class Database;
}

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

    /* 取上次之后的新事件，按各表的增量游标（LOCALID 或 ID）。 */
    virtual QList<AlarmEvent> poll() = 0;
};

/* 从事件表增量读取：COS、SOE、越限、操作记录、保护事件、VQC、系统错误、五防操作票。
 * 只有 COS 写确认回去（确认队列）；其它表只改告警模型，不写回。 */
class DbAlarmFeed : public AlarmFeed {
public:
    /* signalTypeByYx 为 RTDIGITAL.ALARMSIGNALTYPE 的映射，没有键的遥信视为空值。 */
    DbAlarmFeed(arp::db::Database *db, const QHash<qint64, int> &signalTypeByYx,
                arp::realtime::LiveDataSource *ackSource);

    QList<AlarmEvent> poll() override;
    /* 在线改了配置后换上新的遥信告警类型（RTDIGITAL.ALARMSIGNALTYPE 的映射）；已读到的位置不动。 */
    void setSignalTypes(const QHash<qint64, int> &signalTypeByYx);
    /* 重新从配置库装入厂站/间隔名称及点表归属（补全事件表里未冗余写入的 SITENAME、BAYNAME）。 */
    void reloadCatalog();

    /* 确认一条 COS：写确认队列。eventId 是 poll 给出的事件 id。缓存里有的（最近 kMaxCosRefs 条）
     * 直接用缓存的遥信号和时标；被上限挤出缓存的按 LOCALID 回查 HTCOSLOG 一行还原（库里已确认的
     * 不再写队列，直接算确认过）。非 COS、查不到、已经确认过、写不进队列都返回 false。 */
    bool acknowledgeCos(qint64 eventId, const QString &person);
    /* 这条事件是不是 COS（要写确认队列的那种），按事件 id 的表标记判断，不看缓存：早先读到、已被
     * 挤出缓存的未确认 COS 也要走确认队列，不能当成别的表只改告警模型（那是假确认）。 */
    bool isCos(qint64 eventId) const;

private:
    struct CosRef {
        qint64 yxId = 0;
        qint64 timeTag = 0;
        // 已经写进确认队列：留在缓存里挡住重复确认，随上限一起淘汰。
        bool acked = false;
    };

    /* 缓存里没有的 COS：按 LOCALID 回查 HTCOSLOG 一行。查不到返回 false。 */
    bool lookupCos(qint64 localId, CosRef *ref) const;

    struct PlaceRef {
        qint64 siteId = 0;
        qint64 bayId = 0;
    };

    void ensureCatalogLoaded();
    void resolvePlace(qint64 siteId, qint64 bayId, const PlaceRef &fallback,
                      QString *siteName, QString *bayName) const;

    void pollCos(QList<AlarmEvent> *out);
    void pollSoe(QList<AlarmEvent> *out);
    void pollBreakLimit(QList<AlarmEvent> *out);
    void pollOperation(QList<AlarmEvent> *out);
    void pollProtection(QList<AlarmEvent> *out);
    void pollVqc(QList<AlarmEvent> *out);
    void pollSysError(QList<AlarmEvent> *out);
    void pollTickets(QList<AlarmEvent> *out);

    arp::db::Database *m_db;
    QHash<qint64, int> m_signalTypes;
    arp::realtime::LiveDataSource *m_ackSource;
    bool m_catalogLoaded;
    bool m_initialPolled;
    QHash<qint64, QString> m_siteNames;
    QHash<qint64, QString> m_bayNames;
    QHash<qint64, qint64> m_siteByBay;
    QHash<qint64, PlaceRef> m_yxPlaces;
    QHash<qint64, PlaceRef> m_ycPlaces;
    QHash<qint64, PlaceRef> m_ctrlPlaces;
    qint64 m_lastCos;
    qint64 m_lastSoe;
    qint64 m_lastBreakLimit;
    qint64 m_lastOperation;
    qint64 m_lastProtection;
    qint64 m_lastVqc;
    qint64 m_lastSysError;
    qint64 m_lastExecTicket;
    qint64 m_lastHistTicket;
    QHash<qint64, CosRef> m_cos;
    QQueue<qint64> m_cosOrder;
};

} // namespace client
} // namespace arp

#endif
