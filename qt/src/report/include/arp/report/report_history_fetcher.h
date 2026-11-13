#ifndef ARP_REPORT_REPORT_HISTORY_FETCHER_H
#define ARP_REPORT_REPORT_HISTORY_FETCHER_H

#include "arp/report/report_db_callbacks.h"
#include "arp/report/report_document.h"

#include <QDate>
#include <QString>

namespace arp {
namespace report {

struct HistorySample {
    bool ok;
    double value;
    QString raw;

    HistorySample()
        : ok(false)
        , value(0.0)
    {
    }
};

class ReportHistoryFetcher {
public:
    explicit ReportHistoryFetcher(const ReportDbCallbacks *callbacks);

    HistorySample fetchForCell(const ReportCell &cell, const REPORTINFOU &meta, const QDate &periodDate,
                               QString *error) const;

    HistorySample parseHistoryRow(int valueType, const QString &columnValue) const;

private:
    const ReportDbCallbacks *m_callbacks;

    QString sqlForValueType(int valueType) const;
    QString dateLiteral(const QDate &date) const;
};

} // namespace report
} // namespace arp

#endif
