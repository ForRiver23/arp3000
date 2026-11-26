#include "arp/studio/seq_in_node.h"

#include "arp/studio/schema.h"
#include "arp/studio/studio_store.h"
#include "unit_model.h"

#include <QHash>
#include <QSet>
#include <QVector>

#include <algorithm>

namespace arp {
namespace studio {

namespace {

bool parseInt(const QString &text, qint64 *out) {
    bool ok = false;
    const QString canon = canonicalInteger(text, &ok);
    if (!ok || canon.isEmpty()) {
        return false;
    }
    const qint64 val = canon.toLongLong(&ok);
    if (ok && out != nullptr) {
        *out = val;
    }
    return ok;
}

qint64 intCell(const StudioStore *store, const QString &table, int row, const QString &col,
               qint64 fallback = 0) {
    qint64 val = fallback;
    if (parseInt(store->cell(table, row, col), &val)) {
        return val;
    }
    return fallback;
}

qint64 intRowCell(const TableDef &def, const RecordRow &row, const char *col, qint64 fallback = 0) {
    const int idx = def.indexOf(QLatin1String(col));
    if (idx < 0 || idx >= row.size()) {
        return fallback;
    }
    qint64 val = fallback;
    if (parseInt(row.at(idx), &val)) {
        return val;
    }
    return fallback;
}

QString strRowCell(const TableDef &def, const RecordRow &row, const char *col) {
    const int idx = def.indexOf(QLatin1String(col));
    if (idx < 0 || idx >= row.size()) {
        return QString();
    }
    return row.at(idx).trimmed();
}

/* 模板点表内的定位键：优先 (CPUADR, FUN, INF)，其次 (CPUADR, POINTID)，再次 POINTID。 */
struct SlotMap {
    QHash<QString, qint64> byCpuFunInf;
    QHash<QString, qint64> byCpuPoint;
    QHash<qint64, qint64> byPoint;

    static QString cpuFunInfKey(qint64 cpu, qint64 fun, qint64 inf) {
        return QString::number(cpu) + QLatin1Char(':') + QString::number(fun) + QLatin1Char(':') +
               QString::number(inf);
    }

    static QString cpuPointKey(qint64 cpu, qint64 pointId) {
        return QString::number(cpu) + QLatin1Char(':') + QString::number(pointId);
    }

    void bind(qint64 cpu, qint64 fun, qint64 inf, qint64 pointId, qint64 seq) {
        if (fun >= 0 && inf >= 0) {
            const QString k = cpuFunInfKey(cpu, fun, inf);
            if (!byCpuFunInf.contains(k)) {
                byCpuFunInf.insert(k, seq);
            }
        }
        if (pointId > 0) {
            const QString cp = cpuPointKey(cpu, pointId);
            if (!byCpuPoint.contains(cp)) {
                byCpuPoint.insert(cp, seq);
            }
            if (!byPoint.contains(pointId)) {
                byPoint.insert(pointId, seq);
            }
        }
    }

