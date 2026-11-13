#ifndef ARP_REPORT_REPORT_RUN_ENGINE_H
#define ARP_REPORT_REPORT_RUN_ENGINE_H

#include "arp/report/report_document.h"
#include "arp/report/report_formula_engine.h"
#include "arp/report/report_history_fetcher.h"

#include <QDate>

namespace arp {
namespace report {

class ReportRunEngine {
public:
  ReportRunEngine(ReportDocument *document, const ReportDbCallbacks *callbacks);

  bool runForDate(const QDate &date, QString *error);

private:
    ReportDocument *m_document;
    ReportHistoryFetcher m_history;

  void fillSignalCells(const QDate &date, QString *error);
  void fillFormulaCells();
  QString formatNumber(double value, int decimals) const;
};

} // namespace report
} // namespace arp

#endif
