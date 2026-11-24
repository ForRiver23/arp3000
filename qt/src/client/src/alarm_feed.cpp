#include "alarm_feed.h"

#include "arp/realtime/live_data_source.h"
#include "arp/db/database.h"

#include <QDateTime>
#include <QtGlobal>

namespace arp {
namespace client {

namespace {

/* 事件 id = 表内游标 * 10 + 表标记，各表的 id 互不重叠。 */
const qint64 kCosTag = 1;
const qint64 kSoeTag = 2;
const qint64 kBreakLimitTag = 3;
const qint64 kOperationTag = 4;
const qint64 kProtectionTag = 5;
const qint64 kVqcTag = 6;
const qint64 kSysErrorTag = 7;
const qint64 kExecTicketTag = 8;
const qint64 kHistTicketTag = 9;

qint64 longOf(const DbValue &value)
{
    return value.isNull() ? 0 : value.toInteger(0);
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
        time = QDateTime::fromString(value.text(), QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    }
    return time.isValid() ? time.addMSecs(msec) : time;
}

AlarmEvent makeEvent(qint64 key, qint64 tag, const QDateTime &time, const QString &site,
                     const QString &bay, const QString &text, AlarmCategory category)
{
    AlarmEvent event;
    event.id = key * 10 + tag;
    event.time = time;
    event.siteName = site;
    event.bayName = bay;
    event.text = text;
    event.category = category;
    event.acked = false;
    return event;
}

/* 按游标读增量行。sql 必须以「WHERE <游标列> > ?」结尾的条件形式给出，参数只有游标值。 */
bool queryAfter(arp::db::Database *db, const QString &sql, qint64 cursor, QList<DbRow> *rows)
{
    QString error;
    return db->queryRows(sql, QList<DbParam>() << DbParam::integerParam(cursor), rows, &error);
}

QString spaced(const QString &a, const QString &b)
{
    return a + QStringLiteral(" ") + b;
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
      m_lastOperation(0),
      m_lastProtection(0),
      m_lastVqc(0),
      m_lastSysError(0),
      m_lastExecTicket(0),
      m_lastHistTicket(0)
{
}

void DbAlarmFeed::setSignalTypes(const QHash<qint64, int> &signalTypeByYx)
{
    m_signalTypes = signalTypeByYx;
}

QList<AlarmEvent> DbAlarmFeed::poll()
{
    QList<AlarmEvent> out;
    if (m_db == nullptr || !m_db->isOpen()) {
        return out;
    }
    pollCos(&out);
    pollSoe(&out);
    pollBreakLimit(&out);
    pollOperation(&out);
    pollProtection(&out);
    pollVqc(&out);
    pollSysError(&out);
    pollTickets(&out);
    return out;
}

void DbAlarmFeed::pollCos(QList<AlarmEvent> *out)
{
    QList<DbRow> rows;
    if (!queryAfter(m_db,
                    QStringLiteral("SELECT \"LOCALID\", \"YXID\", \"YXNAME\", \"OLDVALUE\", "
                                   "\"NEWVALUE\", \"STARTTIME\", \"MSEC\", \"SITENAME\", "
                                   "\"BAYNAME\" FROM \"HTCOSLOG\" WHERE \"LOCALID\" > ? "
                                   "ORDER BY \"LOCALID\""),
                    m_lastCos, &rows)) {
        return;
    }
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &row = rows.at(i);
        const qint64 localId = longOf(row.at(0));
        const qint64 yxId = longOf(row.at(1));
        const bool hasType = m_signalTypes.contains(yxId);
        const QDateTime time = timeOf(row.at(5), longOf(row.at(6)));
        const QString text = spaced(textOf(row.at(2)), textOf(row.at(3)) + QStringLiteral(" -> ")
                                                       + textOf(row.at(4)));
        AlarmEvent event =
            makeEvent(localId, kCosTag, time, textOf(row.at(7)), textOf(row.at(8)), text,
                      categoryOfCos(hasType, hasType ? m_signalTypes.value(yxId) : 0));
        event.signalId = yxId;
        out->append(event);
        CosRef ref;
        ref.yxId = yxId;
        ref.timeTag = time.toMSecsSinceEpoch();
        m_cos.insert(event.id, ref);
        m_lastCos = qMax(m_lastCos, localId);
    }
}

void DbAlarmFeed::pollSoe(QList<AlarmEvent> *out)
{
    QList<DbRow> rows;
    if (!queryAfter(m_db,
                    QStringLiteral("SELECT \"LOCALID\", \"YXID\", \"YXNAME\", \"EVENTNAME\", "
                                   "\"STARTTIME\", \"STARTMS\", \"SITENAME\", \"BAYNAME\" "
                                   "FROM \"HTSOELOG\" WHERE \"LOCALID\" > ? ORDER BY \"LOCALID\""),
                    m_lastSoe, &rows)) {
        return;
    }
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &row = rows.at(i);
        const qint64 localId = longOf(row.at(0));
        AlarmEvent event = makeEvent(
            localId, kSoeTag, timeOf(row.at(4), longOf(row.at(5))), textOf(row.at(6)),
            textOf(row.at(7)), spaced(textOf(row.at(2)), textOf(row.at(3))), AlarmCategory::Soe);
        event.signalId = longOf(row.at(1));
        out->append(event);
        m_lastSoe = qMax(m_lastSoe, localId);
    }
}

void DbAlarmFeed::pollBreakLimit(QList<AlarmEvent> *out)
{
    QList<DbRow> rows;
    if (!queryAfter(m_db,
                    QStringLiteral("SELECT \"LOCALID\", \"SIGNALID\", \"SIGNALNAME\", "
                                   "\"EVENTNAME\", \"STARTTIME\", \"SITENAME\", \"BAYNAME\" "
                                   "FROM \"HTBREAKLIMITLOG\" WHERE \"LOCALID\" > ? "
                                   "ORDER BY \"LOCALID\""),
                    m_lastBreakLimit, &rows)) {
        return;
    }
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &row = rows.at(i);
        const qint64 localId = longOf(row.at(0));
        out->append(makeEvent(localId, kBreakLimitTag, timeOf(row.at(4), 0), textOf(row.at(5)),
                              textOf(row.at(6)), spaced(textOf(row.at(2)), textOf(row.at(3))),
                              AlarmCategory::OverLimit));
        m_lastBreakLimit = qMax(m_lastBreakLimit, localId);
    }
}

void DbAlarmFeed::pollOperation(QList<AlarmEvent> *out)
{
    QList<DbRow> rows;
    if (!queryAfter(m_db,
                    QStringLiteral("SELECT \"LOCALID\", \"CTRLSIGNAME\", \"OPERATIONMSG\", "
                                   "\"STARTTIME\", \"SITENAME\", \"BAYNAME\" "
                                   "FROM \"HTOPERATIONLOG\" WHERE \"LOCALID\" > ? "
                                   "ORDER BY \"LOCALID\""),
                    m_lastOperation, &rows)) {
        return;
    }
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &row = rows.at(i);
        const qint64 localId = longOf(row.at(0));
        out->append(makeEvent(localId, kOperationTag, timeOf(row.at(3), 0), textOf(row.at(4)),
                              textOf(row.at(5)), spaced(textOf(row.at(1)), textOf(row.at(2))),
                              AlarmCategory::Operation));
        m_lastOperation = qMax(m_lastOperation, localId);
    }
}

