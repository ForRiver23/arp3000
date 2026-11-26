#ifndef ARP_CANVAS_CANVAS_DB_SESSION_H
#define ARP_CANVAS_CANVAS_DB_SESSION_H

#include "arp/canvas/export.h"

#include "equip_point_catalog.h"
#include "picture_records.h"
#include "symbol_policy_records.h"
#include "signal_point_records.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace arp {
namespace canvas {

typedef int (*CanvasDbRowCallback)(
    void *userData,
    int columnCount,
    const char *const *columnNames,
    const char *const *values);

class ARP_CANVAS_EXPORT ICanvasDbSession {
public:
    virtual ~ICanvasDbSession();

    virtual bool isOpen() const = 0;
    virtual bool exec(const QString &sql, QString *errorMessage) = 0;
    virtual bool query(const QString &sql,
                       CanvasDbRowCallback callback,
                       void *userData,
                       QString *errorMessage) = 0;
};

class ARP_CANVAS_EXPORT MockCanvasDbSession : public ICanvasDbSession, public IEquipPointCatalog {
public:
    MockCanvasDbSession();

    bool open(QString *errorMessage);
    void close();

    bool isOpen() const override;
    bool exec(const QString &sql, QString *errorMessage) override;
    bool query(const QString &sql,
               CanvasDbRowCallback callback,
               void *userData,
               QString *errorMessage) override;

    const QStringList &executedSql() const { return executedSql_; }

    void seedDefaults();

    QList<CfgEquipRow> equipRows() const override;
    QList<StdEquipTypeRow> equipTypes() const override;
    QList<CfgUnitModelRow> unitModels() const;
    QList<RtUnitInfoRow> unitInfos() const;

    QList<RtAnalogRow> analogRows() const { return analogRows_; }
    QList<RtDigitalRow> digitalRows() const { return digitalRows_; }
    QList<RtControlRow> controlRows() const { return controlRows_; }
    QList<RtPowerRow> powerRows() const { return powerRows_; }
    QList<ArpSetRow> setRows() const { return setRows_; }
    QList<StatusColumnRow> statusColumnRows() const { return statusRows_; }
    SysInfoBindSnapshot sysInfoBind() const { return sysInfo_; }

    bool lookupSignalByPoint(PointTableKind kind,
                             qint64 equipId,
                             qint64 pointId,
                             qint64 *signalId,
                             QString *signalName) const override;
    bool resolveEquipModel(qint64 equipId, qint64 *equipType, QString *model) const override;
    bool resolveEquipModelKey(qint64 equipId, EquipModelKey *key) const override;
    bool findEquip(qint64 equipId, CfgEquipRow *row) const override;
    bool hasBindingOnEquipPoint(qint64 equipId, PointTableKind kind, qint64 pointId) const override;

    bool lookupBindingMeta(PointTableKind kind,
                           qint64 signalId,
                           qint64 *equipId,
                           qint64 *pointId,
                           qint64 *unitId,
                           qint64 *unitModelId) const override;
    bool findAnalog(qint64 ycSignalId, RtAnalogRow *row) const override;
    QList<HtDayStoreDataRow> dayStoreForLink(qint64 linkId) const override;
    bool findDayStore(qint64 id, HtDayStoreDataRow *row) const override;

    QList<SymbolGrpInfoRow> symbolGroups() const;
    QList<SymbolGrpPolicyInfoRow> symbolPolicies() const;
    QList<SymbolFileInfoRow> symbolFiles() const;

    bool findSymbolPolicy(qint64 policyRowId, SymbolGrpPolicyInfoRow *row) const;
    bool updateSymbolPolicyRemark(qint64 policyRowId, const QString &remark);

private:
    bool opened_;
    QStringList executedSql_;
    PicFileInfo picSeed_;
    QList<StdEquipTypeRow> equipTypes_;
    QList<CfgUnitModelRow> unitModels_;
    QList<RtUnitInfoRow> unitInfos_;
    QList<CfgEquipRow> equipRows_;
    QList<RtAnalogRow> analogRows_;
    QList<RtDigitalRow> digitalRows_;
    QList<RtControlRow> controlRows_;
    QList<RtPowerRow> powerRows_;
    QList<ArpSetRow> setRows_;
    QList<StatusColumnRow> statusRows_;
    SysInfoBindSnapshot sysInfo_;
    QList<HtDayStoreDataRow> dayStoreRows_;
    QList<SymbolGrpInfoRow> symbolGrpRows_;
    QList<SymbolGrpPolicyInfoRow> symbolPolicyRows_;
    QList<SymbolFileInfoRow> symbolFileRows_;
};

} // namespace canvas
} // namespace arp

#endif
