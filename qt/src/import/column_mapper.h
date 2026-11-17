#ifndef ARP_COLUMN_MAPPER_H
#define ARP_COLUMN_MAPPER_H

#include "import_allowed_tables.h"

#include <QMap>
#include <QString>
#include <QStringList>

namespace arp {
namespace import {

class ImportDocument;
class ImportRow;

/* 目标列写这两个名字时，按行所去的表换成该表自己的编号列、名称列（遥测是 YCSIGNALID、
 * YCSIGNALNAME，遥信是 YXSIGNALID、YXSIGNALNAME……），一份文件里混着几种点也能用一套映射。 */
const char kGenericIdColumn[] = "SIGNALID";
const char kGenericNameColumn[] = "SIGNALNAME";

/* 源列到目标列的映射。导入向导的映射页编辑它，校验和导入都按它改过的行做。
 * 目标列为空表示这一列不导入；源列没有映射项时照原名。SIGNAL_TYPE、TARGET_TABLE
 * 只用来分表，照原名留着。 */
class ColumnMapper {
public:
    ColumnMapper();

    void setSourceColumns(const QStringList &columns);
    QStringList sourceColumns() const;

    void setMapping(const QString &sourceColumn, const QString &targetColumn);
    QString targetForSource(const QString &sourceColumn) const;
    QMap<QString, QString> mappings() const;

    void suggestDefaults(AllowedTable table);

    /* 一行按映射改列名。两个源列写到同一个目标列、都有值且值不同时，conflicts 里记一句；
     * 先写的保留。conflicts 可以为空指针。没有任何源列（没配映射）时原样返回。 */
    ImportRow mapRow(const ImportRow &row, QStringList *conflicts) const;
    /* 整份文件按映射改，各行冲突写成「第 N 行：……」放进 problems（可以为空指针）。 */
    ImportDocument mapDocument(const ImportDocument &document, QStringList *problems) const;

private:
    QString resolvedTarget(const QString &sourceColumn, AllowedTable table, bool *skip) const;

    QStringList sourceColumns_;
    QMap<QString, QString> mapping_;
};

} // namespace import
} // namespace arp

#endif
