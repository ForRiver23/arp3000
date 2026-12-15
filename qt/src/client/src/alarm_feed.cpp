#include "alarm_feed.h"

#include "arp/realtime/live_data_source.h"
#include "arp/db/database.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QStringList>
#include <QtGlobal>

#include <algorithm>

namespace arp {
namespace client {

namespace {

/* 首次轮询每张事件表最多拉取的最新条数，以及补拉历史未确认 COS 的上限，避免启动时全表拉取百万事件。
 * 之后每轮每张表最多拉 kIncrementalPollLimit 条：事件风暴时一轮拉不完的下一轮沿游标接着拉，不一次
 * 拉几万行卡住界面。 */
const int kInitialPollLimit = 2000;
const int kInitialUnackedLimit = 5000;
const int kIncrementalPollLimit = 2000;
const int kMaxCosRefs = 40000;

QString trFeed(const char *text)
{
    return QCoreApplication::translate("arp::client::DbAlarmFeed", text);
}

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
    return value.isNull() ? QString() : value.text().trimmed();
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

/* 按游标读增量行；首次轮询（游标为 0）按主键倒序取最新 N 条再翻回正序，避免启动拉全表。 */
bool queryBatch(arp::db::Database *db, const QString &selectSql, const QString &keyColumn,
                qint64 cursor, bool initialPoll, QList<DbRow> *rows)
{
    QString error;
    if (initialPoll && cursor == 0) {
        const QString sql = db->dialect().paged(
            selectSql + QStringLiteral(" ORDER BY \"%1\" DESC").arg(keyColumn), 0,
            kInitialPollLimit);
        if (!db->queryRows(sql, QList<DbParam>(), rows, &error)) {
            return false;
        }
        std::reverse(rows->begin(), rows->end());
        return true;
    }
    const QString sql = db->dialect().paged(
        selectSql + QStringLiteral(" WHERE \"%1\" > ? ORDER BY \"%1\"").arg(keyColumn), 0,
        kIncrementalPollLimit);
    return db->queryRows(sql, QList<DbParam>() << DbParam::integerParam(cursor), rows, &error);
}

QString joinNonEmpty(const QStringList &parts)
{
    QStringList kept;
    for (int i = 0; i < parts.size(); ++i) {
        const QString item = parts.at(i).trimmed();
        if (!item.isEmpty()) {
            kept << item;
        }
    }
    return kept.join(QLatin1Char(' '));
}

QString spaced(const QString &a, const QString &b)
{
    return joinNonEmpty(QStringList() << a << b);
}

/* WFHISTORYTICKET.EXECUTERESULT 的文字（取值同 wf_convention.h 的 kExecuteResult*：0 执行中、1 完成、
 * 2 中止，待现场确认）。空值不写；别的取值照原值写出来，不猜。 */
QString executeResultText(const DbValue &value)
{
    if (value.isNull()) {
        return QString();
    }
    switch (value.toInteger(-1)) {
    case 0:
        return trFeed("执行中");
    case 1:
        return trFeed("完成");
    case 2:
        return trFeed("中止");
    default:
        break;
    }
    return trFeed("执行结果 %1").arg(value.text().trimmed());
}

QString breakLimitTypeText(qint64 type, bool recovered)
{
    if (recovered) {
        return trFeed("越限复归");
    }
    switch (type) {
    case 1:
        return trFeed("越上限");
    case 2:
        return trFeed("越下限");
    case 3:
        return trFeed("越上上限");
    case 4:
        return trFeed("越下下限");
    case 5:
        return trFeed("变化越限");
    default:
        break;
    }
    return trFeed("越限");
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
      m_catalogLoaded(false),
      m_initialPolled(false),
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

void DbAlarmFeed::reloadCatalog()
{
    m_catalogLoaded = false;
    m_siteNames.clear();
    m_bayNames.clear();
    m_siteByBay.clear();
    m_yxPlaces.clear();
    m_ycPlaces.clear();
    m_ctrlPlaces.clear();
    ensureCatalogLoaded();
}

void DbAlarmFeed::ensureCatalogLoaded()
{
    if (m_catalogLoaded || m_db == nullptr || !m_db->isOpen()) {
        return;
    }
    m_catalogLoaded = true;
    QList<DbRow> rows;
    QString error;
    if (m_db->queryRows(QStringLiteral("SELECT \"SITEID\", \"SITENAME\" FROM \"CFGSITE\""),
                        QList<DbParam>(), &rows, &error)) {
        for (int i = 0; i < rows.size(); ++i) {
            if (rows.at(i).size() >= 2 && !rows.at(i).at(0).isNull()) {
                m_siteNames.insert(longOf(rows.at(i).at(0)), textOf(rows.at(i).at(1)));
            }
        }
    }
    rows.clear();
    if (m_db->queryRows(
            QStringLiteral("SELECT \"BAYID\", \"BAYNAME\", \"SITEID\" FROM \"CFGBAY\""),
            QList<DbParam>(), &rows, &error)) {
        for (int i = 0; i < rows.size(); ++i) {
            if (rows.at(i).size() >= 3 && !rows.at(i).at(0).isNull()) {
                const qint64 bayId = longOf(rows.at(i).at(0));
                m_bayNames.insert(bayId, textOf(rows.at(i).at(1)));
                m_siteByBay.insert(bayId, longOf(rows.at(i).at(2)));
            }
        }
    }
    auto loadPlaces = [this](const QString &sql, QHash<qint64, PlaceRef> *target) {
        QList<DbRow> list;
        QString err;
        if (!m_db->queryRows(sql, QList<DbParam>(), &list, &err)) {
            return;
        }
        for (int i = 0; i < list.size(); ++i) {
            if (list.at(i).size() >= 3 && !list.at(i).at(0).isNull()) {
                PlaceRef ref;
                ref.siteId = longOf(list.at(i).at(1));
                ref.bayId = longOf(list.at(i).at(2));
                target->insert(longOf(list.at(i).at(0)), ref);
            }
        }
    };
    loadPlaces(
        QStringLiteral("SELECT \"YXSIGNALID\", \"SITEID\", \"BAYID\" FROM \"RTDIGITAL\""),
        &m_yxPlaces);
    loadPlaces(
        QStringLiteral("SELECT \"YCSIGNALID\", \"SITEID\", \"BAYID\" FROM \"RTANALOG\""),
        &m_ycPlaces);
    loadPlaces(
        QStringLiteral("SELECT \"CTRLSIGNALID\", \"SITEID\", \"BAYID\" FROM \"RTCONTROL\""),
        &m_ctrlPlaces);
}

void DbAlarmFeed::resolvePlace(qint64 siteId, qint64 bayId, const PlaceRef &fallback,
                               QString *siteName, QString *bayName) const
{
    const qint64 resolvedBay = bayId > 0 ? bayId : fallback.bayId;
    qint64 resolvedSite = siteId > 0 ? siteId : fallback.siteId;
    if (resolvedSite <= 0 && resolvedBay > 0) {
        resolvedSite = m_siteByBay.value(resolvedBay, 0);
    }
    if (bayName->isEmpty() && resolvedBay > 0) {
        *bayName = m_bayNames.value(resolvedBay);
    }
    if (siteName->isEmpty()) {
        if (resolvedSite > 0) {
            *siteName = m_siteNames.value(resolvedSite);
        } else if (m_siteNames.size() == 1) {
            *siteName = m_siteNames.constBegin().value();
        }
    }
}

QList<AlarmEvent> DbAlarmFeed::poll()
{
    QList<AlarmEvent> out;
    if (m_db == nullptr || !m_db->isOpen()) {
        return out;
    }
    ensureCatalogLoaded();
    pollCos(&out);
    pollSoe(&out);
    pollBreakLimit(&out);
    pollOperation(&out);
    pollProtection(&out);
    pollVqc(&out);
    pollSysError(&out);
    pollTickets(&out);
    m_initialPolled = true;
    return out;
}

void DbAlarmFeed::pollCos(QList<AlarmEvent> *out)
{
    const QString selectSql =
        QStringLiteral("SELECT \"LOCALID\", \"YXID\", \"YXNAME\", \"OLDVALUE\", "
                       "\"NEWVALUE\", \"STARTTIME\", \"MSEC\", \"SITENAME\", "
                       "\"BAYNAME\", \"SITEID\", \"BAYID\", \"FLAGACK\" FROM \"HTCOSLOG\"");
    const bool initial = !m_initialPolled && m_lastCos == 0;
    QList<DbRow> rows;
    if (!queryBatch(m_db, selectSql, QStringLiteral("LOCALID"), m_lastCos, initial, &rows)) {
        return;
    }
    // 首次轮询若命中条数上限，补拉更早仍未确认的 COS（上限 kInitialUnackedLimit），避免漏掉历史未确认告警。
    if (initial && rows.size() >= kInitialPollLimit) {
        const qint64 oldestLoaded = longOf(rows.first().at(0));
        QList<DbRow> unackedRows;
        QString error;
        const QString unackedSql = m_db->dialect().paged(
            selectSql + QStringLiteral(" WHERE (\"FLAGACK\" = 0 OR \"FLAGACK\" IS NULL) "
                                       "AND \"LOCALID\" < ? ORDER BY \"LOCALID\" DESC"),
            0, kInitialUnackedLimit);
        if (m_db->queryRows(unackedSql, QList<DbParam>() << DbParam::integerParam(oldestLoaded),
                            &unackedRows, &error)
            && !unackedRows.isEmpty()) {
            std::reverse(unackedRows.begin(), unackedRows.end());
            unackedRows.append(rows);
            rows.swap(unackedRows);
        }
    }
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &row = rows.at(i);
        const qint64 localId = longOf(row.at(0));
        const qint64 yxId = longOf(row.at(1));
        const bool hasType = m_signalTypes.contains(yxId);
        const QDateTime time = timeOf(row.at(5), longOf(row.at(6)));
        const QString text = spaced(textOf(row.at(2)), textOf(row.at(3)) + QStringLiteral(" -> ")
                                                       + textOf(row.at(4)));
        QString site = textOf(row.at(7));
        QString bay = textOf(row.at(8));
        resolvePlace(longOf(row.at(9)), longOf(row.at(10)), m_yxPlaces.value(yxId), &site, &bay);
        const bool flagAck = row.size() > 11 && !row.at(11).isNull() && longOf(row.at(11)) != 0;
        AlarmEvent event =
            makeEvent(localId, kCosTag, time, site, bay, text,
                      categoryOfCos(hasType, hasType ? m_signalTypes.value(yxId) : 0));
        event.signalId = yxId;
        event.acked = flagAck;
        CosRef ref;
        ref.yxId = yxId;
        ref.timeTag = time.toMSecsSinceEpoch();
        ref.acked = flagAck;
        if (!m_cos.contains(event.id)) {
            m_cosOrder.enqueue(event.id);
        } else {
            ref.acked = ref.acked || m_cos.value(event.id).acked;
            event.acked = ref.acked;
        }
        out->append(event);
        m_cos.insert(event.id, ref);
        while (m_cos.size() > kMaxCosRefs && !m_cosOrder.isEmpty()) {
            m_cos.remove(m_cosOrder.dequeue());
        }
        m_lastCos = qMax(m_lastCos, localId);
    }
}

void DbAlarmFeed::pollSoe(QList<AlarmEvent> *out)
{
    QList<DbRow> rows;
    if (!queryBatch(m_db,
                    QStringLiteral("SELECT \"LOCALID\", \"YXID\", \"YXNAME\", \"EVENTNAME\", "
                                   "\"STARTTIME\", \"STARTMS\", \"SITENAME\", \"BAYNAME\", "
                                   "\"SITEID\", \"BAYID\" FROM \"HTSOELOG\""),
                    QStringLiteral("LOCALID"), m_lastSoe, !m_initialPolled, &rows)) {
        return;
    }
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &row = rows.at(i);
        const qint64 localId = longOf(row.at(0));
        const qint64 yxId = longOf(row.at(1));
        QString site = textOf(row.at(6));
        QString bay = textOf(row.at(7));
        resolvePlace(longOf(row.at(8)), longOf(row.at(9)), m_yxPlaces.value(yxId), &site, &bay);
        AlarmEvent event = makeEvent(
            localId, kSoeTag, timeOf(row.at(4), longOf(row.at(5))), site, bay,
            spaced(textOf(row.at(2)), textOf(row.at(3))), AlarmCategory::Soe);
        event.signalId = yxId;
        out->append(event);
        m_lastSoe = qMax(m_lastSoe, localId);
    }
}

void DbAlarmFeed::pollBreakLimit(QList<AlarmEvent> *out)
{
    QList<DbRow> rows;
    if (!queryBatch(m_db,
                    QStringLiteral("SELECT \"LOCALID\", \"SIGNALID\", \"SIGNALNAME\", "
                                   "\"EVENTNAME\", \"STARTTIME\", \"SITENAME\", \"BAYNAME\", "
                                   "\"SITEID\", \"BAYID\", \"BREAKLIMITTYPE\", \"BREAKVALUE\", "
                                   "\"LIMITVALUE\", \"RECOVERD\", \"RECOVERVALUE\" "
                                   "FROM \"HTBREAKLIMITLOG\""),
                    QStringLiteral("LOCALID"), m_lastBreakLimit, !m_initialPolled, &rows)) {
        return;
    }
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &row = rows.at(i);
        const qint64 localId = longOf(row.at(0));
        const qint64 signalId = longOf(row.at(1));
        const QString sigName = textOf(row.at(2));
        QString eventText = textOf(row.at(3));
        if (eventText.isEmpty()) {
            const bool recovered = longOf(row.at(12)) != 0;
            const QString typeText = breakLimitTypeText(longOf(row.at(9)), recovered);
            const QString valText = recovered ? textOf(row.at(13)) : textOf(row.at(10));
            const QString limText = textOf(row.at(11));
            if (!recovered && !valText.isEmpty() && !limText.isEmpty()) {
                eventText = trFeed("%1 %2（限值 %3）").arg(typeText, valText, limText);
            } else {
                eventText = spaced(typeText, valText);
            }
        }
        QString site = textOf(row.at(5));
        QString bay = textOf(row.at(6));
        resolvePlace(longOf(row.at(7)), longOf(row.at(8)), m_ycPlaces.value(signalId), &site, &bay);
        out->append(makeEvent(localId, kBreakLimitTag, timeOf(row.at(4), 0), site, bay,
                              spaced(sigName, eventText), AlarmCategory::OverLimit));
        m_lastBreakLimit = qMax(m_lastBreakLimit, localId);
    }
}

void DbAlarmFeed::pollOperation(QList<AlarmEvent> *out)
{
    QList<DbRow> rows;
    if (!queryBatch(m_db,
                    QStringLiteral("SELECT \"LOCALID\", \"CTRLSIGID\", \"CTRLTYPE\", "
                                   "\"CTRLSIGNAME\", \"OPERATIONMSG\", \"OPERATIONRESULT\", "
                                   "\"STARTTIME\", \"SITENAME\", \"BAYNAME\" "
                                   "FROM \"HTOPERATIONLOG\""),
                    QStringLiteral("LOCALID"), m_lastOperation, !m_initialPolled, &rows)) {
        return;
    }
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &row = rows.at(i);
        const qint64 localId = longOf(row.at(0));
        const qint64 ctrlSigId = longOf(row.at(1));
        const qint64 ctrlType = longOf(row.at(2));
        PlaceRef place;
        if (ctrlType == 101) {
            place = m_ycPlaces.value(ctrlSigId);
        } else if (ctrlType == 102) {
            place = m_yxPlaces.value(ctrlSigId);
        } else {
            place = m_ctrlPlaces.value(ctrlSigId);
            if (place.siteId == 0 && place.bayId == 0) {
                place = m_yxPlaces.contains(ctrlSigId) ? m_yxPlaces.value(ctrlSigId)
                                                       : m_ycPlaces.value(ctrlSigId);
            }
        }
        QString site = textOf(row.at(7));
        QString bay = textOf(row.at(8));
        resolvePlace(0, 0, place, &site, &bay);
        const QString text =
            joinNonEmpty(QStringList() << textOf(row.at(3)) << textOf(row.at(4))
                                       << textOf(row.at(5)));
        out->append(makeEvent(localId, kOperationTag, timeOf(row.at(6), 0), site, bay, text,
                              AlarmCategory::Operation));
        m_lastOperation = qMax(m_lastOperation, localId);
    }
}

