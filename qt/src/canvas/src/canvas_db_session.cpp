#include "arp_canvas/canvas_db_session.h"

#include "arp_canvas/canvas_i18n.h"
#include "arp_canvas/mock_canvas_data.h"
#include "arp_canvas/symbol_canvas_display_link.h"

#include <QDataStream>
#include <QDateTime>

namespace arp {
namespace canvas {

ICanvasDbSession::~ICanvasDbSession() {}

MockCanvasDbSession::MockCanvasDbSession() : opened_(false) {}

bool MockCanvasDbSession::open(QString *errorMessage)
{
    (void)errorMessage;
    seedDefaults();
    opened_ = true;
    return true;
}

void MockCanvasDbSession::close() { opened_ = false; }

bool MockCanvasDbSession::isOpen() const { return opened_; }

bool MockCanvasDbSession::exec(const QString &sql, QString *errorMessage)
{
    if (!opened_) {
        if (errorMessage != 0) {
            *errorMessage = canvasTr("Database is not open");
        }
        return false;
    }
    executedSql_.append(sql);
    return true;
}

bool MockCanvasDbSession::query(const QString &sql,
                                CanvasDbRowCallback callback,
                                void *userData,
                                QString *errorMessage)
{
    (void)sql;
    (void)callback;
    (void)userData;
    if (!opened_) {
        if (errorMessage != 0) {
            *errorMessage = canvasTr("Database is not open");
        }
        return false;
    }
    return true;
}

void MockCanvasDbSession::seedDefaults()
{
    picSeed_.picId = 9001;
    picSeed_.picFileName = QString::fromLatin1("wiring_demo.wir");
    picSeed_.picVersionInfo = QString::fromLatin1("v1");
    picSeed_.lastSaveTime = QDateTime::currentDateTimeUtc();
    picSeed_.siteId = 1;
    picSeed_.picType = 1;

    equipTypes_.clear();
    StdEquipTypeRow typeRow;
    typeRow.EQUIPTYPEID = 10;
    typeRow.EQUIPTYPENAME = QString::fromLatin1("INVERTER");
    equipTypes_.append(typeRow);

    unitModels_.clear();
    CfgUnitModelRow model;
    model.UNITMODELID = 501;
    model.UNITMODELNAME = QString::fromLatin1("PCS-500");
    model.UNITTYPE = 1;
    unitModels_.append(model);

    unitInfos_.clear();
    RtUnitInfoRow unitA;
    unitA.UNITID = 1001;
    unitA.UNITNAME = QString::fromLatin1("UNIT-A");
    unitA.UNITMODELID = 501;
    unitA.EQUIPID = 100;
    unitInfos_.append(unitA);
    RtUnitInfoRow unitB;
    unitB.UNITID = 1002;
    unitB.UNITNAME = QString::fromLatin1("UNIT-B");
    unitB.UNITMODELID = 501;
    unitB.EQUIPID = 101;
    unitInfos_.append(unitB);

    equipRows_.clear();
    CfgEquipRow equipA;
    equipA.EQUIPID = 100;
    equipA.EQUIPNAME = QString::fromLatin1("EQ-100");
    equipA.BAYID = 10;
    equipA.EQUIPTYPE = 10;
    equipA.MODEL = QString::fromLatin1("PCS-500");
    equipA.LINKUNITID = 1001;
    equipRows_.append(equipA);
    CfgEquipRow equipB;
    equipB.EQUIPID = 101;
    equipB.EQUIPNAME = QString::fromLatin1("EQ-101");
    equipB.BAYID = 10;
    equipB.EQUIPTYPE = 10;
    equipB.MODEL = QString::fromLatin1("PCS-500");
    equipB.LINKUNITID = 1002;
    equipRows_.append(equipB);

    MockCanvasData::fillSamplePointTables(&analogRows_, &digitalRows_, &controlRows_, &powerRows_, &setRows_);

    for (int i = 0; i < analogRows_.size(); ++i) {
        if (analogRows_[i].YCSIGNALID == 10001) {
            analogRows_[i].EQUIPID = 100;
            analogRows_[i].UNITID = 1001;
            analogRows_[i].UNITMODELID = 501;
            analogRows_[i].STOREMODE = 1;
            analogRows_[i].STOREPERIOD = 60;
        }
        if (analogRows_[i].YCSIGNALID == 10002) {
            analogRows_[i].EQUIPID = 100;
            analogRows_[i].UNITID = 1001;
            analogRows_[i].UNITMODELID = 501;
        }
    }
    RtAnalogRow analogB;
    analogB.YCSIGNALID = 10011;
    analogB.YCSIGNALNAME = canvasTr("Sample analog unit B");
    analogB.SITEID = 1;
    analogB.BAYID = 10;
    analogB.EQUIPID = 101;
    analogB.UNITID = 1002;
    analogB.UNITMODELID = 501;
    analogB.POINTID = 1;
    analogB.STOREMODE = 1;
    analogB.STOREPERIOD = 60;
    analogRows_.append(analogB);

    for (int i = 0; i < digitalRows_.size(); ++i) {
        digitalRows_[i].EQUIPID = 100;
        digitalRows_[i].UNITID = 1001;
        digitalRows_[i].UNITMODELID = 501;
    }
    RtDigitalRow digitalB;
    digitalB.YXSIGNALID = 20011;
    digitalB.YXSIGNALNAME = canvasTr("Sample digital unit B");
    digitalB.SITEID = 1;
    digitalB.BAYID = 10;
    digitalB.EQUIPID = 101;
    digitalB.UNITID = 1002;
    digitalB.UNITMODELID = 501;
    digitalB.POINTID = 1;
    digitalRows_.append(digitalB);

    if (!digitalRows_.isEmpty()) {
        digitalRows_[0].EQUIPID = 100;
    }

    QByteArray curveBlob;
    {
        QDataStream stream(&curveBlob, QIODevice::WriteOnly);
        stream.setVersion(QDataStream::Qt_5_0);
        stream << static_cast<qint32>(12);
        for (int i = 0; i < 12; ++i) {
            stream << static_cast<double>(40.0 + i * 2.5);
        }
    }

    QList<HtDayStoreDataRow> dayRows;
    HtDayStoreDataRow dayA;
    dayA.ID = 1;
    dayA.LINKID = 10001;
    dayA.YMD = QDate::currentDate();
    dayA.MAXVALUE = 95.0;
    dayA.MINVALUE = 12.0;
    dayA.AVGVALUE = 54.0;
    dayA.SUMVALUE = 1200.0;
    dayA.PEAKVALUE = 98.0;
    dayA.VALLEYVALUE = 8.0;
    dayA.CURVEVALUE = curveBlob;
    dayRows.append(dayA);
    HtDayStoreDataRow dayB;
    dayB.ID = 2;
    dayB.LINKID = 10011;
    dayB.YMD = QDate::currentDate();
    dayB.MAXVALUE = 88.0;
    dayB.MINVALUE = 10.0;
    dayB.AVGVALUE = 50.0;
    dayB.SUMVALUE = 1100.0;
    dayB.PEAKVALUE = 90.0;
    dayB.VALLEYVALUE = 7.0;
    dayB.CURVEVALUE = QByteArray();
    dayRows.append(dayB);

    dayStoreRows_ = dayRows;

    RtControlRow controlB;
    controlB.CTRLSIGNALID = 30011;
    controlB.CTRLSIGNALNAME = canvasTr("Sample control unit B");
    controlB.SITEID = 1;
    controlB.BAYID = 10;
    controlB.EQUIPID = 101;
    controlB.UNITID = 1002;
    controlB.UNITMODELID = 501;
    controlB.CLOSEPOINTID = 1;
    controlRows_.append(controlB);

    RtPowerRow powerB;
    powerB.YMSIGNALID = 40011;
    powerB.YMSIGNALNAME = canvasTr("Sample power unit B");
    powerB.SITEID = 1;
    powerB.BAYID = 10;
    powerB.EQUIPID = 101;
    powerB.UNITID = 1002;
    powerB.UNITMODELID = 501;
    powerB.POINTID = 1;
    powerRows_.append(powerB);

    ArpSetRow setB;
    setB.YSSIGNALID = 50011;
    setB.YSSIGNALNAME = canvasTr("Sample setpoint unit B");
    setB.SITEID = 1;
    setB.BAYID = 10;
    setB.EQUIPID = 101;
    setB.UNITID = 1002;
    setB.UNITMODELID = 501;
    setB.POINTID = 1;
    setRows_.append(setB);

    for (int i = 0; i < controlRows_.size(); ++i) {
        if (controlRows_.at(i).CTRLSIGNALID == 30001) {
            controlRows_[i].UNITID = 1001;
            controlRows_[i].UNITMODELID = 501;
            controlRows_[i].CLOSEPOINTID = 1;
        }
    }

    symbolGrpRows_.clear();
    SymbolGrpInfoRow primary;
    primary.GRPID = 1;
    primary.GRPNAME = canvasTr("Primary equipment symbols");
    symbolGrpRows_.append(primary);
    SymbolGrpInfoRow secondary;
    secondary.GRPID = 4;
    secondary.GRPNAME = canvasTr("Secondary symbols");
    symbolGrpRows_.append(secondary);

    symbolPolicyRows_.clear();
    const qint64 polIds[] = {
        arp::symbols::SymbolCanvasDisplay::colorPolicyPolId(),
        arp::symbols::SymbolCanvasDisplay::flashPolicyPolId(),
        arp::symbols::SymbolCanvasDisplay::visibilityPolicyPolId(),
        arp::symbols::SymbolCanvasDisplay::multistatePolicyPolId(),
    };
    const char *polRemarks[] = {
        "Canvas display: color",
        "Canvas display: flash",
        "Canvas display: visibility",
        "Canvas display: multistate replacement",
    };
    const qint64 groupIds[] = {1, 4};
    for (int g = 0; g < 2; ++g) {
        for (int p = 0; p < 4; ++p) {
            SymbolGrpPolicyInfoRow policy;
            policy.ID = groupIds[g] * 10 + polIds[p];
            policy.GRPID = groupIds[g];
            policy.POLID = polIds[p];
            policy.REMARK = canvasTr(polRemarks[p]);
            symbolPolicyRows_.append(policy);
        }
    }

    symbolFileRows_.clear();
    SymbolFileInfoRow symbolOff;
    symbolOff.GRAID = 1;
    symbolOff.GRANAME = canvasTr("Symbol state off");
    symbolOff.FILEID = 2000;
    symbolOff.GRATYPE = 1;
    symbolOff.GRPID = 1;
    symbolFileRows_.append(symbolOff);
    SymbolFileInfoRow symbolOn;
    symbolOn.GRAID = 2;
    symbolOn.GRANAME = canvasTr("Symbol state on");
    symbolOn.FILEID = 2001;
    symbolOn.GRATYPE = 1;
    symbolOn.GRPID = 1;
    symbolFileRows_.append(symbolOn);
    SymbolFileInfoRow secondaryOff = symbolOff;
    secondaryOff.GRAID = 3;
    secondaryOff.GRPID = 4;
    secondaryOff.FILEID = 4000;
    symbolFileRows_.append(secondaryOff);
    SymbolFileInfoRow secondaryOn = symbolOn;
    secondaryOn.GRAID = 4;
    secondaryOn.GRPID = 4;
    secondaryOn.FILEID = 4001;
    symbolFileRows_.append(secondaryOn);
}

QList<CfgEquipRow> MockCanvasDbSession::equipRows() const { return equipRows_; }
QList<StdEquipTypeRow> MockCanvasDbSession::equipTypes() const { return equipTypes_; }
QList<CfgUnitModelRow> MockCanvasDbSession::unitModels() const { return unitModels_; }
QList<RtUnitInfoRow> MockCanvasDbSession::unitInfos() const { return unitInfos_; }

bool MockCanvasDbSession::findEquip(qint64 equipId, CfgEquipRow *row) const
{
    if (row == 0) {
        return false;
    }
    for (int i = 0; i < equipRows_.size(); ++i) {
        if (equipRows_.at(i).EQUIPID == equipId) {
            *row = equipRows_.at(i);
            return true;
        }
    }
    return false;
}

bool MockCanvasDbSession::resolveEquipModelKey(qint64 equipId, EquipModelKey *key) const
{
    if (key == 0) {
        return false;
    }
    CfgEquipRow equip;
    if (!findEquip(equipId, &equip)) {
        return false;
    }
    key->equipType = equip.EQUIPTYPE;
    key->unitModelId = 0;
    for (int i = 0; i < unitInfos_.size(); ++i) {
        if (unitInfos_.at(i).UNITID == equip.LINKUNITID || unitInfos_.at(i).EQUIPID == equipId) {
            key->unitModelId = unitInfos_.at(i).UNITMODELID;
            break;
        }
    }
    return key->unitModelId > 0;
}

bool MockCanvasDbSession::resolveEquipModel(qint64 equipId, qint64 *equipType, QString *model) const
{
    CfgEquipRow equip;
    if (!findEquip(equipId, &equip)) {
        return false;
    }
    if (equipType != 0) {
        *equipType = equip.EQUIPTYPE;
    }
    if (model != 0) {
        *model = equip.MODEL;
    }
    return true;
}

bool MockCanvasDbSession::lookupSignalByPoint(PointTableKind kind,
                                              qint64 equipId,
                                              qint64 pointId,
                                              qint64 *signalId,
                                              QString *signalName) const
{
    switch (kind) {
    case PointTableKind::RtAnalog:
        for (int i = 0; i < analogRows_.size(); ++i) {
            if (analogRows_.at(i).EQUIPID == equipId && analogRows_.at(i).POINTID == pointId) {
                if (signalId != 0) {
                    *signalId = analogRows_.at(i).YCSIGNALID;
                }
                if (signalName != 0) {
                    *signalName = analogRows_.at(i).YCSIGNALNAME;
                }
                return true;
            }
        }
        break;
    case PointTableKind::RtDigital:
        for (int i = 0; i < digitalRows_.size(); ++i) {
            if (digitalRows_.at(i).EQUIPID == equipId && digitalRows_.at(i).POINTID == pointId) {
                if (signalId != 0) {
                    *signalId = digitalRows_.at(i).YXSIGNALID;
                }
                if (signalName != 0) {
                    *signalName = digitalRows_.at(i).YXSIGNALNAME;
                }
                return true;
            }
        }
        break;
    case PointTableKind::RtControl:
        for (int i = 0; i < controlRows_.size(); ++i) {
            if (controlRows_.at(i).EQUIPID == equipId && controlRows_.at(i).CLOSEPOINTID == pointId) {
                if (signalId != 0) {
                    *signalId = controlRows_.at(i).CTRLSIGNALID;
                }
                if (signalName != 0) {
                    *signalName = controlRows_.at(i).CTRLSIGNALNAME;
                }
                return true;
            }
        }
        break;
    case PointTableKind::RtPower:
        for (int i = 0; i < powerRows_.size(); ++i) {
            if (powerRows_.at(i).EQUIPID == equipId && powerRows_.at(i).POINTID == pointId) {
                if (signalId != 0) {
                    *signalId = powerRows_.at(i).YMSIGNALID;
                }
                if (signalName != 0) {
                    *signalName = powerRows_.at(i).YMSIGNALNAME;
                }
                return true;
            }
        }
        break;
    case PointTableKind::ArpSet:
        for (int i = 0; i < setRows_.size(); ++i) {
            if (setRows_.at(i).EQUIPID == equipId && setRows_.at(i).POINTID == pointId) {
                if (signalId != 0) {
                    *signalId = setRows_.at(i).YSSIGNALID;
                }
                if (signalName != 0) {
                    *signalName = setRows_.at(i).YSSIGNALNAME;
                }
                return true;
            }
        }
        break;
    default:
        break;
    }
    return false;
}

bool MockCanvasDbSession::lookupBindingMeta(PointTableKind kind,
                                            qint64 signalId,
                                            qint64 *equipId,
                                            qint64 *pointId,
                                            qint64 *unitId,
                                            qint64 *unitModelId) const
{
    switch (kind) {
    case PointTableKind::RtAnalog:
        for (int i = 0; i < analogRows_.size(); ++i) {
            if (analogRows_.at(i).YCSIGNALID == signalId) {
                if (equipId != 0) {
                    *equipId = analogRows_.at(i).EQUIPID;
                }
                if (pointId != 0) {
                    *pointId = analogRows_.at(i).POINTID;
                }
                if (unitId != 0) {
                    *unitId = analogRows_.at(i).UNITID;
                }
                if (unitModelId != 0) {
                    *unitModelId = analogRows_.at(i).UNITMODELID;
                }
                return true;
            }
        }
        break;
    case PointTableKind::RtDigital:
        for (int i = 0; i < digitalRows_.size(); ++i) {
            if (digitalRows_.at(i).YXSIGNALID == signalId) {
                if (equipId != 0) {
                    *equipId = digitalRows_.at(i).EQUIPID;
                }
                if (pointId != 0) {
                    *pointId = digitalRows_.at(i).POINTID;
                }
                if (unitId != 0) {
                    *unitId = digitalRows_.at(i).UNITID;
                }
                if (unitModelId != 0) {
                    *unitModelId = digitalRows_.at(i).UNITMODELID;
                }
                return true;
            }
        }
        break;
    case PointTableKind::RtControl:
        for (int i = 0; i < controlRows_.size(); ++i) {
            if (controlRows_.at(i).CTRLSIGNALID == signalId) {
                if (equipId != 0) {
                    *equipId = controlRows_.at(i).EQUIPID;
                }
                if (pointId != 0) {
                    *pointId = controlRows_.at(i).CLOSEPOINTID;
                }
                if (unitId != 0) {
                    *unitId = controlRows_.at(i).UNITID;
                }
                if (unitModelId != 0) {
                    *unitModelId = controlRows_.at(i).UNITMODELID;
                }
                return true;
            }
        }
        break;
    case PointTableKind::RtPower:
        for (int i = 0; i < powerRows_.size(); ++i) {
            if (powerRows_.at(i).YMSIGNALID == signalId) {
                if (equipId != 0) {
                    *equipId = powerRows_.at(i).EQUIPID;
                }
                if (pointId != 0) {
                    *pointId = powerRows_.at(i).POINTID;
                }
                if (unitId != 0) {
                    *unitId = powerRows_.at(i).UNITID;
                }
                if (unitModelId != 0) {
                    *unitModelId = powerRows_.at(i).UNITMODELID;
                }
                return true;
            }
        }
        break;
    case PointTableKind::ArpSet:
        for (int i = 0; i < setRows_.size(); ++i) {
            if (setRows_.at(i).YSSIGNALID == signalId) {
                if (equipId != 0) {
                    *equipId = setRows_.at(i).EQUIPID;
                }
                if (pointId != 0) {
                    *pointId = setRows_.at(i).POINTID;
                }
                if (unitId != 0) {
                    *unitId = setRows_.at(i).UNITID;
                }
                if (unitModelId != 0) {
                    *unitModelId = setRows_.at(i).UNITMODELID;
                }
                return true;
            }
        }
        break;
    default:
        break;
    }
    return false;
}

bool MockCanvasDbSession::findAnalog(qint64 ycSignalId, RtAnalogRow *row) const
{
    if (row == 0) {
        return false;
    }
    for (int i = 0; i < analogRows_.size(); ++i) {
        if (analogRows_.at(i).YCSIGNALID == ycSignalId) {
            *row = analogRows_.at(i);
            return true;
        }
    }
    return false;
}

bool MockCanvasDbSession::findDayStore(qint64 id, HtDayStoreDataRow *row) const
{
    if (row == 0) {
        return false;
    }
    for (int i = 0; i < dayStoreRows_.size(); ++i) {
        if (dayStoreRows_.at(i).ID == id) {
            *row = dayStoreRows_.at(i);
            return true;
        }
    }
    return false;
}

QList<HtDayStoreDataRow> MockCanvasDbSession::dayStoreForLink(qint64 linkId) const
{
    QList<HtDayStoreDataRow> out;
    for (int i = 0; i < dayStoreRows_.size(); ++i) {
        if (dayStoreRows_.at(i).LINKID == linkId) {
            out.append(dayStoreRows_.at(i));
        }
    }
    return out;
}

bool MockCanvasDbSession::hasBindingOnEquipPoint(qint64 equipId, PointTableKind kind, qint64 pointId) const
{
  return lookupSignalByPoint(kind, equipId, pointId, 0, 0);
}

QList<SymbolGrpInfoRow> MockCanvasDbSession::symbolGroups() const { return symbolGrpRows_; }

QList<SymbolGrpPolicyInfoRow> MockCanvasDbSession::symbolPolicies() const { return symbolPolicyRows_; }

QList<SymbolFileInfoRow> MockCanvasDbSession::symbolFiles() const { return symbolFileRows_; }

bool MockCanvasDbSession::findSymbolPolicy(qint64 policyRowId, SymbolGrpPolicyInfoRow *row) const
{
    if (row == 0) {
        return false;
    }
    for (int i = 0; i < symbolPolicyRows_.size(); ++i) {
        if (symbolPolicyRows_.at(i).ID == policyRowId) {
            *row = symbolPolicyRows_.at(i);
            return true;
        }
    }
    return false;
}

bool MockCanvasDbSession::updateSymbolPolicyRemark(qint64 policyRowId, const QString &remark)
{
    for (int i = 0; i < symbolPolicyRows_.size(); ++i) {
        if (symbolPolicyRows_[i].ID == policyRowId) {
            symbolPolicyRows_[i].REMARK = remark;
            return true;
        }
    }
    return false;
}

} // namespace canvas
} // namespace arp
