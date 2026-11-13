#ifndef ARP_REPORT_REPORT_RUN_ENGINE_H
#define ARP_REPORT_REPORT_RUN_ENGINE_H

#include "arp/report/report_document.h"
#include "arp/report/report_history_fetcher.h"

#include <QDate>

namespace arp {
namespace report {

class ReportRunEngine {
public:
    ReportRunEngine(ReportDocument *document, arp::db::Database *db);

    bool runForDate(const QDate &date, QString *error);

private:
    void fillSignalCells(const QDate &date, QString *error);

    ReportDocument *m_document;
    ReportHistoryFetcher m_history;
};

} // namespace report
} // namespace arp

#endif