void DbAlarmFeed::pollProtection(QList<AlarmEvent> *out)
{
    QList<DbRow> rows;
    if (!queryBatch(m_db,
                    QStringLiteral("SELECT \"LOCALID\", \"SITENAME\", \"BAYNAME\", \"EVENTNAME\", "
                                   "\"STARTTIME\", \"STARTMS\", \"MEASURE\" "
                                   "FROM \"HTRLYSOELOG\""),
                    QStringLiteral("LOCALID"), m_lastProtection, !m_initialPolled, &rows)) {
        return;
    }
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &row = rows.at(i);
        const qint64 localId = longOf(row.at(0));
        QString site = textOf(row.at(1));
        QString bay = textOf(row.at(2));
        resolvePlace(0, 0, PlaceRef(), &site, &bay);
        out->append(makeEvent(localId, kProtectionTag, timeOf(row.at(4), longOf(row.at(5))),
                              site, bay, spaced(textOf(row.at(3)), textOf(row.at(6))),
                              AlarmCategory::Protection));
        m_lastProtection = qMax(m_lastProtection, localId);
    }
}

void DbAlarmFeed::pollVqc(QList<AlarmEvent> *out)
{
    QList<DbRow> rows;
    if (!queryBatch(m_db,
                    QStringLiteral("SELECT \"LOCALID\", \"SITENAME\", \"SITEID\", "
                                   "\"ACTDEVICENAME\", \"ACTRESULT\", \"ACTTIME\" "
                                   "FROM \"HTVQCLOG\""),
                    QStringLiteral("LOCALID"), m_lastVqc, !m_initialPolled, &rows)) {
        return;
    }
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &row = rows.at(i);
        const qint64 localId = longOf(row.at(0));
        QString site = textOf(row.at(1));
        QString bay;
        resolvePlace(longOf(row.at(2)), 0, PlaceRef(), &site, &bay);
        out->append(makeEvent(localId, kVqcTag, timeOf(row.at(5), 0), site, bay,
                              spaced(textOf(row.at(3)), textOf(row.at(4))), AlarmCategory::Vqc));
        m_lastVqc = qMax(m_lastVqc, localId);
    }
}

