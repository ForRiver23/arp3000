#ifndef ARP_REPORT_REPORT_ARCHIVE_H
#define ARP_REPORT_REPORT_ARCHIVE_H

#include "arp/report/export.h"
#include "arp/report/report_schema.h"

#include <QList>
#include <QString>
#include <QtGlobal>

namespace arp {

namespace db {
class Database;
}

namespace report {

class ReportDocument;
class ReportPeriod;

/*
 * 报表运行结果存档，写 WEBREPORT（见 report_schema.h 里对各列用法的说明）。
 * 经 arp::db::Database，全部用绑定参数；日期占位符在 oracle、dameng 下是 TO_DATE。
 */
class ARP_REPORT_EXPORT ReportArchive {
public:
    explicit ReportArchive(arp::db::Database *db);

    /*
     * 存一次运行结果：WEBFILE 是 ReportExporter::toHtml 的运行结果。编号取 WEBREPORT.ID 最大值加一。
     * operTime 是存档时间（DATE_OPER），无效时取当前时间。
     */
    bool archiveRun(const ReportDocument &document, const ReportPeriod &period, qint64 *archiveId,
                    QString *error, const QDateTime &operTime = QDateTime());

    /* 某张报表的存档，按存档时间倒序，不带 WEBFILE。 */
    bool listArchives(qint64 reportId, QList<WEBREPORT> *out, QString *error);

    bool loadArchive(qint64 archiveId, WEBREPORT *out, QString *error);

private:
    ReportArchive(const ReportArchive &) = delete;
    ReportArchive &operator=(const ReportArchive &) = delete;

    arp::db::Database *m_db;
};

} // namespace report
} // namespace arp

#endif
