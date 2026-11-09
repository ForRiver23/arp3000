#ifndef ARP_CANVAS_CFG_EQUIP_RECORDS_H
#define ARP_CANVAS_CFG_EQUIP_RECORDS_H

#include <QString>
#include <QtGlobal>

namespace arp {
namespace canvas {

struct StdEquipTypeRow {
    qint64 EQUIPTYPEID = 0;
    QString EQUIPTYPENAME;
};

struct CfgUnitModelRow {
    qint64 UNITMODELID = 0;
    QString UNITMODELNAME;
    qint64 UNITTYPE = 0;
};

struct RtUnitInfoRow {
    qint64 UNITID = 0;
    QString UNITNAME;
    qint64 UNITMODELID = 0;
    qint64 EQUIPID = 0;
};

struct CfgEquipRow {
    qint64 EQUIPID = 0;
    QString EQUIPNAME;
    qint64 BAYID = 0;
    qint64 EQUIPTYPE = 0;
    QString MODEL;
    qint64 LINKUNITID = 0;
};

struct EquipModelKey {
    qint64 equipType = 0;
    qint64 unitModelId = 0;
};

} // namespace canvas
} // namespace arp

#endif
