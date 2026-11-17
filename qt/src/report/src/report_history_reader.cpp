#include "arp/report/report_history_reader.h"

#include "arp/hisstore/history_point.h"
#include "arp/hisstore/history_query.h"
#include "arp/hisstore/history_backend.h"
#include "arp/hisstore/history_store_config.h"

#include "db_values.h"
#include "prefetch_backend.h"

#include <QObject>

namespace arp {
namespace report {

namespace {

/* 没有历史后端时的结论：没连配置库按原来报；后端没建起来（如 ClickHouse 的口令环境变量没设）报原因。 */
bool backendMissing(arp::db::Database *db, const QString &backendError, QString *error)
{
    if (!dbReady(db, error)) {
        return false;
    }
    if (!backendError.isEmpty()) {
        if (error != nullptr) {
            *error = backendError;
        }
        return false;
    }
    return true;
}

} // namespace

ReportHistoryReader::ReportHistoryReader(arp::db::Database *db)
    : m_db(db)
    , m_loaded(false)
{
    if (db != nullptr) {
        m_backend = hisstore::createHistoryBackend(hisstore::defaultHistoryStore(), db,
                                                   &m_backendError);
        if (m_backend) {
            m_prefetch.reset(new PrefetchBackend(m_backend.get()));
            m_query.reset(new hisstore::HistoryQuery(m_prefetch.get()));
        }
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
    if (!m_registrations.load(m_db, error)) {
        return false;
    }
    m_loaded = true;
    return true;
}

bool ReportHistoryReader::registrations(QList<HTDAYSTORE> *out, QString *error)
{
    if (!loadRegistrations(error)) {
        return false;
    }
    *out = m_registrations.all();
    return true;
}

bool ReportHistoryReader::resolve(qint64 linkId, qint64 signalId, int sigType, HTDAYSTORE *out,
                                  bool *found, QString *error)
{
    *found = false;
    if (!loadRegistrations(error)) {
        return false;
    }
    const HTDAYSTORE *item = linkId > 0 ? m_registrations.find(linkId)
                                        : m_registrations.findSignal(sigType, signalId);
    if (item != nullptr) {
        *out = *item;
        *found = true;
    }
    return true;
}

bool ReportHistoryReader::prefetch(qint64 linkId, int storeMode, qint64 fromMs, qint64 toMs,
                                   QString *error)
{
    if (m_prefetch == nullptr) {
        return backendMissing(m_db, m_backendError, error);
    }
    return m_prefetch->prefetch(linkId, storeMode, fromMs, toMs, error);
}

bool ReportHistoryReader::prefetch(const QList<qint64> &linkIds, int storeMode, qint64 fromMs, qint64 toMs,
                                   QString *error)
{
    if (m_prefetch == nullptr) {
        return backendMissing(m_db, m_backendError, error);
    }
    return m_prefetch->prefetchMany(linkIds, storeMode, fromMs, toMs, error);
}

bool ReportHistoryReader::valueAt(qint64 linkId, int storeMode, qint64 timeMs, double *value, bool *ok,
                                  QString *error)
{
    *ok = false;
    if (m_query == nullptr) {
        return backendMissing(m_db, m_backendError, error);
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
        return backendMissing(m_db, m_backendError, error);
    }
    return m_query->energyDelta(linkId, storeMode, fromMs, toMs, out, error);
}

bool ReportHistoryReader::aggregate(qint64 linkId, int storeMode, qint64 fromMs, qint64 toMs,
                                    hisstore::HistoryAggregate *out, QString *error)
{
    if (m_query == nullptr) {
        return backendMissing(m_db, m_backendError, error);
    }
    return m_query->aggregate(linkId, storeMode, fromMs, toMs, out, nullptr, error);
}

} // namespace report
} // namespace arp
