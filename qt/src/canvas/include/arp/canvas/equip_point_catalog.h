#ifndef ARP_CANVAS_EQUIP_POINT_CATALOG_H
#define ARP_CANVAS_EQUIP_POINT_CATALOG_H

#include "arp/canvas/export.h"

#include "cfg_equip_records.h"
#include "chart_schema_records.h"
#include "signal_point_records.h"

#include <QList>

namespace arp {
namespace canvas {

class ARP_CANVAS_EXPORT IEquipPointCatalog {
public:
    virtual ~IEquipPointCatalog();

    virtual QList<CfgEquipRow> equipRows() const = 0;
    virtual QList<StdEquipTypeRow> equipTypes() const = 0;
    virtual bool lookupSignalByPoint(PointTableKind kind,
                                     qint64 equipId,
                                     qint64 pointId,
                                     qint64 *signalId,
                                     QString *signalName) const = 0;
    virtual bool resolveEquipModel(qint64 equipId, qint64 *equipType, QString *model) const = 0;
    virtual bool resolveEquipModelKey(qint64 equipId, EquipModelKey *key) const = 0;
    virtual bool findEquip(qint64 equipId, CfgEquipRow *row) const = 0;
    virtual bool hasBindingOnEquipPoint(qint64 equipId,
                                        PointTableKind kind,
                                        qint64 pointId) const;
    virtual bool lookupBindingMeta(PointTableKind kind,
                                 qint64 signalId,
                                 qint64 *equipId,
                                 qint64 *pointId,
                                 qint64 *unitId,
                                 qint64 *unitModelId) const = 0;
    virtual bool findAnalog(qint64 ycSignalId, RtAnalogRow *row) const = 0;
    virtual QList<HtDayStoreDataRow> dayStoreForLink(qint64 linkId) const = 0;
    virtual bool findDayStore(qint64 id, HtDayStoreDataRow *row) const = 0;
};

} // namespace canvas
} // namespace arp

#endif
