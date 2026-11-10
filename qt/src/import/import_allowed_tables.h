#ifndef ARP_IMPORT_ALLOWED_TABLES_H
#define ARP_IMPORT_ALLOWED_TABLES_H

#include <QString>

namespace arp {
namespace import {

enum class AllowedTable {
    CfgUnitModel,
    LdTable61850,
    VarAssocTable61850,
    RtAnalog,
    RtDigital,
    RtControl,
    RtPower,
    ArpSet
};

const char *tableName(AllowedTable table);
const char *primaryKeyColumn(AllowedTable table);
bool isAllowedTableName(const QString &name);
AllowedTable tableFromName(const QString &name);

} // namespace import
} // namespace arp

#endif
