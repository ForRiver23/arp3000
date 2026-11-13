#include "arp/report/report_history_fetcher.h"

#include "arp/report/report_cell.h"
#include "arp/report/report_constants.h"

#include "db_values.h"

#include <QDateTime>
#include <QTime>

namespace arp {
namespace report {

namespace {

QString statColumn(int valueType)
{
    switch (valueType) {
    case kValueTypeMax:
        return QStringLiteral("MAXVALUE");
    case kValueTypeMin:
        return QStringLiteral("MINVALUE");
    case kValueTypeSum:
        return QStringLiteral("SUMVALUE");
    default:
        return QStringLiteral("AVGVALUE");
    }
}

} // namespace

ReportHistoryFetcher::ReportHistoryFetcher(arp::db::Database *db)
    : m_db(db)
{
}

HistorySample ReportHistoryFetcher::fetchForCell(const ReportCell &cell, const QDate &periodDate,
                                                 QString *error) const
{
    HistorySample sample;
    if (cell.cellType != kCellTypeSignal || cell.linkId <= 0 || !dbReady(m_db, error)) {
        return sample;
    }
    const QString ymd = QDateTime(periodDate, QTime(0, 0)).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    QList<DbRow> rows;
    QList<DbParam> params;
    params << DbParam::integerParam(cell.linkId) << DbParam::text(ymd);
    if (!m_db->queryRows(QStringLiteral("SELECT %1 FROM %2 WHERE %3 = ? AND %4 = ?")
                             .arg(dbName(statColumn(cell.valueType)), dbName(QStringLiteral("HTDAYSTORE_DATA")),
                                  dbName(QStringLiteral("LINKID")), dbName(QStringLiteral("YMD"))),
                         params, &rows, error)) {
        return sample;
    }
    if (!rows.isEmpty()) {
        sample.value = dbReal(rows.at(0).at(0), &sample.ok);
    }
    return sample;
}

} // namespace report
} // namespace arp