void DbAlarmFeed::pollSysError(QList<AlarmEvent> *out)
{
    QList<DbRow> rows;
    if (!queryBatch(m_db,
                    QStringLiteral("SELECT \"LOCALID\", \"SITENAME\", \"SOURCENAME\", "
                                   "\"ERRORINFO\", \"STARTTIME\" FROM \"SYSERRORINFO\""),
                    QStringLiteral("LOCALID"), m_lastSysError, !m_initialPolled, &rows)) {
        return;
    }
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &row = rows.at(i);
        const qint64 localId = longOf(row.at(0));
        QString site = textOf(row.at(1));
        QString bay;
        resolvePlace(0, 0, PlaceRef(), &site, &bay);
        out->append(makeEvent(localId, kSysErrorTag, timeOf(row.at(4), 0), site, bay,
                              spaced(textOf(row.at(2)), textOf(row.at(3))), AlarmCategory::SystemComm));
        m_lastSysError = qMax(m_lastSysError, localId);
    }
}

void DbAlarmFeed::pollTickets(QList<AlarmEvent> *out)
{
    /* 操作票用 ID 作游标：执行中的票进「五防」，完成的票（带执行结果）同样进「五防」。 */
    QList<DbRow> rows;
    if (queryBatch(m_db,
                   QStringLiteral("SELECT \"ID\", \"WFEXECUTETICKETNAME\", \"SITEID\", \"BAYID\", "
                                  "\"RUNMODE\", \"STARTTIME\" FROM \"WFEXECUTETICKET\""),
                   QStringLiteral("ID"), m_lastExecTicket, !m_initialPolled, &rows)) {
        for (int i = 0; i < rows.size(); ++i) {
            const DbRow &row = rows.at(i);
            const qint64 id = longOf(row.at(0));
            QString site;
            QString bay;
            resolvePlace(longOf(row.at(2)), longOf(row.at(3)), PlaceRef(), &site, &bay);
            out->append(makeEvent(id, kExecTicketTag, timeOf(row.at(5), 0), site, bay,
                                  spaced(textOf(row.at(1)), textOf(row.at(4))), AlarmCategory::Wufang));
            m_lastExecTicket = qMax(m_lastExecTicket, id);
        }
    }
    rows.clear();
    /* 历史票另读执行结果（EXECUTERESULT，NUMBER），写在票名、运行方式（RUNMODE，文本）后面：
     * 「合成历史票1 合成运行方式 完成」。 */
    if (queryBatch(m_db,
                   QStringLiteral("SELECT \"ID\", \"WFHISTORYTICKETNAME\", \"SITEID\", \"BAYID\", "
                                  "\"RUNMODE\", \"STARTTIME\", \"EXECUTERESULT\" "
                                  "FROM \"WFHISTORYTICKET\""),
                   QStringLiteral("ID"), m_lastHistTicket, !m_initialPolled, &rows)) {
        for (int i = 0; i < rows.size(); ++i) {
            const DbRow &row = rows.at(i);
            const qint64 id = longOf(row.at(0));
            QString site;
            QString bay;
            resolvePlace(longOf(row.at(2)), longOf(row.at(3)), PlaceRef(), &site, &bay);
            const QString text = joinNonEmpty(QStringList() << textOf(row.at(1)) << textOf(row.at(4))
                                                            << executeResultText(row.at(6)));
            out->append(makeEvent(id, kHistTicketTag, timeOf(row.at(5), 0), site, bay, text,
                                  AlarmCategory::Wufang));
            m_lastHistTicket = qMax(m_lastHistTicket, id);
        }
    }
}

