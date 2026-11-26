#ifndef ARP_CANVAS_STORE_POINT_CATALOG_H
#define ARP_CANVAS_STORE_POINT_CATALOG_H

#include "arp/canvas/studio_export.h"

#include "arp/canvas/equip_point_catalog.h"
#include "arp/canvas/scene_association.h"
#include "arp/canvas/sld_binding.h"
#include "arp/canvas/voltage_inference.h"

#include <QList>
#include <QString>

namespace arp {
namespace studio {
class StudioStore;
}
}  // namespace arp

namespace arp {
namespace canvas {

/* 点表表名与 PointTableKind 互换：RTANALOG、RTDIGITAL、RTCONTROL、RTPOWER、ARPSET。 */
ARP_CANVAS_STUDIO_EXPORT bool pointKindOfTable(const QString &table, PointTableKind *kind);

/* 一个点在厂站里的位置：点表行的 SITEID、BAYID、UNITID、EQUIPID，名称取 CFGSITE.SITENAME、
 * CFGBAY.BAYNAME、RTUNITINFO.UNITNAME、CFGEQUIP.EQUIPNAME。查不到的名称为空。 */
struct PointPlace {
    qint64 siteId = 0;
    qint64 bayId = 0;
    qint64 unitId = 0;
    qint64 equipId = 0;
    QString siteName;
    QString bayName;
    QString unitName;
    QString equipName;
    QString signalName;
};

/*
 * 画布面板要的点表目录，数据取自组态工具的配置库缓存（StudioStore）：一次设备 CFGEQUIP、
 * 设备类型 STDEQUIPTYPE、四遥点表，装置型号经 CFGEQUIP.LINKUNITID → RTUNITINFO.UNITMODELID。
 * 日统计 HTDAYSTORE_DATA 不在缓存里，曲线面板的日统计列表为空。
 */
class ARP_CANVAS_STUDIO_EXPORT StorePointCatalog : public IEquipPointCatalog {
public:
    explicit StorePointCatalog(const arp::studio::StudioStore *store);

    QList<CfgEquipRow> equipRows() const override;
    QList<StdEquipTypeRow> equipTypes() const override;
    bool lookupSignalByPoint(PointTableKind kind, qint64 equipId, qint64 pointId, qint64 *signalId,
                             QString *signalName) const override;
    bool resolveEquipModel(qint64 equipId, qint64 *equipType, QString *model) const override;
    bool resolveEquipModelKey(qint64 equipId, EquipModelKey *key) const override;
    bool findEquip(qint64 equipId, CfgEquipRow *row) const override;
    bool lookupBindingMeta(PointTableKind kind, qint64 signalId, qint64 *equipId, qint64 *pointId,
                           qint64 *unitId, qint64 *unitModelId) const override;
    bool findAnalog(qint64 ycSignalId, RtAnalogRow *row) const override;
    QList<HtDayStoreDataRow> dayStoreForLink(qint64 linkId) const override;
    bool findDayStore(qint64 id, HtDayStoreDataRow *row) const override;

    QList<RtAnalogRow> analogRows() const;
    QList<RtDigitalRow> digitalRows() const;
    QList<RtControlRow> controlRows() const;
    QList<RtPowerRow> powerRows() const;
    QList<ArpSetRow> setRows() const;

    /* 关联检查用的点号 → 间隔号索引。 */
    PointIndex pointIndex() const;
    /* 运行预览用的目录：遥信点类型与合分位点、遥测限值，遥信、遥测的描述和遥测单位。 */
    RuntimeCatalog runtimeCatalog() const;
    /* 点的名称；没有返回空串。 */
    QString signalName(PointTableKind kind, qint64 signalId) const;
    /* 遥测的单位：RTANALOG.SIGUNITNAMEID → STDVALUNIT.VALUNITNAME；
     * 量纲表在组态工具的缓存里（studio 的 schema_tables.inc），点没填量纲时为空。 */
    QString analogUnit(qint64 ycSignalId) const;
    /* 控制点的 RTCONTROL.CONTROLTYPE；点不在表里时返回 false。 */
    bool controlType(qint64 ctrlSignalId, qint64 *type) const;
    /* 点所在的厂站、间隔、装置、设备。点不在点表里时返回 false。 */
    bool pointPlace(PointTableKind kind, qint64 signalId, PointPlace *place) const;
    /* 设备所在的厂站和间隔（CFGEQUIP.BAYID → CFGBAY.SITEID）。设备不存在时返回 false。 */
    bool equipPlace(qint64 equipId, PointPlace *place) const;
    /* 一次设备在库里的电压等级：CFGEQUIP.VOLTID → STDVOLTAGETYPE.VOLTAGENAME 解析成千伏。
     * STDVOLTAGETYPE 不在组态工具的缓存里，接库时直接读这张表；没接库或读不到时为空。 */
    EquipVoltageMap equipVoltages() const;

private:
    void fillNamesAndUnits(RuntimeCatalog *catalog) const;

    const arp::studio::StudioStore *m_store;
};

}  // namespace canvas
}  // namespace arp

#endif
