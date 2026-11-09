#ifndef ARP_DBMAINT_SERVICE_H
#define ARP_DBMAINT_SERVICE_H

#include "dbmaint_hooks.h"
#include "dbmaint_session.h"

#include <QDate>
#include <QString>
#include <QStringList>
#include <QVector>

namespace arp {
namespace dbmaint {

struct UpgradeView {
    bool hasSys;
    QString sysId;
    QString cfgVersion;
    QString updateTime;
    QString version;
    QString years;
    bool hasDb;
    QString dbId;
    QString modifyFlag;
    QString dbVersion;
    QString modifyResult;

    UpgradeView()
        : hasSys(false)
        , hasDb(false) {
    }
};

struct CleanupItem {
    QString table;
    QString title;
    QString note;
    int totalCount;
    int deleteCount;
    bool selectable;

    CleanupItem()
        : totalCount(0)
        , deleteCount(0)
        , selectable(false) {
    }
};

struct CleanupPlan {
    QString sysId;
    QString yearsText;
    int years;
    QString cutoff;
    bool canDelete;
    QString blockReason;
    QVector<CleanupItem> items;

    CleanupPlan()
        : years(0)
        , canDelete(false) {
    }
};

bool loadUpgrade(Session *session, UpgradeView *view, QString *errorMessage);
bool writeCfgVersion(Session *session,
                     const QString &id,
                     const QString &version,
                     const QString &when,
                     QString *errorMessage);
bool writeDbVersion(Session *session,
                    const QString &id,
                    const QString &flag,
                    const QString &when,
                    const QString &result,
                    QString *errorMessage);
bool writeRetention(Session *session,
                    const QString &id,
                    const QString &years,
                    QString *errorMessage);

bool previewCleanup(Session *session, const QDate &today, CleanupPlan *plan, QString *errorMessage);
bool runCleanup(Session *session,
                const CleanupPlan &plan,
                const QStringList &tables,
                ProgressSink *progress,
                QString *summary,
                QString *errorMessage);

bool previewImportFile(const QString &table,
                       const QString &path,
                       SqlResult *preview,
                       int *total,
                       QString *errorMessage);
bool runImport(Session *session,
               MaintenanceHooks *hooks,
               const QString &table,
               const QString &path,
               ProgressSink *progress,
               QString *summary,
               QString *errorMessage);

bool previewExport(Session *session,
                   const QString &table,
                   SqlResult *preview,
                   int *total,
                   QString *errorMessage);
bool runExport(Session *session,
               MaintenanceHooks *hooks,
               const QString &table,
               const QString &path,
               ProgressSink *progress,
               QString *summary,
               QString *errorMessage);

bool loadHistory(Session *session,
                 const QString &table,
                 SqlResult *result,
                 int *total,
                 QString *errorMessage);
bool loadBackupJobs(Session *session, SqlResult *result, int *total, QString *errorMessage);

bool loadTableRows(const QString &text,
                   const QString &table,
                   QStringList *columns,
                   QVector<QVector<SqlValue> > *rows,
                   QString *errorMessage);

} // namespace dbmaint
} // namespace arp

#endif
