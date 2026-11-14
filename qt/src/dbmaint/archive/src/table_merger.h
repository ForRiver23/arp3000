#ifndef ARP_DBMAINT_TABLE_MERGER_H
#define ARP_DBMAINT_TABLE_MERGER_H

/*
 * 把文件里一张表的行并入库：逐行校验、按主键查库里有没有、比对内容，按冲突策略插入、更新或跳过。
 * apply 为假时只统计（预览），不写库。数据包导入和 CSV 导入共用。
 */

#include "arp/db/database.h"
#include "arp/dbmaint/package_service.h"
#include "arp/dbmaint/table_catalog.h"
#include "sql_dialect.h"

#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

namespace arp {
namespace dbmaint {

class TableMerger {
public:
    TableMerger(arp::db::Database *db, Dialect dialect, const CatalogTable &table, ConflictPolicy policy,
                bool apply);

    /* fileColumns 必须都在表里；缺的非空列记为问题。Replace 且 apply 时先按 where 删行。 */
    bool start(const QStringList &fileColumns, const QString &replaceWhere, const QList<DbParam> &replaceParams,
               QString *errorMessage);
    bool add(const DbRow &row, QString *errorMessage);

    const TablePreview &preview() const { return m_preview; }
    qint64 inserted() const { return m_inserted; }
    qint64 updated() const { return m_updated; }
    qint64 skipped() const { return m_skipped; }
    qint64 deleted() const { return m_deleted; }

private:
    void problem(const QString &text);
    bool validate(const DbRow &row);
    bool lookup(const DbRow &row, bool *exists, bool *same, QString *errorMessage);
    bool insertRow(const DbRow &row, QString *errorMessage);
    bool updateRow(const DbRow &row, QString *errorMessage);
    QList<DbParam> params(const DbRow &row, const QVector<int> &filePositions) const;

    arp::db::Database *m_db;
    Dialect m_dialect;
    const CatalogTable &m_table;
    ConflictPolicy m_policy;
    bool m_apply;
    QVector<int> m_columns;      // 文件第 i 列在表里的下标
    QVector<int> m_keyPositions;  // 主键列在文件行里的位置
    QVector<int> m_keyColumns;    // 主键列在表里的下标
    QVector<int> m_valuePositions;  // 非主键列在文件行里的位置（覆盖时更新这些列）
    QSet<QByteArray> m_seenKeys;
    TablePreview m_preview;
    QString m_title;  // 业务名称，写进提示和错误
    qint64 m_inserted = 0;
    qint64 m_updated = 0;
    qint64 m_skipped = 0;
    qint64 m_deleted = 0;
};

}  // namespace dbmaint
}  // namespace arp

#endif  // ARP_DBMAINT_TABLE_MERGER_H
