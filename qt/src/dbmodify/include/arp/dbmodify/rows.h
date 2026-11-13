#ifndef ARP_DBMODIFY_ROWS_H
#define ARP_DBMODIFY_ROWS_H

#include "arp/standby/column_values.h"

#include <QDateTime>
#include <QString>
#include <QVector>
#include <QtGlobal>

namespace arp {
namespace dbmodify {

// 可空列。空字符串按 Oracle 语义视为 NULL，不单独占一列。
template <typename T>
struct Nullable {
    bool isNull;
    T value;

    Nullable() : isNull(true), value() {}

    static Nullable null() {
        return Nullable();
    }

    static Nullable from(const T& v) {
        Nullable n;
        n.isNull = false;
        n.value = v;
        return n;
    }
};

// VARCHAR2 长度来自 db/ghlxagc-scada/source/oracle_structure.sql，按 QString 字符数计。
static const int kCfgModifyContentChars = 80;
static const int kCfgModifyUserChars = 80;
static const int kCfgSaveUserChars = 80;
static const int kCfgContentBeforeChars = 1024;
static const int kCfgContentAfterChars = 1024;
static const int kCfgModifyLogResChars = 80;
static const int kTableNameChars = 80;

// 写入已有列 DBMODIFYVERSION.MODIFYFLAG / MODIFYRESULT 的取值，不是新列。
// 取值统一定义在 arp/standby/column_values.h（与 dbsync 读的一致，待现场确认）。
// 同步次序以 RTMODIFYONLINE.UPDATEDBVERSION 为准。
static const qint64 kDbModifyFlagPublished = standby::kModifyFlagPublished;
static const qint64 kDbModifyResultSuccess = standby::kModifyResultSuccess;

// CFGMODIFYINDEXLOG
struct CfgModifyIndexLogRow {
    qint64 id;
    qint64 indexId;
    QDateTime modifyTime;
    Nullable<QString> modifyContent;
    qint64 saveHistory;
    QString modifyUser;
    QString saveUser;
    qint64 indexType;

    CfgModifyIndexLogRow()
        : id(0), indexId(0), saveHistory(0), indexType(0) {}
};

// CFGMODIFYLOG
struct CfgModifyLogRow {
    qint64 id;
    qint64 indexId;
    qint64 tableType;
    qint64 recordId;
    Nullable<QString> contentBefore;
    Nullable<QString> contentAfter;
    Nullable<QString> res;

    CfgModifyLogRow()
        : id(0), indexId(0), tableType(0), recordId(0) {}
};

// DBMODIFYVERSION。内存里只保留当前一行。
struct DbModifyVersionRow {
    qint64 id;
    Nullable<qint64> modifyFlag;
    Nullable<QDateTime> dbVersion;
    Nullable<qint64> modifyResult;

    DbModifyVersionRow() : id(0) {}
};

// RTMODIFYONLINE。ID 同时受主键 RTMODIFYONLINEID 约束。
struct RtModifyOnlineRow {
    qint64 id;
    qint64 tableType;
    Nullable<QString> tableName;
    qint64 recordId;
    Nullable<QDateTime> modifyTime;
    qint64 updateDbVersion;
    qint64 modifyType;
    qint64 dbType;

    RtModifyOnlineRow()
        : id(0),
          tableType(0),
          recordId(0),
          updateDbVersion(0),
          modifyType(0),
          dbType(0) {}
};

// TABLEMODIFYTIME
struct TableModifyTimeRow {
    qint64 tableId;
    Nullable<QString> tableName;
    Nullable<QDateTime> modifyTime;

    TableModifyTimeRow() : tableId(0) {}
};

// 一次在线改库里的一条记录。tableType 写入 TABLETYPE，tableId 写入 TABLEID。
struct OnlineModifyItem {
    qint64 tableType;
    qint64 tableId;
    Nullable<QString> tableName;
    qint64 recordId;
    qint64 modifyType;
    qint64 dbType;
    Nullable<QString> contentBefore;
    Nullable<QString> contentAfter;
    Nullable<QString> res;

    OnlineModifyItem()
        : tableType(0), tableId(0), recordId(0), modifyType(0), dbType(0) {}
};

// 一次提交共用一个版本号。时间留空则取当前时间，并截断到秒（Oracle DATE）。
struct OnlineModifyBatch {
    Nullable<QString> modifyContent;
    qint64 saveHistory;
    QString modifyUser;
    QString saveUser;
    qint64 indexType;
    Nullable<QDateTime> modifyTime;
    QVector<OnlineModifyItem> items;

    OnlineModifyBatch() : saveHistory(0), indexType(0) {}
};

// sinceVersion 是对端已有的 UPDATEDBVERSION。
// 日志只含更大的版本；DBMODIFYVERSION 与 TABLEMODIFYTIME 带上当前全部行。
struct VersionSyncSnapshot {
    qint64 sinceVersion;
    qint64 currentVersion;
    Nullable<DbModifyVersionRow> dbModifyVersion;
    QVector<CfgModifyIndexLogRow> indexLogs;
    QVector<CfgModifyLogRow> modifyLogs;
    QVector<RtModifyOnlineRow> onlineRows;
    QVector<TableModifyTimeRow> tableModifyTimes;

    VersionSyncSnapshot() : sinceVersion(0), currentVersion(0) {}
};

struct CommitResult {
    bool ok;
    QString message;
    qint64 version;

    CommitResult() : ok(false), version(0) {}

    static CommitResult success(qint64 version) {
        CommitResult result;
        result.ok = true;
        result.version = version;
        return result;
    }

    static CommitResult failure(const QString& message) {
        CommitResult result;
        result.ok = false;
        result.message = message;
        result.version = 0;
        return result;
    }
};

struct SyncResult {
    bool ok;
    QString message;
    VersionSyncSnapshot snapshot;

    SyncResult() : ok(false) {}

    static SyncResult success(const VersionSyncSnapshot& snapshot) {
        SyncResult result;
        result.ok = true;
        result.snapshot = snapshot;
        return result;
    }

    static SyncResult failure(const QString& message) {
        SyncResult result;
        result.ok = false;
        result.message = message;
        return result;
    }
};

struct ApplyResult {
    bool ok;
    QString message;
    qint64 version;

    ApplyResult() : ok(false), version(0) {}

    static ApplyResult success(qint64 version) {
        ApplyResult result;
        result.ok = true;
        result.version = version;
        return result;
    }

    static ApplyResult failure(const QString& message) {
        ApplyResult result;
        result.ok = false;
        result.message = message;
        result.version = 0;
        return result;
    }
};

}  // namespace dbmodify
}  // namespace arp

#endif
