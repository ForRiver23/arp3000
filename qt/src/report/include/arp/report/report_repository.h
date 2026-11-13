#ifndef ARP_REPORT_REPORT_REPOSITORY_H
#define ARP_REPORT_REPORT_REPOSITORY_H

#include "arp/report/report_db_callbacks.h"
#include "arp/report/report_document.h"

#include <QVector>

namespace arp {
namespace report {

class ReportRepository {
public:
    explicit ReportRepository(const ReportDbCallbacks *callbacks);

    bool loadReport(qint64 reportId, ReportDocument *document, QString *error) const;
    bool saveReport(const ReportDocument &document, QString *error) const;

private:
    const ReportDbCallbacks *m_callbacks;

    bool loadMeta(qint64 reportId, REPORTINFOU *meta, QString *error) const;
    bool loadCells(qint64 reportId, QVector<CELLINFOU> *cells, QString *error) const;
    bool loadTimeCells(qint64 reportId, QVector<RPTTIMECELLU> *cells, QString *error) const;

    QString sqlEscape(const QString &value) const;
};

} // namespace report
} // namespace arp

#endif
