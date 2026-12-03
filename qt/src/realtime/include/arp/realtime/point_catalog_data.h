#ifndef ARP_REALTIME_POINT_CATALOG_DATA_H
#define ARP_REALTIME_POINT_CATALOG_DATA_H

#include "arp/realtime/memory_store.h"

#include <QString>
#include <QVector>
#include <QtGlobal>

namespace arp {
namespace realtime {

// 无数据库点表目录项：供分离部署的前置轻量界面（arp_fep_view）直接从 .arpfep 配置包装入，
// 不依赖 arp_db 或任何数据库驱动。
struct CatalogAnalog {
    qint64 signalId;
    QString signalName;
    qint64 siteId;
    qint64 bayId;
    qint64 unitId;
    qint64 pointId;
    qint64 valUnitId;
    double alarmTop;
    double alarmBottom;
    double scale;
    double scope;

    CatalogAnalog()
        : signalId(0)
        , signalName()
        , siteId(0)
        , bayId(0)
        , unitId(0)
        , pointId(0)
        , valUnitId(0)
        , alarmTop(0.0)
        , alarmBottom(0.0)
        , scale(0.0)
        , scope(0.0)
    {
    }
};

struct CatalogDigital {
    qint64 signalId;
    QString signalName;
    qint64 siteId;
    qint64 bayId;
    qint64 unitId;
    qint64 pointId;

    CatalogDigital()
        : signalId(0)
        , signalName()
        , siteId(0)
        , bayId(0)
        , unitId(0)
        , pointId(0)
    {
    }
};

struct CatalogPower {
    qint64 signalId;
    QString signalName;
    qint64 siteId;
    qint64 bayId;
    qint64 unitId;
    qint64 pointId;

    CatalogPower()
        : signalId(0)
        , signalName()
        , siteId(0)
        , bayId(0)
        , unitId(0)
        , pointId(0)
    {
    }
};

struct CatalogControl {
    qint64 signalId;
    QString signalName;
    qint64 siteId;
    qint64 bayId;
    qint64 unitId;
    qint64 closePointId;
    qint64 controlType;

    CatalogControl()
        : signalId(0)
        , signalName()
        , siteId(0)
        , bayId(0)
        , unitId(0)
        , closePointId(0)
        , controlType(0)
    {
    }
};

struct PointCatalogData {
    StoreNames names;
    QVector<CatalogAnalog> analogs;
    QVector<CatalogDigital> digitals;
    QVector<CatalogPower> powers;
    QVector<CatalogControl> controls;
};

}  // namespace realtime
}  // namespace arp

#endif  // ARP_REALTIME_POINT_CATALOG_DATA_H
