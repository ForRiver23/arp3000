#include "import_allowed_tables.h"

namespace arp {
namespace import {

const char *tableName(AllowedTable table)
{
    switch (table) {
    case AllowedTable::CfgUnitModel:
        return "CFGUNITMODEL";
    case AllowedTable::LdTable61850:
        return "LDTABLE61850";
    case AllowedTable::VarAssocTable61850:
        return "VARASSOCTABLE61850";
    case AllowedTable::RtAnalog:
        return "RTANALOG";
    case AllowedTable::RtDigital:
        return "RTDIGITAL";
    case AllowedTable::RtControl:
        return "RTCONTROL";
    case AllowedTable::RtPower:
        return "RTPOWER";
    case AllowedTable::ArpSet:
        return "ARPSET";
    }
    return "";
}

const char *primaryKeyColumn(AllowedTable table)
{
    switch (table) {
    case AllowedTable::CfgUnitModel:
        return "UNITMODELID";
    case AllowedTable::LdTable61850:
        return "ID";
    case AllowedTable::VarAssocTable61850:
        return "ID";
    case AllowedTable::RtAnalog:
        return "YCSIGNALID";
    case AllowedTable::RtDigital:
        return "YXSIGNALID";
    case AllowedTable::RtControl:
        return "CTRLSIGNALID";
    case AllowedTable::RtPower:
        return "YMSIGNALID";
    case AllowedTable::ArpSet:
        return "YSSIGNALID";
    }
    return "";
}

const char *signalNameColumn(AllowedTable table)
{
    switch (table) {
        case AllowedTable::RtAnalog:
            return "YCSIGNALNAME";
        case AllowedTable::RtDigital:
            return "YXSIGNALNAME";
        case AllowedTable::RtControl:
            return "CTRLSIGNALNAME";
        case AllowedTable::RtPower:
            return "YMSIGNALNAME";
        case AllowedTable::ArpSet:
            return "YSSIGNALNAME";
        case AllowedTable::CfgUnitModel:
        case AllowedTable::LdTable61850:
        case AllowedTable::VarAssocTable61850:
            break;
    }
    return "";
}

bool isAllowedTableName(const QString &name)
{
    return name.compare(QLatin1String("CFGUNITMODEL"), Qt::CaseInsensitive) == 0
           || name.compare(QLatin1String("LDTABLE61850"), Qt::CaseInsensitive) == 0
           || name.compare(QLatin1String("VARASSOCTABLE61850"), Qt::CaseInsensitive) == 0
           || name.compare(QLatin1String("RTANALOG"), Qt::CaseInsensitive) == 0
           || name.compare(QLatin1String("RTDIGITAL"), Qt::CaseInsensitive) == 0
           || name.compare(QLatin1String("RTCONTROL"), Qt::CaseInsensitive) == 0
           || name.compare(QLatin1String("RTPOWER"), Qt::CaseInsensitive) == 0
           || name.compare(QLatin1String("ARPSET"), Qt::CaseInsensitive) == 0;
}

AllowedTable tableFromName(const QString &name)
{
    if (name.compare(QLatin1String("CFGUNITMODEL"), Qt::CaseInsensitive) == 0) {
        return AllowedTable::CfgUnitModel;
    }
    if (name.compare(QLatin1String("LDTABLE61850"), Qt::CaseInsensitive) == 0) {
        return AllowedTable::LdTable61850;
    }
    if (name.compare(QLatin1String("VARASSOCTABLE61850"), Qt::CaseInsensitive) == 0) {
        return AllowedTable::VarAssocTable61850;
    }
    if (name.compare(QLatin1String("RTANALOG"), Qt::CaseInsensitive) == 0) {
        return AllowedTable::RtAnalog;
    }
    if (name.compare(QLatin1String("RTDIGITAL"), Qt::CaseInsensitive) == 0) {
        return AllowedTable::RtDigital;
    }
    if (name.compare(QLatin1String("RTCONTROL"), Qt::CaseInsensitive) == 0) {
        return AllowedTable::RtControl;
    }
    if (name.compare(QLatin1String("RTPOWER"), Qt::CaseInsensitive) == 0) {
        return AllowedTable::RtPower;
    }
    if (name.compare(QLatin1String("ARPSET"), Qt::CaseInsensitive) == 0) {
        return AllowedTable::ArpSet;
    }
    return AllowedTable::CfgUnitModel;
}

} // namespace import
} // namespace arp
