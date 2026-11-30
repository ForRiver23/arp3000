#include "sample_alignment_check.h"

#include "arp/canvas/canvas_document.h"
#include "arp/canvas/mock_canvas_data.h"
#include "arp/canvas/point_binding.h"
#include "arp/canvas/signal_point_records.h"
#include "arp/studio/studio_store.h"

#include <QList>
#include <QStringList>

namespace arp {
namespace studio {

namespace {

/* 主接线图样例里的一个点：表、主键列、点号列和各编号。 */
struct SamplePoint {
    const char *table;
    const char *idColumn;
    const char *pointColumn;
    qint64 id;
    qint64 siteId;
    qint64 bayId;
    qint64 equipId;
    qint64 unitId;
    qint64 pointId;
};

SamplePoint samplePoint(const char *table, const char *idColumn, const char *pointColumn, qint64 id,
                        qint64 siteId, qint64 bayId, qint64 equipId, qint64 unitId, qint64 pointId) {
    SamplePoint point = {table, idColumn, pointColumn, id, siteId, bayId, equipId, unitId, pointId};
    return point;
}

QList<SamplePoint> samplePoints(QStringList *tables, QList<int> *counts) {
    QList<arp::canvas::RtAnalogRow> analog;
    QList<arp::canvas::RtDigitalRow> digital;
    QList<arp::canvas::RtControlRow> control;
    QList<arp::canvas::RtPowerRow> power;
    QList<arp::canvas::ArpSetRow> set;
    arp::canvas::MockCanvasData::fillSamplePointTables(&analog, &digital, &control, &power, &set);
    QList<arp::canvas::RtAnalogRow> monitorAnalog;
    QList<arp::canvas::RtDigitalRow> monitorDigital;
    arp::canvas::MockCanvasData::fillMonitorPointTables(&monitorAnalog, &monitorDigital);
    analog.append(monitorAnalog);
    digital.append(monitorDigital);
    QList<SamplePoint> points;
    for (const arp::canvas::RtAnalogRow &r : analog) {
        points.append(samplePoint("RTANALOG", "YCSIGNALID", "POINTID", r.YCSIGNALID, r.SITEID, r.BAYID,
                                  r.EQUIPID, r.UNITID, r.POINTID));
    }
    for (const arp::canvas::RtDigitalRow &r : digital) {
        points.append(samplePoint("RTDIGITAL", "YXSIGNALID", "POINTID", r.YXSIGNALID, r.SITEID, r.BAYID,
                                  r.EQUIPID, r.UNITID, r.POINTID));
    }
    for (const arp::canvas::RtControlRow &r : control) {
        points.append(samplePoint("RTCONTROL", "CTRLSIGNALID", "CLOSEPOINTID", r.CTRLSIGNALID, r.SITEID,
                                  r.BAYID, r.EQUIPID, r.UNITID, r.CLOSEPOINTID));
    }
    for (const arp::canvas::RtPowerRow &r : power) {
        points.append(samplePoint("RTPOWER", "YMSIGNALID", "POINTID", r.YMSIGNALID, r.SITEID, r.BAYID,
                                  r.EQUIPID, r.UNITID, r.POINTID));
    }
    for (const arp::canvas::ArpSetRow &r : set) {
        points.append(samplePoint("ARPSET", "YSSIGNALID", "POINTID", r.YSSIGNALID, r.SITEID, r.BAYID,
                                  r.EQUIPID, r.UNITID, r.POINTID));
    }
    *tables = QStringList() << QStringLiteral("RTANALOG") << QStringLiteral("RTDIGITAL")
                            << QStringLiteral("RTCONTROL") << QStringLiteral("RTPOWER")
                            << QStringLiteral("ARPSET");
    *counts = QList<int>() << analog.size() << digital.size() << control.size() << power.size()
                           << set.size();
    return points;
}

qint64 number(const StudioStore &store, const QString &table, int row, const char *column) {
    return store.cell(table, row, QLatin1String(column)).toLongLong();
}

int rowOf(const StudioStore &store, const char *table, const char *column, qint64 value) {
    return store.findRow(QLatin1String(table), QLatin1String(column), QString::number(value));
}

/* 点所在的厂站、间隔、设备、装置都在缓存里，间隔属于该厂站，设备属于该间隔。 */
bool placeResolves(const StudioStore &store, const QString &table, int row, QString *failure) {
    const qint64 siteId = number(store, table, row, "SITEID");
    const qint64 bayId = number(store, table, row, "BAYID");
    const qint64 equipId = number(store, table, row, "EQUIPID");
    const qint64 unitId = number(store, table, row, "UNITID");
    const QString where = QStringLiteral("%1 第 %2 行").arg(table).arg(row);
    const int site = rowOf(store, "CFGSITE", "SITEID", siteId);
    if (site < 0 || store.cell(QStringLiteral("CFGSITE"), site, QStringLiteral("SITENAME")).isEmpty()) {
        *failure = where + QStringLiteral(" 查不到厂站 %1").arg(siteId);
        return false;
    }
    if (bayId == 0) {
        return true;  // 站级信号（全站事故总）不挂间隔、设备和装置。
    }
    const int bay = rowOf(store, "CFGBAY", "BAYID", bayId);
    if (bay < 0 || store.cell(QStringLiteral("CFGBAY"), bay, QStringLiteral("BAYNAME")).isEmpty() ||
        number(store, QStringLiteral("CFGBAY"), bay, "SITEID") != siteId) {
        *failure = where + QStringLiteral(" 的间隔 %1 查不到或不属于厂站 %2").arg(bayId).arg(siteId);
        return false;
    }
    const int equip = rowOf(store, "CFGEQUIP", "EQUIPID", equipId);
    if (equipId != 0 && (equip < 0 || number(store, QStringLiteral("CFGEQUIP"), equip, "BAYID") != bayId)) {
        *failure = where + QStringLiteral(" 的设备 %1 查不到或不属于间隔 %2").arg(equipId).arg(bayId);
        return false;
    }
    if (rowOf(store, "RTUNITINFO", "UNITID", unitId) < 0) {
        *failure = where + QStringLiteral(" 的装置 %1 查不到").arg(unitId);
        return false;
    }
    return true;
}

bool samePoint(const StudioStore &store, const SamplePoint &point, QString *failure) {
    const QString table = QLatin1String(point.table);
    const int row = rowOf(store, point.table, point.idColumn, point.id);
    if (row < 0) {
        *failure = QStringLiteral("示例数据缺少主接线图的点 %1 %2").arg(table).arg(point.id);
        return false;
    }
    const bool same = number(store, table, row, "SITEID") == point.siteId &&
                      number(store, table, row, "BAYID") == point.bayId &&
                      number(store, table, row, "EQUIPID") == point.equipId &&
                      number(store, table, row, "UNITID") == point.unitId &&
                      number(store, table, row, point.pointColumn) == point.pointId;
    if (!same) {
        *failure = QStringLiteral("%1 %2 的厂站、间隔、设备、装置或点号与主接线图不一致").arg(table).arg(point.id);
        return false;
    }
    return placeResolves(store, table, row, failure);
}

const char *idColumnOf(arp::canvas::PointTableKind kind) {
    switch (kind) {
    case arp::canvas::PointTableKind::RtAnalog:
        return "YCSIGNALID";
    case arp::canvas::PointTableKind::RtDigital:
        return "YXSIGNALID";
    case arp::canvas::PointTableKind::RtControl:
        return "CTRLSIGNALID";
    case arp::canvas::PointTableKind::RtPower:
        return "YMSIGNALID";
    case arp::canvas::PointTableKind::ArpSet:
        return "YSSIGNALID";
    default:
        return nullptr;
    }
}

/* 三张示例画面上的每个关联（含辅助遥测、双网遥信）都能在缓存里查到点和它的位置。 */
bool checkDocumentBindings(const StudioStore &store, const arp::canvas::CanvasDocument &document,
                           const QString &docTitle, QString *failure) {
    const QList<arp::canvas::PointBinding> &bindings = document.sceneData().bindings();
    if (bindings.isEmpty()) {
        *failure = docTitle + QStringLiteral("样例没有关联");
        return false;
    }
    for (const arp::canvas::PointBinding &binding : bindings) {
        const char *idColumn = idColumnOf(binding.tableKind);
        if (idColumn == nullptr) {
            continue;  // 节点、装置状态和系统参数的关联不在点表里。
        }
        const char *table = arp::canvas::pointTableName(binding.tableKind);
        const int row = rowOf(store, table, idColumn, binding.signalId);
        if (row < 0) {
            *failure = QStringLiteral("%1图元 %2 关联的 %3 %4 在示例数据里查不到")
                           .arg(docTitle, binding.elementId, QLatin1String(table))
                           .arg(binding.signalId);
            return false;
        }
        if (!placeResolves(store, QLatin1String(table), row, failure)) {
            return false;
        }
    }
    for (const arp::canvas::CanvasElement &el : document.sceneData().elements()) {
        if (el.auxYcId > 0) {
            const int row = rowOf(store, "RTANALOG", "YCSIGNALID", el.auxYcId);
            if (row < 0 || !placeResolves(store, QStringLiteral("RTANALOG"), row, failure)) {
                if (row < 0) {
                    *failure = QStringLiteral("%1图元 %2 的辅助遥测 RTANALOG %3 查不到")
                                   .arg(docTitle, el.id)
                                   .arg(el.auxYcId);
                }
                return false;
            }
        }
        const qint64 netIds[2] = {el.netAYxId, el.netBYxId};
        for (int i = 0; i < 2; ++i) {
            if (netIds[i] > 0) {
                const int row = rowOf(store, "RTDIGITAL", "YXSIGNALID", netIds[i]);
                if (row < 0 || !placeResolves(store, QStringLiteral("RTDIGITAL"), row, failure)) {
                    if (row < 0) {
                        *failure = QStringLiteral("%1图元 %2 的双网遥信 RTDIGITAL %3 查不到")
                                       .arg(docTitle, el.id)
                                       .arg(netIds[i]);
                    }
                    return false;
                }
            }
        }
    }
    return true;
}

bool bindingsResolve(const StudioStore &store, QString *failure) {
    arp::canvas::CanvasDocument mainDoc;
    arp::canvas::MockCanvasData::fillSampleDocument(&mainDoc);
    arp::canvas::CanvasDocument overviewDoc;
    arp::canvas::MockCanvasData::fillSampleOverviewDocument(&overviewDoc);
    arp::canvas::CanvasDocument monitorDoc;
    arp::canvas::MockCanvasData::fillSampleMonitorDocument(&monitorDoc);
    return checkDocumentBindings(store, mainDoc, QStringLiteral("主接线图"), failure) &&
           checkDocumentBindings(store, overviewDoc, QStringLiteral("运行总览"), failure) &&
           checkDocumentBindings(store, monitorDoc, QStringLiteral("新能源与站控监视"), failure);
}

}  // namespace

bool checkSampleAlignment(const StudioStore &store, QString *failure) {
    QStringList tables;
    QList<int> counts;
    const QList<SamplePoint> points = samplePoints(&tables, &counts);
    for (int i = 0; i < tables.size(); ++i) {
        if (store.rowCount(tables.at(i)) != counts.at(i)) {
            *failure = QStringLiteral("%1 行数 %2，主接线图样例是 %3")
                           .arg(tables.at(i))
                           .arg(store.rowCount(tables.at(i)))
                           .arg(counts.at(i));
            return false;
        }
    }
    for (const SamplePoint &point : points) {
        if (!samePoint(store, point, failure)) {
            return false;
        }
    }
    return bindingsResolve(store, failure);
}

}  // namespace studio
}  // namespace arp
