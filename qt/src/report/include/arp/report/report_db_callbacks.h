#ifndef ARP_REPORT_REPORT_DB_CALLBACKS_H
#define ARP_REPORT_REPORT_DB_CALLBACKS_H

/*
 * 持久化经 operate/db 注入；arp_report 只链 Qt5::Core 与 Qt5::Widgets。
 * 宿主在 studio 侧用 arp::db::Database 适配下列回调。口令仅从环境变量 ARP_DB_PASSWORD 读取。
 */

#include <QtGlobal>

namespace arp {
namespace report {

typedef int (*ReportDbExecFn)(void *context, const char *sqlUtf8, char *errorOut, int errorOutBytes);

typedef int (*ReportDbQueryRowFn)(void *context,
                                  int columnCount,
                                  const char *const *columnNames,
                                  const char *const *values);

typedef int (*ReportDbQueryFn)(void *context,
                               const char *sqlUtf8,
                               ReportDbQueryRowFn rowFn,
                               char *errorOut,
                               int errorOutBytes);

struct ReportDbCallbacks {
    void *context;
    ReportDbExecFn exec;
    ReportDbQueryFn query;
    int (*beginBatch)(void *context);
    int (*endBatch)(void *context, int commit);
};

bool reportDbExec(const ReportDbCallbacks *callbacks, const QString &sql, QString *error);
bool reportDbQuery(const ReportDbCallbacks *callbacks, const QString &sql,
                   ReportDbQueryRowFn rowFn, QString *error);

} // namespace report
} // namespace arp

#endif
