#ifndef ARP_DBMAINT_SERVICE_H
#define ARP_DBMAINT_SERVICE_H

#include "dbmaint_progress.h"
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
/*
 * 写回系统参数（SYSINFOTABLE 一行）。会话背后有 arp_db 连接时经在线修改统一入口提交：
 * 数据与版本记录在一个事务里，修改人是 operatorName（空时写「数据库维护」）。
 * 改库版本（DBMODIFYVERSION）不在这里手写，由统一入口维护。
 */
bool writeCfgVersion(Session *session,
                     const QString &id,
                     const QString &version,
                     const QString &when,
                     const QString &operatorName,
                     QString *errorMessage);
bool writeRetention(Session *session,
                    const QString &id,
                    const QString &years,
                    const QString &operatorName,
                    QString *errorMessage);

bool previewCleanup(Session *session, const QDate &today, CleanupPlan *plan, QString *errorMessage);
bool runCleanup(Session *session,
                const CleanupPlan &plan,
                const QStringList &tables,
                ProgressSink *progress,
                QString *summary,
                QString *errorMessage);

bool loadHistory(Session *session,
                 const QString &table,
                 SqlResult *result,
                 int *total,
                 QString *errorMessage);

} // namespace dbmaint
} // namespace arp

#endif