    qint64 findOrAlloc(qint64 cpu, qint64 fun, qint64 inf, qint64 pointId, qint64 *counter) {
        if (fun >= 0 && inf >= 0) {
            const QString k = cpuFunInfKey(cpu, fun, inf);
            if (byCpuFunInf.contains(k)) {
                return byCpuFunInf.value(k);
            }
        }
        if (pointId > 0) {
            const QString cp = cpuPointKey(cpu, pointId);
            if (byCpuPoint.contains(cp)) {
                return byCpuPoint.value(cp);
            }
            if (byPoint.contains(pointId)) {
                return byPoint.value(pointId);
            }
        }
        const qint64 seq = ++(*counter);
        bind(cpu, fun, inf, pointId, seq);
        return seq;
    }
};

struct UnitEntry {
    int storeRow = -1;
    qint64 unitId = 0;
    qint64 nodeAlias = 0;
    qint64 logicId = -1;
    qint64 modelId = 0;
    QString modelName;
};

struct LogicUnitGroup {
    bool hasExplicitLogicId = false;
    qint64 effectiveLogicId = 0;
    qint64 minUnitId = 0;
    qint64 modelId = 0;
    QString modelName;
    QVector<UnitEntry> units;
};

struct PointRowRef {
    int storeRow = -1;
    qint64 primaryKey = 0;
    qint64 sortPointId = 0;
    qint64 unitId = 0;
};

bool pointRowLess(const PointRowRef &a, const PointRowRef &b) {
    if (a.sortPointId != b.sortPointId) {
        return a.sortPointId < b.sortPointId;
    }
    if (a.primaryKey != b.primaryKey) {
        return a.primaryKey < b.primaryKey;
    }
    return a.storeRow < b.storeRow;
}

bool queueIfChanged(const StudioStore *store, const QString &table, int row, const QString &col,
                    const QString &target, QHash<QString, QString> *changes) {
    if (!sameKey(store->cell(table, row, col), target)) {
        changes->insert(col, target);
        return true;
    }
    return false;
}

/* 收集指定点表里挂在 unitIds 集合下的行，并按 (POINTID, 主键) 确定性排序。 */
QVector<PointRowRef> collectUnitPoints(const StudioStore *store, const QString &table,
                                       const QString &sortPointCol, const QSet<qint64> &unitIds) {
    QVector<PointRowRef> list;
    const TableDef *def = findTable(table);
    if (def == nullptr) {
        return list;
    }
    const int rows = store->rowCount(table);
    for (int r = 0; r < rows; ++r) {
        const qint64 uid = intCell(store, table, r, QStringLiteral("UNITID"), -1);
        if (!unitIds.contains(uid)) {
            continue;
        }
        PointRowRef ref;
        ref.storeRow = r;
        ref.primaryKey = intCell(store, table, r, def->primaryKey, r);
        ref.sortPointId = intCell(store, table, r, sortPointCol, 0);
        ref.unitId = uid;
        list.append(ref);
    }
    std::sort(list.begin(), list.end(), pointRowLess);
    return list;
}

/* 若行内已有待改列，写入 store 并累计计数。 */
bool applyRowChanges(StudioStore *store, const QString &table, int row,
                     const QHash<QString, QString> &changes, int *updatedCount, QString *error) {
    if (changes.isEmpty()) {
        return true;
    }
    if (!store->updateCells(table, row, changes, error)) {
        return false;
    }
    if (updatedCount != nullptr) {
        ++(*updatedCount);
    }
    return true;
}

}  // namespace

bool rebuildSeqInNode(StudioStore *store, const QString &nodeAliasFilter, SeqInNodeReport *report,
                      QString *error) {
    SeqInNodeReport localReport;
    if (store == nullptr) {
        if (report != nullptr) {
            *report = localReport;
        }
        return false;
    }

    qint64 filterNode = 0;
    const bool hasFilter = !nodeAliasFilter.trimmed().isEmpty();
    if (hasFilter && !parseInt(nodeAliasFilter, &filterNode)) {
        if (report != nullptr) {
            *report = localReport;
        }
        return true;
    }

    // 1) 建立 UNITMODELID -> UNITMODELNAME 映射。
    QHash<qint64, QString> modelNames;
    const QString modelTable = QStringLiteral("CFGUNITMODEL");
    for (int r = 0; r < store->rowCount(modelTable); ++r) {
        const qint64 mid = intCell(store, modelTable, r, QStringLiteral("UNITMODELID"), -1);
        if (mid > 0) {
            modelNames.insert(
                mid, store->cell(modelTable, r, QStringLiteral("UNITMODELNAME")).trimmed());
        }
    }

    // 2) 按 NODEALIAID -> effectiveLogicId 聚合同节点装置（主备同 UNITLOGICID 共享一套序号槽位）。
    QHash<qint64, QVector<UnitEntry> > unitsByNode;
    const QString unitTable = QStringLiteral("RTUNITINFO");
    for (int r = 0; r < store->rowCount(unitTable); ++r) {
        const qint64 nodeAlias = intCell(store, unitTable, r, QStringLiteral("NODEALIAID"), 0);
        if (nodeAlias <= 0) {
            continue;
        }
        if (hasFilter && nodeAlias != filterNode) {
            continue;
        }
        UnitEntry entry;
        entry.storeRow = r;
        entry.unitId = intCell(store, unitTable, r, QStringLiteral("UNITID"), 0);
        entry.nodeAlias = nodeAlias;
        entry.logicId = intCell(store, unitTable, r, QStringLiteral("UNITLOGICID"), -1);
        entry.modelId = intCell(store, unitTable, r, QStringLiteral("UNITMODELID"), 0);
        entry.modelName = modelNames.value(entry.modelId);
        unitsByNode[nodeAlias].append(entry);
    }

    QVector<qint64> sortedNodes;
    for (QHash<qint64, QVector<UnitEntry> >::const_iterator it = unitsByNode.constBegin();
         it != unitsByNode.constEnd(); ++it) {
        sortedNodes.append(it.key());
    }
    std::sort(sortedNodes.begin(), sortedNodes.end());

    // 缓存模板点表，避免同模板重复读库。
    QHash<QString, QVector<RecordRow> > modelPointCache;
    const TableDef &ptDef = unitModelPointTable();

    store->beginBatch();
    bool ok = true;

    for (int n = 0; ok && n < sortedNodes.size(); ++n) {
        const qint64 nodeAlias = sortedNodes.at(n);
        const QString nodeAliasStr = QString::number(nodeAlias);
        ++localReport.nodesProcessed;

        // 组内按 (hasExplicitLogicId, effectiveLogicId) 聚合双机，再按稳定顺序排列。
        QHash<QString, int> groupIndex;
        QVector<LogicUnitGroup> groups;
        const QVector<UnitEntry> &nodeUnits = unitsByNode.value(nodeAlias);
        for (int i = 0; i < nodeUnits.size(); ++i) {
            const UnitEntry &u = nodeUnits.at(i);
            const bool hasExplicit = u.logicId > 0;
            const qint64 effId = hasExplicit ? u.logicId : u.unitId;
            const QString gKey =
                (hasExplicit ? QStringLiteral("L:") : QStringLiteral("U:")) + QString::number(effId);
            int idx = groupIndex.value(gKey, -1);
            if (idx < 0) {
                LogicUnitGroup grp;
                grp.hasExplicitLogicId = hasExplicit;
                grp.effectiveLogicId = effId;
                grp.minUnitId = u.unitId;
                grp.modelId = u.modelId;
                grp.modelName = u.modelName;
                idx = groups.size();
                groupIndex.insert(gKey, idx);
                groups.append(grp);
            }
            LogicUnitGroup &grp = groups[idx];
            grp.units.append(u);
            if (u.unitId < grp.minUnitId) {
                grp.minUnitId = u.unitId;
            }
            if (grp.modelName.isEmpty() && !u.modelName.isEmpty()) {
                grp.modelName = u.modelName;
                grp.modelId = u.modelId;
            }
        }
        std::sort(groups.begin(), groups.end(),
                  [](const LogicUnitGroup &a, const LogicUnitGroup &b) {
                      if (a.hasExplicitLogicId != b.hasExplicitLogicId) {
                          return a.hasExplicitLogicId && !b.hasExplicitLogicId;
                      }
                      if (a.effectiveLogicId != b.effectiveLogicId) {
                          return a.effectiveLogicId < b.effectiveLogicId;
                      }
                      return a.minUnitId < b.minUnitId;
                  });

        qint64 ycCounter = 0;
        qint64 yxCounter = 0;
        qint64 ykCounter = 0;
        qint64 ymCounter = 0;
        qint64 ysCounter = 0;

        for (int g = 0; ok && g < groups.size(); ++g) {
            const LogicUnitGroup &grp = groups.at(g);
            const QString unitSeqStr = QString::number(g + 1);
            QSet<qint64> unitIds;
            QHash<qint64, QString> logicIdByUnit;
            for (int u = 0; ok && u < grp.units.size(); ++u) {
                const UnitEntry &ue = grp.units.at(u);
                ++localReport.unitsProcessed;
                unitIds.insert(ue.unitId);
                logicIdByUnit.insert(ue.unitId, QString::number(ue.logicId));
                QHash<QString, QString> uChanges;
                queueIfChanged(store, unitTable, ue.storeRow, QStringLiteral("UNITINNODESEQID"),
                               unitSeqStr, &uChanges);
                ok = applyRowChanges(store, unitTable, ue.storeRow, uChanges,
                                     &localReport.unitSeqUpdated, error);
            }
            if (!ok) {
                break;
            }

            // 模板全集预分配槽位（保持与原版模板全集偏移一致）。
            SlotMap ycSlots;
            SlotMap yxSlots;
            SlotMap ykSlots;
            SlotMap ymSlots;
            SlotMap ysSlots;

            if (!grp.modelName.isEmpty()) {
                if (!modelPointCache.contains(grp.modelName)) {
                    QVector<RecordRow> loaded;
                    QString ignoredErr;
                    if (store->loadModelPoints(grp.modelName, &loaded, &ignoredErr)) {
                        modelPointCache.insert(grp.modelName, loaded);
                    } else {
                        modelPointCache.insert(grp.modelName, QVector<RecordRow>());
                    }
                }
                const QVector<RecordRow> &tplPoints = modelPointCache.value(grp.modelName);
                for (int t = 0; t < tplPoints.size(); ++t) {
                    const RecordRow &tr = tplPoints.at(t);
                    const qint64 ptId = intRowCell(ptDef, tr, "ID", t + 1);
                    if (!strRowCell(ptDef, tr, "YCTYPE").isEmpty()) {
                        const qint64 cpu = intRowCell(ptDef, tr, "YCCPUADR", 0);
                        const qint64 fun = intRowCell(ptDef, tr, "YCFUN", -1);
                        const qint64 inf = intRowCell(ptDef, tr, "YCINF", -1);
                        ycSlots.bind(cpu, fun, inf, ptId, ++ycCounter);
                    }
                    if (!strRowCell(ptDef, tr, "YXTYPE").isEmpty()) {
                        const qint64 cpu = intRowCell(ptDef, tr, "YXCPUADR", 0);
                        const qint64 fun = intRowCell(ptDef, tr, "YXFUN", -1);
                        const qint64 inf = intRowCell(ptDef, tr, "YXINF", -1);
                        yxSlots.bind(cpu, fun, inf, ptId, ++yxCounter);
                    }
                    if (!strRowCell(ptDef, tr, "YKTYPE").isEmpty()) {
                        const qint64 cpu = intRowCell(ptDef, tr, "YKCPUADR", 0);
                        const qint64 fun = intRowCell(ptDef, tr, "YKFUN", -1);
                        const qint64 inf = intRowCell(ptDef, tr, "YKINF", -1);
                        ykSlots.bind(cpu, fun, inf, ptId, ++ykCounter);
                    }
                    if (!strRowCell(ptDef, tr, "YMTYPE").isEmpty()) {
                        ymSlots.bind(0, -1, -1, ptId, ++ymCounter);
                    }
                    if (!strRowCell(ptDef, tr, "YSTYPE").isEmpty()) {
                        const qint64 cpu = intRowCell(ptDef, tr, "YSCPUADR", 0);
                        const qint64 fun = intRowCell(ptDef, tr, "YSFUN", -1);
                        const qint64 inf = intRowCell(ptDef, tr, "YSINF", -1);
                        ysSlots.bind(cpu, fun, inf, ptId, ++ysCounter);
                    }
                }
            }

            // 3.1 RTANALOG.SEQINNODE
            {
                const QString table = QStringLiteral("RTANALOG");
                const QVector<PointRowRef> pts =
                    collectUnitPoints(store, table, QStringLiteral("POINTID"), unitIds);
                for (int i = 0; ok && i < pts.size(); ++i) {
                    const PointRowRef &p = pts.at(i);
                    const qint64 prop = intCell(store, table, p.storeRow, QStringLiteral("PROPERTY"), 0);
                    QHash<QString, QString> changes;
                    queueIfChanged(store, table, p.storeRow, QStringLiteral("NODEALIAID"),
                                   nodeAliasStr, &changes);
                    queueIfChanged(store, table, p.storeRow, QStringLiteral("UNITLOGICID"),
                                   logicIdByUnit.value(p.unitId), &changes);
                    if ((prop & 0x08) == 0) {
                        const qint64 cpu = intCell(store, table, p.storeRow, QStringLiteral("CPUADR"), 0);
                        const qint64 fun = intCell(store, table, p.storeRow, QStringLiteral("FUN"), -1);
                        const qint64 inf = intCell(store, table, p.storeRow, QStringLiteral("INF"), -1);
                        const qint64 seq =
                            ycSlots.findOrAlloc(cpu, fun, inf, p.sortPointId, &ycCounter);
                        queueIfChanged(store, table, p.storeRow, QStringLiteral("SEQINNODE"),
                                       QString::number(seq), &changes);
                    }
                    ok = applyRowChanges(store, table, p.storeRow, changes,
                                         &localReport.analogUpdated, error);
                }
            }

            // 3.2 RTDIGITAL.(SEQINNODE, CLOSESEQINNODE, OPENSEQINNODE)
            {
                const QString table = QStringLiteral("RTDIGITAL");
                const QVector<PointRowRef> pts =
                    collectUnitPoints(store, table, QStringLiteral("POINTID"), unitIds);
                for (int i = 0; ok && i < pts.size(); ++i) {
                    const PointRowRef &p = pts.at(i);
                    const qint64 prop = intCell(store, table, p.storeRow, QStringLiteral("PROPERTY"), 0);
                    QHash<QString, QString> changes;
                    queueIfChanged(store, table, p.storeRow, QStringLiteral("NODEALIAID"),
                                   nodeAliasStr, &changes);
                    queueIfChanged(store, table, p.storeRow, QStringLiteral("UNITLOGICID"),
                                   logicIdByUnit.value(p.unitId), &changes);
                    if ((prop & 0x08) == 0 && (prop & 0x80) == 0) {
                        const qint64 cpu = intCell(store, table, p.storeRow, QStringLiteral("CPUADR"), 0);
                        const qint64 fun = intCell(store, table, p.storeRow, QStringLiteral("FUN"), -1);
                        const qint64 inf = intCell(store, table, p.storeRow, QStringLiteral("INF"), -1);
                        const qint64 seq =
                            yxSlots.findOrAlloc(cpu, fun, inf, p.sortPointId, &yxCounter);
                        queueIfChanged(store, table, p.storeRow, QStringLiteral("SEQINNODE"),
                                       QString::number(seq), &changes);

                        const qint64 closePt =
                            intCell(store, table, p.storeRow, QStringLiteral("CLOSEPOINTID"), 0);
                        const qint64 closeCpu =
                            intCell(store, table, p.storeRow, QStringLiteral("CLOSECPUADR"), 0);
                        const qint64 closeFun =
                            intCell(store, table, p.storeRow, QStringLiteral("CLOSEFUN"), -1);
                        const qint64 closeInf =
                            intCell(store, table, p.storeRow, QStringLiteral("CLOSEINF"), -1);
                        if (closePt > 0 || (closeFun >= 0 && closeInf >= 0)) {
                            const qint64 cSeq = yxSlots.findOrAlloc(closeCpu, closeFun, closeInf,
                                                                    closePt, &yxCounter);
                            queueIfChanged(store, table, p.storeRow, QStringLiteral("CLOSESEQINNODE"),
                                           QString::number(cSeq), &changes);
                        }

                        const qint64 openPt =
                            intCell(store, table, p.storeRow, QStringLiteral("OPENPOINTID"), 0);
                        const qint64 openCpu =
                            intCell(store, table, p.storeRow, QStringLiteral("OPENCPUADR"), 0);
                        const qint64 openFun =
                            intCell(store, table, p.storeRow, QStringLiteral("OPENFUN"), -1);
                        const qint64 openInf =
                            intCell(store, table, p.storeRow, QStringLiteral("OPENINF"), -1);
                        if (openPt > 0 || (openFun >= 0 && openInf >= 0)) {
                            const qint64 oSeq = yxSlots.findOrAlloc(openCpu, openFun, openInf, openPt,
                                                                    &yxCounter);
                            queueIfChanged(store, table, p.storeRow, QStringLiteral("OPENSEQINNODE"),
                                           QString::number(oSeq), &changes);
                        }
                    }
                    ok = applyRowChanges(store, table, p.storeRow, changes,
                                         &localReport.digitalUpdated, error);
                }
            }

            // 3.3 RTCONTROL.(CLOSESEQINNODE, TRIPSEQINNODE, STOPSEQINNODE)
            {
                const QString table = QStringLiteral("RTCONTROL");
                const QVector<PointRowRef> pts =
                    collectUnitPoints(store, table, QStringLiteral("CLOSEPOINTID"), unitIds);
                for (int i = 0; ok && i < pts.size(); ++i) {
                    const PointRowRef &p = pts.at(i);
                    QHash<QString, QString> changes;
                    queueIfChanged(store, table, p.storeRow, QStringLiteral("NODEALIAID"),
                                   nodeAliasStr, &changes);
                    queueIfChanged(store, table, p.storeRow, QStringLiteral("UNITLOGICID"),
                                   logicIdByUnit.value(p.unitId), &changes);

                    const qint64 closePt =
                        intCell(store, table, p.storeRow, QStringLiteral("CLOSEPOINTID"), 0);
                    const qint64 closeCpu =
                        intCell(store, table, p.storeRow, QStringLiteral("CLOSECPUADR"), 0);
                    const qint64 closeFun =
                        intCell(store, table, p.storeRow, QStringLiteral("CLOSEFUN"), -1);
                    const qint64 closeInf =
                        intCell(store, table, p.storeRow, QStringLiteral("CLOSEINF"), -1);
                    const qint64 closeSeq =
                        ykSlots.findOrAlloc(closeCpu, closeFun, closeInf, closePt, &ykCounter);
                    queueIfChanged(store, table, p.storeRow, QStringLiteral("CLOSESEQINNODE"),
                                   QString::number(closeSeq), &changes);

                    const qint64 tripPt =
                        intCell(store, table, p.storeRow, QStringLiteral("TRIPPOINTID"), 0);
                    const qint64 tripCpu =
                        intCell(store, table, p.storeRow, QStringLiteral("TRIPCPUADR"), 0);
                    const qint64 tripFun =
                        intCell(store, table, p.storeRow, QStringLiteral("TRIPFUN"), -1);
                    const qint64 tripInf =
                        intCell(store, table, p.storeRow, QStringLiteral("TRIPINF"), -1);
                    qint64 tripSeq = closeSeq;
                    if (tripPt > 0 || (tripFun >= 0 && tripInf >= 0)) {
                        tripSeq = ykSlots.findOrAlloc(tripCpu, tripFun, tripInf, tripPt, &ykCounter);
                    }
                    queueIfChanged(store, table, p.storeRow, QStringLiteral("TRIPSEQINNODE"),
                                   QString::number(tripSeq), &changes);

                    const qint64 stopPt =
                        intCell(store, table, p.storeRow, QStringLiteral("STOPPOINTID"), 0);
                    const qint64 stopCpu =
                        intCell(store, table, p.storeRow, QStringLiteral("STOPCPUADR"), 0);
                    const qint64 stopFun =
                        intCell(store, table, p.storeRow, QStringLiteral("STOPFUN"), -1);
                    const qint64 stopInf =
                        intCell(store, table, p.storeRow, QStringLiteral("STOPINF"), -1);
                    if (stopPt > 0 || (stopFun >= 0 && stopInf >= 0)) {
                        const qint64 stopSeq =
                            ykSlots.findOrAlloc(stopCpu, stopFun, stopInf, stopPt, &ykCounter);
                        queueIfChanged(store, table, p.storeRow, QStringLiteral("STOPSEQINNODE"),
                                       QString::number(stopSeq), &changes);
                    }
                    ok = applyRowChanges(store, table, p.storeRow, changes,
                                         &localReport.controlUpdated, error);
                }
            }

            // 3.4 RTPOWER.SEQINNODE
            {
                const QString table = QStringLiteral("RTPOWER");
                const QVector<PointRowRef> pts =
                    collectUnitPoints(store, table, QStringLiteral("POINTID"), unitIds);
                for (int i = 0; ok && i < pts.size(); ++i) {
                    const PointRowRef &p = pts.at(i);
                    const qint64 prop = intCell(store, table, p.storeRow, QStringLiteral("PROPERTY"), 0);
                    QHash<QString, QString> changes;
                    queueIfChanged(store, table, p.storeRow, QStringLiteral("NODEALIAID"),
                                   nodeAliasStr, &changes);
                    queueIfChanged(store, table, p.storeRow, QStringLiteral("UNITLOGICID"),
                                   logicIdByUnit.value(p.unitId), &changes);
                    if ((prop & 0x08) == 0) {
                        const qint64 seq = ymSlots.findOrAlloc(0, -1, -1, p.sortPointId, &ymCounter);
                        queueIfChanged(store, table, p.storeRow, QStringLiteral("SEQINNODE"),
                                       QString::number(seq), &changes);
                    }
                    ok = applyRowChanges(store, table, p.storeRow, changes,
                                         &localReport.powerUpdated, error);
                }
            }

            // 3.5 ARPSET.SEQINNODE
            {
                const QString table = QStringLiteral("ARPSET");
                const QVector<PointRowRef> pts =
                    collectUnitPoints(store, table, QStringLiteral("POINTID"), unitIds);
                for (int i = 0; ok && i < pts.size(); ++i) {
                    const PointRowRef &p = pts.at(i);
                    QHash<QString, QString> changes;
                    queueIfChanged(store, table, p.storeRow, QStringLiteral("NODEALIAID"),
                                   nodeAliasStr, &changes);
                    queueIfChanged(store, table, p.storeRow, QStringLiteral("UNITLOGICID"),
                                   logicIdByUnit.value(p.unitId), &changes);
                    const qint64 cpu = intCell(store, table, p.storeRow, QStringLiteral("CPUADR"), 0);
                    const qint64 seq = ysSlots.findOrAlloc(cpu, -1, -1, p.sortPointId, &ysCounter);
                    queueIfChanged(store, table, p.storeRow, QStringLiteral("SEQINNODE"),
                                   QString::number(seq), &changes);
                    ok = applyRowChanges(store, table, p.storeRow, changes,
                                         &localReport.setUpdated, error);
                }
            }
        }
    }

    if (!ok) {
        store->failBatch(error != nullptr ? *error : QString());
    }
    ok = store->endBatch(error) && ok;
    if (report != nullptr) {
        *report = localReport;
    }
    return ok;
}

}  // namespace studio
}  // namespace arp
