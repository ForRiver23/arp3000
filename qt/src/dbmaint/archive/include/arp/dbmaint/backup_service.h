#ifndef ARP_DBMAINT_BACKUP_SERVICE_H
#define ARP_DBMAINT_BACKUP_SERVICE_H

#include "arp/dbmaint/archive_export.h"

/*
 * 备份与恢复（逻辑备份，经 arp_db，四种库之间可互相恢复）。做法见 docs/data/backup-design.md
 * 第 4、5 节，用户 2026-11-14 确认。
 */

#include "arp/dbmaint/archive_types.h"

#include <QDateTime>
#include <QString>

namespace arp {
namespace db {
class Database;
}

namespace dbmaint {

/* 仅配置（缺省）：除历史与日志外的全部业务表；配置和历史：139 张全部。 */
enum class BackupScope { ConfigOnly, ConfigAndHistory };

struct BackupOptions {
    BackupScope scope = BackupScope::ConfigOnly;
    QString note;
};

/*
 * 备份到 path（先写 .part，完成后改名）。配置表在一个只读事务里读；开始和结束各读一次
 * DBMODIFYVERSION、TABLEMODIFYTIME，不同就判定备份期间配置被修改，备份失败。
 * DBMODIFYVERSION 显示有未完成的在线修改时不开始。取消或失败时不留下文件。
 */
ARP_DBMAINT_ARCHIVE_EXPORT bool backupDatabase(arp::db::Database *db, const QString &path, const BackupOptions &options,
                    ArchiveProgress *progress, ArchiveSummary *summary, QString *errorMessage);

/* 覆盖当前库：先自动备份同一范围（safetyBackupPath 必填）；恢复到空库：范围内的表都要为空。 */
enum class RestoreTarget { Overwrite, EmptyDatabase };

struct RestoreOptions {
    RestoreTarget target = RestoreTarget::Overwrite;
    QString safetyBackupPath;
};

/* 备份文件的缺省文件名：「库名-YYYYMMDD-HHMMSS.arpbak」，库名取连接配置的库名（文件路径取文件名）。 */
ARP_DBMAINT_ARCHIVE_EXPORT QString defaultBackupFileName(const arp::db::Database &db, const QDateTime &when);

/* 只读清单（不解压数据），给界面列出备份文件、恢复前预览用。 */
ARP_DBMAINT_ARCHIVE_EXPORT bool inspectArchive(const QString &path, ArchiveManifest *manifest, QString *errorMessage);
/* 完整校验：逐块解压，核对整文件和每张表的校验和与行数。 */
ARP_DBMAINT_ARCHIVE_EXPORT bool verifyArchive(const QString &path, ArchiveProgress *progress, QString *errorMessage);

/*
 * 恢复：完整校验 → （覆盖时）自动备份 → 一个事务里逐表 DELETE 再参数化 INSERT，每表核对行数
 * → 把 DBMODIFYVERSION 的版本时间改成恢复时刻、标成已发布且成功（让备机重新同步）→ 提交。
 * 任何一步失败或取消都整体回滚。需要支持事务的驱动（ABI 版本 3）。
 */
ARP_DBMAINT_ARCHIVE_EXPORT bool restoreDatabase(arp::db::Database *db, const QString &path, const RestoreOptions &options,
                     ArchiveProgress *progress, ArchiveSummary *summary, QString *errorMessage);

}  // namespace dbmaint
}  // namespace arp

#endif  // ARP_DBMAINT_BACKUP_SERVICE_H
