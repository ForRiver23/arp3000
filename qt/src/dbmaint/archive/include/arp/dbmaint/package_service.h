#ifndef ARP_DBMAINT_PACKAGE_SERVICE_H
#define ARP_DBMAINT_PACKAGE_SERVICE_H

#include "arp/dbmaint/archive_export.h"

/*
 * 导入导出配置数据：数据包（按表、按厂站、按模板选行，含二进制原样）和单表 CSV（人工编辑用）。
 * 做法见 docs/data/backup-design.md 第 3 节，用户 2026-11-14 确认。不做编号重排：导入保留文件里的编号。
 */

#include "arp/dbmaint/archive_types.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace arp {
namespace db {
class Database;
}

namespace dbmaint {

enum class PackageScopeKind { Tables, Site, Template };

struct PackageScope {
    PackageScopeKind kind = PackageScopeKind::Tables;
    QStringList tables;          // 按表：所选的表
    qint64 siteId = 0;           // 按厂站：厂站编号
    bool includeCommon = false;  // 按厂站：同时带公共表（标准类型、图元库等，整表）
};

/* 厂站（编号与名称），给界面选「按厂站」用。 */
struct SiteEntry {
    qint64 id = 0;
    QString name;
};
ARP_DBMAINT_ARCHIVE_EXPORT bool loadSites(arp::db::Database *db, QList<SiteEntry> *sites, QString *errorMessage);

/* 按厂站导出时带的表（有厂站列的按厂站过滤，设备、与或分量、CVT 经上级带出）。 */
ARP_DBMAINT_ARCHIVE_EXPORT QStringList siteScopeTables();
/* 按厂站导出时可选带上的公共表（整表）。 */
ARP_DBMAINT_ARCHIVE_EXPORT QStringList commonScopeTables();
/* 按模板导出的表（装置模型、装置模板、61850 模型，整表）。 */
ARP_DBMAINT_ARCHIVE_EXPORT QStringList templateScopeTables();
/* 一个范围实际导出的表，按表目录顺序。 */
ARP_DBMAINT_ARCHIVE_EXPORT QStringList packageTableNames(const PackageScope &scope);

ARP_DBMAINT_ARCHIVE_EXPORT bool exportPackage(arp::db::Database *db, const QString &path, const PackageScope &scope,
                   const QString &note, ArchiveProgress *progress, ArchiveSummary *summary,
                   QString *errorMessage);

/*
 * 主键冲突（库里已有同主键、内容不同的行）时怎么办。内容相同的行一律跳过。
 * 没有主键的表只能追加（Stop、Skip、Overwrite 都按追加）或整表替换（Replace）。
 * Replace：先删掉范围内的行（按厂站导出的包只删该厂站的行），再插入文件里的全部行。
 */
enum class ConflictPolicy { Stop, Skip, Overwrite, Replace };

struct TablePreview {
    QString table;
    bool hasPrimaryKey = true;
    qint64 fileRows = 0;
    qint64 newRows = 0;        // 库里没有这个主键
    qint64 sameRows = 0;       // 库里有，内容相同
    qint64 differentRows = 0;  // 库里有，内容不同（冲突）
    qint64 duplicateKeys = 0;  // 文件里主键重复
    QStringList problems;      // 校验不过的地方，最多列 20 条
    qint64 problemCount = 0;
};

struct ARP_DBMAINT_ARCHIVE_EXPORT ImportPreview {
    QList<TablePreview> tables;
    QStringList problems;  // 文件级的问题
    bool valid() const;    // 没有任何校验问题
    qint64 conflicts() const;
};

/* 导入前预览与校验（不写库）。 */
ARP_DBMAINT_ARCHIVE_EXPORT bool previewPackage(arp::db::Database *db, const QString &path, ImportPreview *preview,
                    ArchiveProgress *progress, QString *errorMessage);
/* 导入：一个事务里做完，任何失败（含校验不过、Stop 遇到冲突、取消）都整体回滚。 */
ARP_DBMAINT_ARCHIVE_EXPORT bool importPackage(arp::db::Database *db, const QString &path, ConflictPolicy policy,
                   ArchiveProgress *progress, ArchiveSummary *summary, QString *errorMessage);

/*
 * 单表 CSV：UTF-8 带 BOM（Excel 认得中文），第一行是原列名。NULL 写成空字段，空串写成 ""；
 * 二进制列写成「base64:」开头的文本。导入收带不带 BOM 的 UTF-8，不是 UTF-8 时报错。
 * 文件里可以只有部分列：插入时缺的列为 NULL，覆盖时只改文件里有的列。
 */
ARP_DBMAINT_ARCHIVE_EXPORT bool exportTableCsv(arp::db::Database *db, const QString &table, const QString &path,
                    ArchiveSummary *summary, QString *errorMessage);
ARP_DBMAINT_ARCHIVE_EXPORT bool previewTableCsv(arp::db::Database *db, const QString &table, const QString &path,
                     ImportPreview *preview, QString *errorMessage);
ARP_DBMAINT_ARCHIVE_EXPORT bool importTableCsv(arp::db::Database *db, const QString &table, const QString &path,
                    ConflictPolicy policy, ArchiveProgress *progress, ArchiveSummary *summary,
                    QString *errorMessage);
/* 不接库，把备份文件或数据包里的一张表转成 CSV（格式同上），现场不用另装软件就能看文件内容。 */
ARP_DBMAINT_ARCHIVE_EXPORT bool archiveTableToCsv(const QString &archivePath, const QString &table, const QString &csvPath,
                       ArchiveSummary *summary, QString *errorMessage);

}  // namespace dbmaint
}  // namespace arp

#endif  // ARP_DBMAINT_PACKAGE_SERVICE_H
