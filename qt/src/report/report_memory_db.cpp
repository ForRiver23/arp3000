#include "report_memory_db.h"

#include <QHash>
#include <QString>
#include <QVector>

namespace arp {
namespace report {

namespace {

struct MemoryDbState {
    QHash<QString, QString> history;
};

MemoryDbState g_state;

int memExec(void *context, const char *sqlUtf8, char *errorOut, int errorOutBytes)
{
    Q_UNUSED(context);
    Q_UNUSED(sqlUtf8);
    if (errorOut != 0 && errorOutBytes > 0) {
        errorOut[0] = '\0';
    }
    return 0;
}

int memQuery(void *context, const char *sqlUtf8, ReportDbQueryRowFn rowFn, char *errorOut, int errorOutBytes)
{
    Q_UNUSED(context);
    const QString sql = QString::fromUtf8(sqlUtf8 == 0 ? "" : sqlUtf8).toUpper();
    if (sql.contains(QString::fromUtf8("HTDAYSTORE_DATA"))) {
        const char *names[] = {"AVGVALUE"};
        const char *values[] = {"12.5"};
        if (rowFn != 0) {
            rowFn(&g_state, 1, names, values);
        }
        if (errorOut != 0 && errorOutBytes > 0) {
            errorOut[0] = '\0';
        }
        return 0;
    }
    if (sql.contains(QString::fromUtf8("FROM REPORTINFOU")) || sql.contains(QString::fromUtf8("FROM REPORTMODEL"))) {
        const char *names[] = {"REPORTID",      "REPORTNAME",     "REPORTTYPE", "ROWDATA", "COLDATA",
                               "ROWQUERY",      "COLQUERY",       "SITEID"};
        const char *values[] = {"1", "SampleDailyReport", "1", "24", "8", "1", "0", "1"};
        if (rowFn != 0) {
            rowFn(&g_state, 8, names, values);
        }
    }
    if (errorOut != 0 && errorOutBytes > 0) {
        errorOut[0] = '\0';
    }
    return 0;
}

} // namespace

ReportDbCallbacks memoryReportDbCallbacks()
{
    ReportDbCallbacks cb;
    cb.context = &g_state;
    cb.exec = memExec;
    cb.query = memQuery;
    cb.beginBatch = 0;
    cb.endBatch = 0;
    return cb;
}

} // namespace report
} // namespace arp
