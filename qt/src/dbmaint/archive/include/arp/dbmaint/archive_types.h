#ifndef ARP_DBMAINT_ARCHIVE_TYPES_H
#define ARP_DBMAINT_ARCHIVE_TYPES_H

#include "arp/dbmaint/archive_export.h"

/*
 * 备份文件和数据包共用的类型。文件格式见 docs/data/backup-design.md 第 2 节和本模块 README。
 */

#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QtGlobal>

namespace arp {
namespace dbmaint {

/* 进度与取消。done、total 按行计；cancelled() 为真时操作尽快停下并回滚。 */
class ARP_DBMAINT_ARCHIVE_EXPORT ArchiveProgress {
public:
    virtual ~ArchiveProgress() {}
    virtual void report(qint64 done, qint64 total, const QString &text) = 0;
    virtual bool cancelled() const = 0;
};

/* 备份文件（整表快照，恢复时整表替换）还是数据包（选出的行，导入时按主键合并）。 */
enum class ArchivePurpose { Backup, Package };

struct ArchiveTableInfo {
    QString name;
    QStringList columns;
    qint64 rows = 0;
    QString sha256;  // 本表行数据（解压后）的 SHA-256，十六进制
};

/*
 * 清单。scope 记录范围：kind 为 config（仅配置）、all（配置和历史）、tables（按表）、
 * site（按厂站，带 siteId 与 common）、template（模板）；tables 列出所选的表。
 */
struct ARP_DBMAINT_ARCHIVE_EXPORT ArchiveManifest {
    int formatVersion = 0;
    ArchivePurpose purpose = ArchivePurpose::Backup;
    QDateTime created;  // UTC
    QString sourceDriver;
    QString schemaVersion;
    QString program;
    QString note;
    QJsonObject scope;
    QList<ArchiveTableInfo> tables;

    qint64 totalRows() const;
    const ArchiveTableInfo *findTable(const QString &name) const;
};

/* 一次备份、恢复、导出、导入的结果摘要。 */
struct ArchiveSummary {
    QString path;
    int tables = 0;
    qint64 rows = 0;
    qint64 inserted = 0;
    qint64 updated = 0;
    qint64 skipped = 0;
    qint64 deleted = 0;
    QString safetyBackupPath;  // 恢复前自动备份的文件
};

}  // namespace dbmaint
}  // namespace arp

#endif  // ARP_DBMAINT_ARCHIVE_TYPES_H
