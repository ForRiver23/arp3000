#ifndef ARP_STUDIO_SCHEMA_H
#define ARP_STUDIO_SCHEMA_H

#include "arp/studio/export.h"

#include <QString>
#include <QVector>

namespace arp {
namespace studio {

enum class ColumnKind {
    Number = 0,
    Text = 1,
    Date = 2,
    Blob = 3
};

struct ColumnDef {
    ColumnDef()
        : kind(ColumnKind::Text),
          notNull(false),
          length(0),
          hasDefault(false) {}

    QString name;
    QString sqlType;
    ColumnKind kind;
    bool notNull;
    int length;
    bool hasDefault;
    QString defaultValue;
};

struct ARP_STUDIO_CORE_EXPORT TableDef {
    QString name;
    QString primaryKey;
    QVector<ColumnDef> columns;
    int indexOf(const QString& column) const;
};

ARP_STUDIO_CORE_EXPORT const QVector<TableDef>& studioTables();
ARP_STUDIO_CORE_EXPORT const TableDef* findTable(const QString& name);

/* 二次设备模板点表的列。表名是 CFGUNITMODEL.UNITMODELNAME，每个模板一张；name 为空，按 ID 排序。 */
ARP_STUDIO_CORE_EXPORT const TableDef& unitModelPointTable();

ARP_STUDIO_CORE_EXPORT bool isDecimalText(const QString& text);
ARP_STUDIO_CORE_EXPORT QString canonicalInteger(const QString& text, bool* ok);
ARP_STUDIO_CORE_EXPORT QString canonicalNumber(const QString& text, bool* ok);
ARP_STUDIO_CORE_EXPORT bool isDateText(const QString& text);

}  // namespace studio
}  // namespace arp

#endif
