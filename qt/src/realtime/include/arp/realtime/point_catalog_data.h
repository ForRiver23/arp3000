#ifndef ARP_REALTIME_POINT_CATALOG_DATA_H
#define ARP_REALTIME_POINT_CATALOG_DATA_H

#include <QMap>
#include <QString>
#include <QVector>
#include <QtGlobal>

namespace arp {

// 按标识查名称的字典。实时库只有标识，名称来自配置库（或样例）。
struct StoreNames {
    QMap<qint64, QString> sites;       // 厂站：CFGSITE.SITEID -> SITENAME
    QMap<qint64, QString> bays;        // 间隔：CFGBAY.BAYID -> BAYNAME
    QMap<qint64, QString> units;       // 量纲：STDVALUNIT.VALUNITID -> VALUNITNAME
    QMap<qint64, QString> devices;     // 装置：RTUNITINFO.UNITID -> UNITNAME
    QMap<qint64, qint64> deviceSites;  // 装置所属厂站：RTUNITINFO.UNITID -> SITEID
};

namespace realtime {

// 无数据库点表目录项：供分离部署的前置轻量界面（arp_fep_view）直接从 .arpfep 配置包装入，
// 亦作为调试对点的遥设（ARPSET）与调度转发通道（CFGDIAODU / CFGDIAODUSIG）内存目录。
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
    qint64 tripPointId;
    qint64 stopPointId;
    qint64 controlType;
    qint64 ykAllowStop;
    double settingValue;
    QString closeDescription;
    QString tripDescription;

    CatalogControl()
        : signalId(0)
        , signalName()
        , siteId(0)
        , bayId(0)
        , unitId(0)
        , closePointId(0)
        , tripPointId(0)
        , stopPointId(0)
        , controlType(0)
        , ykAllowStop(0)
        , settingValue(0.0)
        , closeDescription()
        , tripDescription()
    {
    }
};

// 遥设（表 ARPSET）的对点目录项。
struct CatalogSetpoint {
    qint64 signalId;
    QString signalName;
    qint64 siteId;
    qint64 bayId;
    qint64 unitId;
    qint64 pointId;
    qint64 seqInNode;
    qint64 linkedYcId;

    CatalogSetpoint()
        : signalId(0)
        , signalName()
        , siteId(0)
        , bayId(0)
        , unitId(0)
        , pointId(0)
        , seqInNode(0)
        , linkedYcId(0)
    {
    }
};

// 调度转发通道（CFGDIAODU / CFGHOST）：按调度编号 DDNO 组织对上转发对点。
struct CatalogDispatchChannel {
    qint64 ddNo;
    QString title;

    CatalogDispatchChannel()
        : ddNo(0)
        , title()
    {
    }
};

// 调度转发信号（CFGDIAODUSIG）：targetKind 取 1 遥测、2 遥信、3 遥脉、4 遥控/设点(RTCONTROL)、5 遥设(ARPSET)。
struct CatalogDispatchPoint {
    qint64 ddNo;
    qint64 ddSeqId;
    QString channelName;
    int targetKind;
    qint64 targetSignalId;

    CatalogDispatchPoint()
        : ddNo(0)
        , ddSeqId(0)
        , channelName()
        , targetKind(0)
        , targetSignalId(0)
    {
    }
};

struct CommissioningCatalog {
    QVector<CatalogSetpoint> setpoints;
    QVector<CatalogDispatchChannel> dispatchChannels;
    QVector<CatalogDispatchPoint> dispatchPoints;
};

struct PointCatalogData {
    StoreNames names;
    QVector<CatalogAnalog> analogs;
    QVector<CatalogDigital> digitals;
    QVector<CatalogPower> powers;
    QVector<CatalogControl> controls;
    QVector<CatalogSetpoint> setpoints;
    QVector<CatalogDispatchChannel> dispatchChannels;
    QVector<CatalogDispatchPoint> dispatchPoints;
};

}  // namespace realtime
}  // namespace arp

#endif  // ARP_REALTIME_POINT_CATALOG_DATA_H