bool DbAlarmFeed::isCos(qint64 eventId) const
{
    return eventId > 0 && eventId % 10 == kCosTag;
}

bool DbAlarmFeed::lookupCos(qint64 localId, CosRef *ref) const
{
    if (m_db == nullptr || !m_db->isOpen()) {
        return false;
    }
    QList<DbRow> rows;
    QString error;
    if (!m_db->queryRows(QStringLiteral("SELECT \"YXID\", \"STARTTIME\", \"MSEC\", \"FLAGACK\" "
                                        "FROM \"HTCOSLOG\" WHERE \"LOCALID\" = ?"),
                         QList<DbParam>() << DbParam::integerParam(localId), &rows, &error)
        || rows.isEmpty() || rows.first().size() < 4 || rows.first().at(0).isNull()) {
        return false;
    }
    const DbRow &row = rows.first();
    ref->yxId = longOf(row.at(0));
    ref->timeTag = timeOf(row.at(1), longOf(row.at(2))).toMSecsSinceEpoch();
    ref->acked = longOf(row.at(3)) != 0;
    return true;
}

bool DbAlarmFeed::acknowledgeCos(qint64 eventId, const QString &person)
{
    if (m_ackSource == nullptr || !isCos(eventId)) {
        return false;
    }
    CosRef ref;
    if (m_cos.contains(eventId)) {
        ref = m_cos.value(eventId);
        if (ref.acked) {
            return false;
        }
    } else {
        if (!lookupCos(eventId / 10, &ref)) {
            return false;
        }
        // 库里已经确认过（别的人机、主接线图先确认了）：不再写队列，这一条在告警窗里也算确认。
        if (ref.acked) {
            return true;
        }
    }
    if (!m_ackSource->acknowledge(ref.yxId, ref.timeTag, person)) {
        return false;
    }
    if (m_cos.contains(eventId)) {
        m_cos[eventId].acked = true;
    }
    return true;
}

} // namespace client
} // namespace arp
