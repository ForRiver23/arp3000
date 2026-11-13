#ifndef ARP_REPORT_REPORT_HISTORY_FETCHER_H
#define ARP_REPORT_REPORT_HISTORY_FETCHER_H

#include <QDate>
#include <QString>

namespace arp {

namespace db {
class Database;
}

namespace report {

struct ReportCell;

struct HistorySample {
    bool ok;
    double value;

    HistorySample()
        : ok(false)
        , value(0.0)
    {
    }
};

/* 从 HTDAYSTORE_DATA 的日统计列取一个单元格的值。 */
class ReportHistoryFetcher {
public:
    explicit ReportHistoryFetcher(arp::db::Database *db);

    HistorySample fetchForCell(const ReportCell &cell, const QDate &periodDate, QString *error) const;

private:
    arp::db::Database *m_db;
};

} // namespace report
} // namespace arp

#endif