void DbAlarmFeed::pollProtection(QList<AlarmEvent> *out)
{
    QList<DbRow> rows;
    if (!queryAfter(m_db,
                    QStringLiteral("SELECT \"LOCALID\", \"SITENAME\", \"BAYNAME\", \"EVENTNAME\", "
                                   "\"STARTTIME\", \"STARTMS\", \"MEASURE\" "
                                   "FROM \"HTRLYSOELOG\" WHERE \"LOCALID\" > ? "
                                   "ORDER BY \"LOCALID\""),
                    m_lastProtection, &rows)) {
        return;
    }
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &row = rows.at(i);
        const qint64 localId = longOf(row.at(0));
        out->append(makeEvent(localId, kProtectionTag, timeOf(row.at(4), longOf(row.at(5))),
                              textOf(row.at(1)), textOf(row.at(2)),
                              spaced(textOf(row.at(3)), textOf(row.at(6))), AlarmCategory::Protection));
        m_lastProtection = qMax(m_lastProtection, localId);
    }
}

void DbAlarmFeed::pollVqc(QList<AlarmEvent> *out)
{
    QList<DbRow> rows;
    if (!queryAfter(m_db,
                    QStringLiteral("SELECT \"LOCALID\", \"SITENAME\", \"ACTDEVICENAME\", "
                                   "\"ACTRESULT\", \"ACTTIME\" FROM \"HTVQCLOG\" "
                                   "WHERE \"LOCALID\" > ? ORDER BY \"LOCALID\""),
                    m_lastVqc, &rows)) {
        return;
    }
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &row = rows.at(i);
        const qint64 localId = longOf(row.at(0));
        out->append(makeEvent(localId, kVqcTag, timeOf(row.at(4), 0), textOf(row.at(1)), QString(),
                              spaced(textOf(row.at(2)), textOf(row.at(3))), AlarmCategory::Vqc));
        m_lastVqc = qMax(m_lastVqc, localId);
    }
}

