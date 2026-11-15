#include "arp/report/report_history_reader.h"

#include "arp/hisstore/history_point.h"
#include "arp/hisstore/history_query.h"
#include "arp/hisstore/relational_backend.h"
#include "arp/hisstore/store_units.h"

#include "db_values.h"
#include "prefetch_backend.h"

#include <QObject>

namespace arp {
namespace report {

ReportHistoryReader::ReportHistoryReader(arp::db::Database *db)
    : m_db(db)
    , m_loaded(false)
{
    if (db != nullptr) {
        m_relational.reset(new hisstore::RelationalBackend(db));
        m_prefetch.reset(new PrefetchBackend(m_relational.get()));
        m_query.reset(new hisstore::HistoryQuery(m_prefetch.get()));
    }
}

ReportHistoryReader::~ReportHistoryReader()
{
}

bool ReportHistoryReader::loadRegistrations(QString *error)
{
    if (m_loaded) {
        return true;
    }
    if (!dbReady(m_db, error)) {
        return false;
    }
    const QStringList columns = QStringList()
                                << QStringLiteral("ID") << QStringLiteral("SIGTYPE") << QStringLiteral("SIGID")
                                << QStringLiteral("SIGNAME") << QStringLiteral("STOREMODE")
                                << QStringLiteral("STOREPERIOD") << QStringLiteral("SITENAME")
                                << QStringLiteral("BAYNAME") << QStringLiteral("EQUIPNAME");
    QList<DbRow> rows;
    if (!m_db->queryRows(QStringLiteral("SELECT %1 FROM %2 ORDER BY %3")
                             .arg(dbNameList(columns), dbName(QStringLiteral("HTDAYSTORE")),
                                  dbName(QStringLiteral("ID"))),
                         QList<DbParam>(), &rows, error)) {
        return false;
    }
    m_registrations.clear();
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &row = rows.at(i);
        HTDAYSTORE item;
        item.ID = dbInteger(row.at(0));
        item.SIGTYPE = dbInteger(row.at(1));
        item.SIGID = dbInteger(row.at(2));
        item.SIGNAME = row.at(3).text();
        item.STOREMODE = dbInteger(row.at(4));
        item.STOREPERIOD = dbInteger(row.at(5));
        item.SITENAME = row.at(6).text();
        item.BAYNAME = row.at(7).text();
        item.EQUIPNAME = row.at(8).text();
        m_registrations.append(item);
    }
    m_loaded = true;
    return true;
}

bool ReportHistoryReader::registrations(QList<HTDAYSTORE> *out, QString *error)
{
    if (!loadRegistrations(error)) {
        return false;
    }
    *out = m_registrations;
    return true;
}

bool ReportHistoryReader::resolve(qint64 linkId, qint64 signalId, int sigType, HTDAYSTORE *out,
                                  bool *found, QString *error)
{
    *found = false;
    if (!loadRegistrations(error)) {
        return false;
    }
    for (int i = 0; i < m_registrations.size(); ++i) {
        const HTDAYSTORE &item = m_registrations.at(i);
        if (linkId > 0) {
            if (item.ID == linkId) {
                *out = item;
                *found = true;
                return true;
            }
            continue;
        }
        if (item.SIGID != signalId || item.SIGTYPE != sigType) {
            continue;
        }
        const bool minute = item.STOREMODE == hisstore::kStoreMinute;
        if (!*found || (minute && out->STOREMODE != hisstore::kStoreMinute)) {
            *out = item;
            *found = true;
        }
    }
    return true;
}

bool ReportHistoryReader::prefetch(qint64 linkId, int storeMode, qint64 fromMs, qint64 toMs,
                                   QString *error)
{
    if (m_prefetch == nullptr) {
        return dbReady(m_db, error);
    }
    return m_prefetch->prefetch(linkId, storeMode, fromMs, toMs, error);
}

bool ReportHistoryReader::prefetch(const QList<qint64> &linkIds, int storeMode, qint64 fromMs, qint64 toMs,
                                   QString *error)
{
    if (m_prefetch == nullptr) {
        return dbReady(m_db, error);
    }
    return m_prefetch->prefetchMany(linkIds, storeMode, fromMs, toMs, error);
}

bool ReportHistoryReader::valueAt(qint64 linkId, int storeMode, qint64 timeMs, double *value, bool *ok,
                                  QString *error)
{
    *ok = false;
    if (m_query == nullptr) {
        return dbReady(m_db, error);
    }
    hisstore::HistoryPoint point;
    bool found = false;
    if (!m_query->valueAt(linkId, storeMode, timeMs, &point, &found, error)) {
        return false;
    }
    if (found && hisstore::isGoodPoint(point)) {
        *value = point.value;
        *ok = true;
    }
    return true;
}

bool ReportHistoryReader::energyDelta(qint64 linkId, int storeMode, qint64 fromMs, qint64 toMs,
                                      hisstore::EnergyDelta *out, QString *error)
{
    if (m_query == nullptr) {
        return dbReady(m_db, error);
    }
    return m_query->energyDelta(linkId, storeMode, fromMs, toMs, out, error);
}

bool ReportHistoryReader::aggregate(qint64 linkId, int storeMode, qint64 fromMs, qint64 toMs,
                                    hisstore::HistoryAggregate *out, QString *error)
{
    if (m_query == nullptr) {
        return dbReady(m_db, error);
    }
    return m_query->aggregate(linkId, storeMode, fromMs, toMs, out, nullptr, error);
}

} // namespace report
} // namespace arp
