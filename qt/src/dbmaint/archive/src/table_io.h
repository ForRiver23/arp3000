#ifndef ARP_DBMAINT_TABLE_IO_H
#define ARP_DBMAINT_TABLE_IO_H

/* 备份、导出共用：把一张表（可带条件）逐行读进 ArchiveWriter；读几个数和版本标记。 */

#include "arp/db/database.h"
#include "arp/dbmaint/archive_types.h"
#include "arp/dbmaint/archive_writer.h"
#include "arp/dbmaint/table_catalog.h"
#include "sql_dialect.h"

#include <QList>
#include <QString>

namespace arp {
namespace dbmaint {

/* 进度：done、total 按行累计。 */
struct RowProgress {
    ArchiveProgress *sink = nullptr;
    qint64 done = 0;
    qint64 total = 0;
    bool cancelled() const;
    void step(const QString &text);
};

bool countRows(arp::db::Database *db, Dialect dialect, const CatalogTable &table, const QString &where,
               const QList<DbParam> &params, qint64 *count, QString *errorMessage);

bool dumpTable(arp::db::Database *db, Dialect dialect, const CatalogTable &table, const QString &where,
               const QList<DbParam> &params, ArchiveWriter *writer, RowProgress *progress,
               QString *errorMessage);

/* 程序名和版本，写进文件头。 */
QString programText();

bool fail(QString *errorMessage, const QString &text);

}  // namespace dbmaint
}  // namespace arp

#endif  // ARP_DBMAINT_TABLE_IO_H