void DbAlarmFeed::pollSysError(QList<AlarmEvent> *out)
{
    QList<DbRow> rows;
    if (!queryAfter(m_db,
                    QStringLiteral("SELECT \"LOCALID\", \"SITENAME\", \"SOURCENAME\", "
                                   "\"ERRORINFO\", \"STARTTIME\" FROM \"SYSERRORINFO\" "
                                   "WHERE \"LOCALID\" > ? ORDER BY \"LOCALID\""),
                    m_lastSysError, &rows)) {
        return;
    }
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &row = rows.at(i);
        const qint64 localId = longOf(row.at(0));
        out->append(makeEvent(localId, kSysErrorTag, timeOf(row.at(4), 0), textOf(row.at(1)), QString(),
                              spaced(textOf(row.at(2)), textOf(row.at(3))), AlarmCategory::SystemComm));
        m_lastSysError = qMax(m_lastSysError, localId);
    }
}

void DbAlarmFeed::pollTickets(QList<AlarmEvent> *out)
{
    /* 操作票用 ID 作游标：执行中的票进「五防」，完成的票（带执行结果）同样进「五防」。 */
    QList<DbRow> rows;
    if (queryAfter(m_db,
                   QStringLiteral("SELECT \"ID\", \"WFEXECUTETICKETNAME\", \"SITEID\", "
                                  "\"RUNMODE\", \"STARTTIME\" FROM \"WFEXECUTETICKET\" "
                                  "WHERE \"ID\" > ? ORDER BY \"ID\""),
                   m_lastExecTicket, &rows)) {
        for (int i = 0; i < rows.size(); ++i) {
            const DbRow &row = rows.at(i);
            const qint64 id = longOf(row.at(0));
            out->append(makeEvent(id, kExecTicketTag, timeOf(row.at(4), 0), QString(), QString(),
                                  spaced(textOf(row.at(1)), textOf(row.at(3))), AlarmCategory::Wufang));
            m_lastExecTicket = qMax(m_lastExecTicket, id);
        }
    }
    rows.clear();
    if (queryAfter(m_db,
                   QStringLiteral("SELECT \"ID\", \"WFHISTORYTICKETNAME\", \"SITEID\", "
                                  "\"RUNMODE\", \"STARTTIME\" FROM \"WFHISTORYTICKET\" "
                                  "WHERE \"ID\" > ? ORDER BY \"ID\""),
                   m_lastHistTicket, &rows)) {
        for (int i = 0; i < rows.size(); ++i) {
            const DbRow &row = rows.at(i);
            const qint64 id = longOf(row.at(0));
            out->append(makeEvent(id, kHistTicketTag, timeOf(row.at(4), 0), QString(), QString(),
                                  spaced(textOf(row.at(1)), textOf(row.at(3))), AlarmCategory::Wufang));
            m_lastHistTicket = qMax(m_lastHistTicket, id);
        }
    }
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
