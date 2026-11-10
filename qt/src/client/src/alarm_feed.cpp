#include "alarm_feed.h"

#include "arp/realtime/live_data_source.h"
#include "arp/db/database.h"

#include <QDateTime>

namespace arp {
namespace client {

namespace {

/* 事件 id = LOCALID * 10 + 表标记，四张表的 id 互不重叠。 */
const qint64 kCosTag = 1;
const qint64 kSoeTag = 2;
const qint64 kBreakLimitTag = 3;
const qint64 kOperationTag = 4;

qint64 longOf(const DbValue &value)
{
    return value.isNull() ? 0 : value.text().toLongLong();
}

QString textOf(const DbValue &value)
{
    return value.isNull() ? QString() : value.text();
}

QDateTime timeOf(const DbValue &value, qint64 msec)
{
    if (value.isNull()) {
        return QDateTime();
    }
    QDateTime time = QDateTime::fromString(value.text(), Qt::ISODate);
    if (!time.isValid()) {
        time = QDateTime::fromString(value.text(), QStringLiteral("yyyy-MM-dd hh:mm:ss"));
    }
    return time.isValid() ? time.addMSecs(msec) : time;
}

AlarmEvent makeEvent(qint64 localId, qint64 tag, const QDateTime &time, const QString &site,
                     const QString &bay, const QString &text, AlarmCategory category)
{
    AlarmEvent event;
    event.id = localId * 10 + tag;
    event.time = time;
    event.siteName = site;
    event.bayName = bay;
    event.text = text;
    event.category = category;
    event.acked = false;
    return event;
}

bool queryRows(arp::db::Database *db, const QString &sql, qint64 lastId, QList<DbRow> *rows)
{
    QString error;
    return db->queryRows(sql, QList<DbParam>() << DbParam::integerParam(lastId), rows, &error);
}

} // namespace

AlarmCategory categoryOfCos(bool hasSignalType, int signalType)
{
    if (!hasSignalType) {
        return AlarmCategory::Cos;
    }
    if (signalType == kSignalTypeAccident) {
        return AlarmCategory::Accident;
    }
    if (signalType == kSignalTypeForecast) {
        return AlarmCategory::Forecast;
    }
    if (signalType == kSignalTypeNotice) {
        return AlarmCategory::Notice;
    }
    return AlarmCategory::Cos;
}

AlarmFeed::~AlarmFeed()
{
}

DbAlarmFeed::DbAlarmFeed(arp::db::Database *db, const QHash<qint64, int> &signalTypeByYx,
                         arp::realtime::LiveDataSource *ackSource)
    : m_db(db),
      m_signalTypes(signalTypeByYx),
      m_ackSource(ackSource),
      m_lastCos(0),
      m_lastSoe(0),
      m_lastBreakLimit(0),
      m_lastOperation(0)
{
}

QList<AlarmEvent> DbAlarmFeed::poll()
{
    QList<AlarmEvent> out;
    if (m_db == nullptr) {
        return out;
    }

    QList<DbRow> rows;
    if (queryRows(m_db,
                  QStringLiteral("SELECT LOCALID, YXID, YXNAME, OLDVALUE, NEWVALUE, STARTTIME, MSEC, "
                                 "SITENAME, BAYNAME FROM HTCOSLOG WHERE LOCALID > ? ORDER BY LOCALID"),
                  m_lastCos, &rows)) {
        for (int i = 0; i < rows.size(); ++i) {
            const DbRow &row = rows.at(i);
            const qint64 localId = longOf(row.at(0));
            const qint64 yxId = longOf(row.at(1));
            const bool hasType = m_signalTypes.contains(yxId);
            const QDateTime time = timeOf(row.at(5), longOf(row.at(6)));
            const QString text = textOf(row.at(2)) + QStringLiteral(" ") + textOf(row.at(3))
                + QStringLiteral(" -> ") + textOf(row.at(4));
            const AlarmEvent event = makeEvent(localId, kCosTag, time, textOf(row.at(7)),
                                               textOf(row.at(8)), text,
                                               categoryOfCos(hasType, hasType ? m_signalTypes.value(yxId) : 0));
            out.append(event);
            CosRef ref;
            ref.yxId = yxId;
            ref.timeTag = time.toMSecsSinceEpoch();
            m_cos.insert(event.id, ref);
            m_lastCos = qMax(m_lastCos, localId);
        }
    }

    rows.clear();
    if (queryRows(m_db,
                  QStringLiteral("SELECT LOCALID, YXID, YXNAME, EVENTNAME, STARTTIME, STARTMS, SITENAME, "
                                 "BAYNAME FROM HTSOELOG WHERE LOCALID > ? ORDER BY LOCALID"),
                  m_lastSoe, &rows)) {
        for (int i = 0; i < rows.size(); ++i) {
            const DbRow &row = rows.at(i);
            const qint64 localId = longOf(row.at(0));
            const QString text = textOf(row.at(2)) + QStringLiteral(" ") + textOf(row.at(3));
            out.append(makeEvent(localId, kSoeTag, timeOf(row.at(4), longOf(row.at(5))),
                                 textOf(row.at(6)), textOf(row.at(7)), text, AlarmCategory::Soe));
            m_lastSoe = qMax(m_lastSoe, localId);
        }
    }

    rows.clear();
    if (queryRows(m_db,
                  QStringLiteral("SELECT LOCALID, SIGNALID, SIGNALNAME, EVENTNAME, STARTTIME, SITENAME, "
                                 "BAYNAME FROM HTBREAKLIMITLOG WHERE LOCALID > ? ORDER BY LOCALID"),
                  m_lastBreakLimit, &rows)) {
        for (int i = 0; i < rows.size(); ++i) {
            const DbRow &row = rows.at(i);
            const qint64 localId = longOf(row.at(0));
            const QString text = textOf(row.at(2)) + QStringLiteral(" ") + textOf(row.at(3));
            out.append(makeEvent(localId, kBreakLimitTag, timeOf(row.at(4), 0), textOf(row.at(5)),
                                 textOf(row.at(6)), text, AlarmCategory::OverLimit));
            m_lastBreakLimit = qMax(m_lastBreakLimit, localId);
        }
    }

    rows.clear();
    if (queryRows(m_db,
                  QStringLiteral("SELECT LOCALID, CTRLSIGNAME, OPERATIONMSG, STARTTIME, SITENAME, BAYNAME "
                                 "FROM HTOPERATIONLOG WHERE LOCALID > ? ORDER BY LOCALID"),
                  m_lastOperation, &rows)) {
        for (int i = 0; i < rows.size(); ++i) {
            const DbRow &row = rows.at(i);
            const qint64 localId = longOf(row.at(0));
            const QString text = textOf(row.at(1)) + QStringLiteral(" ") + textOf(row.at(2));
            out.append(makeEvent(localId, kOperationTag, timeOf(row.at(3), 0), textOf(row.at(4)),
                                 textOf(row.at(5)), text, AlarmCategory::Operation));
            m_lastOperation = qMax(m_lastOperation, localId);
        }
    }
    return out;
}

bool DbAlarmFeed::acknowledgeCos(qint64 eventId, const QString &person)
{
    if (m_ackSource == nullptr || !m_cos.contains(eventId)) {
        return false;
    }
    const CosRef ref = m_cos.value(eventId);
    if (!m_ackSource->acknowledge(ref.yxId, ref.timeTag, person)) {
        return false;
    }
    m_cos.remove(eventId);
    return true;
}

} // namespace client
} // namespace arp
