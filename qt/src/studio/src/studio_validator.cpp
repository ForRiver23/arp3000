#include "arp/studio/studio_validator.h"

#include "arp/studio/schema.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_store.h"
#include "column_labels.h"
#include "field_rules.h"
#include "studio_ui.h"
#include "unit_model.h"

#include <QHash>
#include <QSet>

#include <functional>

namespace arp {
namespace studio {

namespace {

QString dbModule() { return StudioUi::tr("数据库组态"); }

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

bool isValidIpv4(const QString &text) {
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) {
        return true;
    }
    const QStringList parts = trimmed.split(QLatin1Char('.'));
    if (parts.size() != 4) {
        return false;
    }
    for (int i = 0; i < parts.size(); ++i) {
        bool ok = false;
        const int v = parts.at(i).toInt(&ok);
        if (!ok || parts.at(i).isEmpty() || parts.at(i).size() > 3 || v < 0 || v > 255) {
            return false;
        }
    }
    return true;
}

QSet<QString> collectKeys(const StudioStore *store, const QString &table) {
    QSet<QString> keys;
    const TableDef *def = findTable(table);
    if (def == nullptr) {
        return keys;
    }
    for (int r = 0; r < store->rowCount(table); ++r) {
        const QString k = store->primaryKeyOf(table, r).trimmed();
        if (!k.isEmpty()) {
            bool ok = false;
            const QString canon = canonicalInteger(k, &ok);
            keys.insert(ok ? canon : k);
        }
    }
    return keys;
}

bool hasKey(const QSet<QString> &keys, const QString &raw) {
    const QString trimmed = raw.trimmed();
    if (trimmed.isEmpty()) {
        return false;
    }
    bool ok = false;
    const QString canon = canonicalInteger(trimmed, &ok);
    return keys.contains(ok ? canon : trimmed);
}

QString normKey(const QString &raw) {
    const QString trimmed = raw.trimmed();
    bool ok = false;
    const QString canon = canonicalInteger(trimmed, &ok);
    return ok ? canon : trimmed;
}

/* 一次设备在关联装置（LINKUNITID）的装置页里改；没有关联装置时没有页可去。 */
QString equipPageKey(const StudioStore *store, int row) {
    qint64 u = 0;
    if (parseInt(store->cell(QStringLiteral("CFGEQUIP"), row, QStringLiteral("LINKUNITID")), &u) &&
        u > 0) {
        return QStringLiteral("db.unit:") + QString::number(u);
    }
    return QString();
}

/* 点在装置页里改（间隔不建页，点表、一次设备都在装置页）。 */
QString pointPageKey(const QString &unitId) {
    qint64 u = 0;
    if (parseInt(unitId, &u) && u > 0) {
        return QStringLiteral("db.unit:") + QString::number(u);
    }
    return QString();
}

void pushIssue(QVector<ValidationIssue> *out, MessageLevel level, const char *ruleId,
               const QString &text, const QString &pageKey, const QString &objectKey) {
    ValidationIssue issue;
    issue.level = level;
    issue.ruleId = QLatin1String(ruleId);
    issue.module = dbModule();
    issue.text = text;
    issue.pageKey = pageKey;
    issue.objectKey = objectKey;
    out->append(issue);
}

void checkForeignKey(const QSet<QString> &validKeys, const QString &rawVal, bool allowZeroOrNeg,
                     const QString &ownerDesc, const char *targetTable, const QString &pageKey,
                     const QString &objectKey, QVector<ValidationIssue> *out) {
    const QString trimmed = rawVal.trimmed();
    if (trimmed.isEmpty()) {
        return;
    }
    qint64 num = 0;
    if (allowZeroOrNeg && parseInt(trimmed, &num) && num <= 0) {
        return;
    }
    if (!hasKey(validKeys, trimmed)) {
        pushIssue(out, MessageLevel::Error, "DB.FK",
                  StudioUi::tr("%1 引用了不存在的%2（ID=%3）")
                      .arg(ownerDesc, tableLabel(QLatin1String(targetTable)), trimmed),
                  pageKey, objectKey);
    }
}

void checkDuplicateNamesInScope(const StudioStore *store, const QString &table,
                                const QString &scopeCol, const QString &nameCol,
                                const std::function<QString(int row)> &pageOf,
                                QVector<ValidationIssue> *out) {
    const TableDef *def = findTable(table);
    if (def == nullptr) {
        return;
    }
    QHash<QString, QString> firstKeyByScopedName;
    for (int r = 0; r < store->rowCount(table); ++r) {
        const QString name = store->cell(table, r, nameCol).trimmed();
        if (name.isEmpty()) {
            continue;
        }
        const QString scope =
            scopeCol.isEmpty() ? QString() : normKey(store->cell(table, r, scopeCol));
        const QString pk = store->primaryKeyOf(table, r).trimmed();
        const QString mapKey = scope + QLatin1Char('\n') + name;
        if (firstKeyByScopedName.contains(mapKey)) {
            const QString pageKey =
                pageOf ? pageOf(r) : pointPageKey(store->cell(table, r, QStringLiteral("UNITID")));
            pushIssue(out, MessageLevel::Error, "DB.DUP_NAME",
                      StudioUi::tr("%1「%2」（ID=%3）与同级记录（ID=%4）重名")
                          .arg(tableLabel(table), name, pk, firstKeyByScopedName.value(mapKey)),
                      pageKey, table + QLatin1Char(':') + pk);
        } else {
            firstKeyByScopedName.insert(mapKey, pk);
        }
    }
}

}  // namespace

QVector<ValidationIssue> validateDatabaseConfig(const StudioStore *store) {
    QVector<ValidationIssue> issues;
    if (store == nullptr) {
        return issues;
    }

    const QSet<QString> siteKeys = collectKeys(store, QStringLiteral("CFGSITE"));
    const QSet<QString> bayKeys = collectKeys(store, QStringLiteral("CFGBAY"));
    const QSet<QString> equipKeys = collectKeys(store, QStringLiteral("CFGEQUIP"));
    const QSet<QString> unitKeys = collectKeys(store, QStringLiteral("RTUNITINFO"));
    const QSet<QString> modelKeys = collectKeys(store, QStringLiteral("CFGUNITMODEL"));
    const QSet<QString> voltKeys = collectKeys(store, QStringLiteral("STDVOLTAGETYPE"));
    const QSet<QString> eqTypeKeys = collectKeys(store, QStringLiteral("STDEQUIPTYPE"));
    const QSet<QString> ycKeys = collectKeys(store, QStringLiteral("RTANALOG"));
    const QSet<QString> yxKeys = collectKeys(store, QStringLiteral("RTDIGITAL"));
    const QSet<QString> ykKeys = collectKeys(store, QStringLiteral("RTCONTROL"));
    const QSet<QString> ymKeys = collectKeys(store, QStringLiteral("RTPOWER"));
    const QSet<QString> ysKeys = collectKeys(store, QStringLiteral("ARPSET"));
    const QSet<QString> calcKeys = collectKeys(store, QStringLiteral("RTCALCULATION"));
    const QSet<QString> compKeys = collectKeys(store, QStringLiteral("RTCOMPOSITESIGNAL"));
    const QSet<QString> andOrKeys = collectKeys(store, QStringLiteral("SIGYXANDOR"));
    const QSet<QString> scriptExpKeys = collectKeys(store, QStringLiteral("RTSCRIPTEXPRESSINFO"));
    const QSet<QString> wfRuleKeys = collectKeys(store, QStringLiteral("CFGWFRULE"));

    // ---------------- 1. 悬空外键（DB.FK） ----------------
    {
        const QString t = QStringLiteral("CFGBAY");
        for (int r = 0; r < store->rowCount(t); ++r) {
            const QString id = store->primaryKeyOf(t, r);
            checkForeignKey(siteKeys, store->cell(t, r, QStringLiteral("SITEID")), false,
                            StudioUi::tr("间隔 %1").arg(id), "CFGSITE", QString(),
                            QStringLiteral("CFGBAY:") + id, &issues);
        }
    }
    {
        const QString t = QStringLiteral("CFGEQUIP");
        for (int r = 0; r < store->rowCount(t); ++r) {
            const QString id = store->primaryKeyOf(t, r);
            const QString bayId = store->cell(t, r, QStringLiteral("BAYID")).trimmed();
            const QString pageKey = equipPageKey(store, r);
            const QString objKey = QStringLiteral("CFGEQUIP:") + id;
            const QString desc = StudioUi::tr("一次设备 %1").arg(id);
            checkForeignKey(bayKeys, bayId, false, desc, "CFGBAY", pageKey, objKey, &issues);
            checkForeignKey(yxKeys, store->cell(t, r, QStringLiteral("STATEYXID")), true, desc,
                            "RTDIGITAL", pageKey, objKey, &issues);
            checkForeignKey(unitKeys, store->cell(t, r, QStringLiteral("LINKUNITID")), true, desc,
                            "RTUNITINFO", pageKey, objKey, &issues);
            if (!voltKeys.isEmpty()) {
                checkForeignKey(voltKeys, store->cell(t, r, QStringLiteral("VOLTID")), true, desc,
                                "STDVOLTAGETYPE", pageKey, objKey, &issues);
            }
            if (!eqTypeKeys.isEmpty()) {
                checkForeignKey(eqTypeKeys, store->cell(t, r, QStringLiteral("EQUIPTYPE")), true,
                                desc, "STDEQUIPTYPE", pageKey, objKey, &issues);
            }
        }
    }
    {
        const QString t = QStringLiteral("RTUNITINFO");
        for (int r = 0; r < store->rowCount(t); ++r) {
            const QString id = store->primaryKeyOf(t, r);
            const QString pageKey = QStringLiteral("db.unit:") + id;
            const QString desc = StudioUi::tr("装置 %1").arg(id);
            checkForeignKey(siteKeys, store->cell(t, r, QStringLiteral("SITEID")), false, desc,
                            "CFGSITE", pageKey, QStringLiteral("RTUNITINFO#SITEID"), &issues);
            checkForeignKey(bayKeys, store->cell(t, r, QStringLiteral("BAYID")), true, desc,
                            "CFGBAY", pageKey, QStringLiteral("RTUNITINFO#BAYID"), &issues);
            checkForeignKey(modelKeys, store->cell(t, r, QStringLiteral("UNITMODELID")), true, desc,
                            "CFGUNITMODEL", pageKey, QStringLiteral("RTUNITINFO#UNITMODELID"),
                            &issues);
        }
    }
    {
        static const char *const kPtTables[] = {"RTANALOG", "RTDIGITAL", "RTCONTROL", "RTPOWER",
                                                "ARPSET"};
        for (size_t k = 0; k < sizeof(kPtTables) / sizeof(kPtTables[0]); ++k) {
            const QString t = QLatin1String(kPtTables[k]);
            for (int r = 0; r < store->rowCount(t); ++r) {
                const QString id = store->primaryKeyOf(t, r);
                const QString bayId = store->cell(t, r, QStringLiteral("BAYID")).trimmed();
                const QString unitId = store->cell(t, r, QStringLiteral("UNITID")).trimmed();
                const QString pageKey = pointPageKey(unitId);
                const QString objKey = t + QLatin1Char(':') + id;
                const QString desc = StudioUi::tr("%1 %2").arg(tableLabel(t), id);
                checkForeignKey(siteKeys, store->cell(t, r, QStringLiteral("SITEID")), false, desc,
                                "CFGSITE", pageKey, objKey, &issues);
                checkForeignKey(bayKeys, bayId, true, desc, "CFGBAY", pageKey, objKey, &issues);
                checkForeignKey(equipKeys, store->cell(t, r, QStringLiteral("EQUIPID")), true, desc,
                                "CFGEQUIP", pageKey, objKey, &issues);
                checkForeignKey(unitKeys, unitId, true, desc, "RTUNITINFO", pageKey, objKey,
                                &issues);
                if (t == QLatin1String("RTANALOG") || t == QLatin1String("RTDIGITAL")) {
                    checkForeignKey(ykKeys, store->cell(t, r, QStringLiteral("LINKCTRLID")), true,
                                    desc, "RTCONTROL", pageKey, objKey, &issues);
                }
                if (t == QLatin1String("RTANALOG")) {
                    checkForeignKey(ysKeys, store->cell(t, r, QStringLiteral("LINKYSID")), true,
                                    desc, "ARPSET", pageKey, objKey, &issues);
                }
                if (t == QLatin1String("RTDIGITAL")) {
                    checkForeignKey(yxKeys, store->cell(t, r, QStringLiteral("RELATIONFAULTYX")),
                                    true, desc, "RTDIGITAL", pageKey, objKey, &issues);
                    checkForeignKey(ycKeys, store->cell(t, r, QStringLiteral("COUNTSHOWLINKYCID")),
                                    true, desc, "RTANALOG", pageKey, objKey, &issues);
                }
                if (t == QLatin1String("RTCONTROL")) {
                    const qint64 condId =
                        intCell(store, t, r, QStringLiteral("CONDITIONEXPID"), 0);
                    if (condId > 0 && (!scriptExpKeys.isEmpty() || !calcKeys.isEmpty()) &&
                        !hasKey(scriptExpKeys, QString::number(condId)) &&
                        !hasKey(calcKeys, QString::number(condId))) {
                        pushIssue(&issues, MessageLevel::Error, "DB.FK",
                                  StudioUi::tr("%1 引用的闭锁条件表达式 CONDITIONEXPID=%2 不存在")
                                      .arg(desc)
                                      .arg(condId),
                                  pageKey, objKey);
                    }
                    const qint64 closeRule =
                        intCell(store, t, r, QStringLiteral("CLOSERULEID"), -1);
                    if (closeRule > 0 && !wfRuleKeys.isEmpty() &&
                        !hasKey(wfRuleKeys, QString::number(closeRule))) {
                        pushIssue(&issues, MessageLevel::Error, "DB.FK",
                                  StudioUi::tr("%1 引用的合闸五防规则 CLOSERULEID=%2 不存在")
                                      .arg(desc)
                                      .arg(closeRule),
                                  pageKey, objKey);
                    }
                    const qint64 tripRule =
                        intCell(store, t, r, QStringLiteral("TRIPRULEID"), -1);
                    if (tripRule > 0 && !wfRuleKeys.isEmpty() &&
                        !hasKey(wfRuleKeys, QString::number(tripRule))) {
                        pushIssue(&issues, MessageLevel::Error, "DB.FK",
                                  StudioUi::tr("%1 引用的分闸五防规则 TRIPRULEID=%2 不存在")
                                      .arg(desc)
                                      .arg(tripRule),
                                  pageKey, objKey);
                    }
                }
            }
        }
    }

    // ---------------- 2. 同级重名（DB.DUP_NAME） ----------------
    checkDuplicateNamesInScope(
        store, QStringLiteral("CFGSITE"), QString(), QStringLiteral("SITENAME"),
        [](int) { return QStringLiteral("db.sites"); }, &issues);
    checkDuplicateNamesInScope(
        store, QStringLiteral("CFGBAY"), QStringLiteral("SITEID"), QStringLiteral("BAYNAME"),
        [store](int r) {
            return QStringLiteral("db.bays:") +
                   normKey(store->cell(QStringLiteral("CFGBAY"), r, QStringLiteral("SITEID")));
        },
        &issues);
    checkDuplicateNamesInScope(
        store, QStringLiteral("CFGEQUIP"), QStringLiteral("BAYID"), QStringLiteral("EQUIPNAME"),
        [store](int r) { return equipPageKey(store, r); }, &issues);
    checkDuplicateNamesInScope(
        store, QStringLiteral("RTUNITINFO"), QStringLiteral("SITEID"), QStringLiteral("UNITNAME"),
        [store](int r) {
            return QStringLiteral("db.unit:") +
                   store->primaryKeyOf(QStringLiteral("RTUNITINFO"), r);
        },
        &issues);
    checkDuplicateNamesInScope(store, QStringLiteral("RTANALOG"), QStringLiteral("BAYID"),
                               QStringLiteral("YCSIGNALNAME"), nullptr, &issues);
    checkDuplicateNamesInScope(store, QStringLiteral("RTDIGITAL"), QStringLiteral("BAYID"),
                               QStringLiteral("YXSIGNALNAME"), nullptr, &issues);
    checkDuplicateNamesInScope(store, QStringLiteral("RTCONTROL"), QStringLiteral("BAYID"),
                               QStringLiteral("CTRLSIGNALNAME"), nullptr, &issues);
    checkDuplicateNamesInScope(store, QStringLiteral("RTPOWER"), QStringLiteral("BAYID"),
                               QStringLiteral("YMSIGNALNAME"), nullptr, &issues);
    checkDuplicateNamesInScope(store, QStringLiteral("ARPSET"), QStringLiteral("BAYID"),
                               QStringLiteral("YSSIGNALNAME"), nullptr, &issues);

    // ---------------- 3. 通道重复占用与双点/分合停点号检查（DB.CH_CONFLICT） ----------------
    {
        struct ChSpec {
            const char *table;
            const char *cpuCol;
            const char *ptCol;
            bool checkCalcBit;
        };
        static const ChSpec kSpecs[] = {
            {"RTANALOG", "CPUADR", "POINTID", true},
            {"RTDIGITAL", "CPUADR", "POINTID", true},
            {"RTCONTROL", "CLOSECPUADR", "CLOSEPOINTID", false},
            {"RTPOWER", nullptr, "POINTID", true},
            {"ARPSET", "CPUADR", "POINTID", false},
        };
        for (size_t k = 0; k < sizeof(kSpecs) / sizeof(kSpecs[0]); ++k) {
            const QString t = QLatin1String(kSpecs[k].table);
            QHash<QString, QString> seen;
            const auto registerChannel = [&](qint64 unitId, qint64 cpu, qint64 ptId,
                                             const QString &pk) {
                if (unitId <= 0 || ptId <= 0) {
                    return;
                }
                const QString chKey = QString::number(unitId) + QLatin1Char(':') +
                                      QString::number(cpu) + QLatin1Char(':') +
                                      QString::number(ptId);
                if (seen.contains(chKey)) {
                    if (!sameKey(seen.value(chKey), pk)) {
                        pushIssue(&issues, MessageLevel::Error, "DB.CH_CONFLICT",
                                  StudioUi::tr("%1 %2 与 %3 重复占用装置 %4 的通道 (CPU=%5, 点号=%6)")
                                      .arg(tableLabel(t), pk, seen.value(chKey))
                                      .arg(unitId)
                                      .arg(cpu)
                                      .arg(ptId),
                                  pointPageKey(QString::number(unitId)),
                                  t + QLatin1Char(':') + pk);
                    }
                } else {
                    seen.insert(chKey, pk);
                }
            };
            for (int r = 0; r < store->rowCount(t); ++r) {
                const qint64 unitId = intCell(store, t, r, QStringLiteral("UNITID"), 0);
                if (unitId <= 0) {
                    continue;
                }
                if (kSpecs[k].checkCalcBit) {
                    const qint64 prop = intCell(store, t, r, QStringLiteral("PROPERTY"), 0);
                    if ((prop & 0x08) != 0 || (prop & 0x80) != 0) {
                        continue;
                    }
                }
                const QString pk = store->primaryKeyOf(t, r);
                const qint64 ptId = intCell(store, t, r, QLatin1String(kSpecs[k].ptCol), 0);
                const qint64 cpu =
                    kSpecs[k].cpuCol != nullptr
                        ? intCell(store, t, r, QLatin1String(kSpecs[k].cpuCol), 0)
                        : 0;
                if (t == QLatin1String("RTDIGITAL") &&
                    intCell(store, t, r, QStringLiteral("POINTTYPE"), 0) == 1) {
                    const qint64 closeCpu =
                        intCell(store, t, r, QStringLiteral("CLOSECPUADR"), cpu);
                    const qint64 openCpu =
                        intCell(store, t, r, QStringLiteral("OPENCPUADR"), cpu);
                    const qint64 closePt =
                        intCell(store, t, r, QStringLiteral("CLOSEPOINTID"), 0);
                    const qint64 openPt =
                        intCell(store, t, r, QStringLiteral("OPENPOINTID"), 0);
                    if (closePt <= 0 || openPt <= 0 ||
                        (closeCpu == openCpu && closePt == openPt)) {
                        pushIssue(
                            &issues, MessageLevel::Error, "DB.SIGNAL_RULE",
                            StudioUi::tr("双点遥信 %1 必须配置有效且不相同的合位/分位点号 "
                                         "(CLOSEPOINTID=%2, OPENPOINTID=%3)")
                                .arg(pk)
                                .arg(closePt)
                                .arg(openPt),
                            pointPageKey(QString::number(unitId)),
                            t + QLatin1Char(':') + pk);
                    }
                    registerChannel(unitId, closeCpu, closePt, pk);
                    registerChannel(unitId, openCpu, openPt, pk);
                } else {
                    registerChannel(unitId, cpu, ptId, pk);
                }
                if (t == QLatin1String("RTCONTROL")) {
                    const qint64 tripCpu =
                        intCell(store, t, r, QStringLiteral("TRIPCPUADR"), 0);
                    const qint64 tripPt =
                        intCell(store, t, r, QStringLiteral("TRIPPOINTID"), 0);
                    registerChannel(unitId, tripCpu, tripPt, pk);
                    if (intCell(store, t, r, QStringLiteral("YKALLOWSTOP"), 0) != 0) {
                        const qint64 stopCpu =
                            intCell(store, t, r, QStringLiteral("STOPCPUADR"), 0);
                        const qint64 stopPt =
                            intCell(store, t, r, QStringLiteral("STOPPOINTID"), 0);
                        registerChannel(unitId, stopCpu, stopPt, pk);
                    }
                }
            }
        }
    }

    // ---------------- 4 & 5. 装置网络地址与主备双机一致性（DB.UNIT_NET / DB.TWIN_UNIT） ----------------
    {
        const QString nTable = QStringLiteral("RTNODEINFO");
        static const char *const kNodeIps[] = {"NODEIP1", "NODEIP2", "NODEIP3"};
        for (int r = 0; r < store->rowCount(nTable); ++r) {
            const QString id = store->primaryKeyOf(nTable, r);
            for (size_t c = 0; c < sizeof(kNodeIps) / sizeof(kNodeIps[0]); ++c) {
                const QString col = QLatin1String(kNodeIps[c]);
                const QString ip = store->cell(nTable, r, col).trimmed();
                if (!isValidIpv4(ip)) {
                    pushIssue(&issues, MessageLevel::Error, "DB.UNIT_NET",
                              StudioUi::tr("节点 %1 的 %2「%3」不是有效的 IPv4 地址")
                                  .arg(id, columnLabel(col), ip),
                              QStringLiteral("db.network"), QStringLiteral("RTNODEINFO:") + id);
                }
            }
        }
    }
    {
        const QString uTable = QStringLiteral("RTUNITINFO");
        const QString mTable = QStringLiteral("CFGUNITMODEL");
        const QString pTable = QStringLiteral("CFGCOMMPORT");

        QSet<QString> iec61850Models;
        for (int r = 0; r < store->rowCount(mTable); ++r) {
            if (intCell(store, mTable, r, QStringLiteral("UNITTYPE"), 0) == 6) {
                iec61850Models.insert(normKey(store->primaryKeyOf(mTable, r)));
            }
        }
        QHash<QString, QString> portByNodeLogic;
        QHash<QString, QString> portByNodeSectIn;
        QSet<QString> iec61850Ports;
        for (int r = 0; r < store->rowCount(pTable); ++r) {
            const QString pid = normKey(store->primaryKeyOf(pTable, r));
            const qint64 pNode = intCell(store, pTable, r, QStringLiteral("NODEALIAID"), 0);
            const qint64 pLogic = intCell(store, pTable, r, QStringLiteral("PORTLOGICID"), 0);
            const qint64 pSect = intCell(store, pTable, r, QStringLiteral("SECTID"), 0);
            const qint64 pInSect = intCell(store, pTable, r, QStringLiteral("PORTINSECTID"), 0);
            if (pLogic > 0) {
                portByNodeLogic.insert(
                    QString::number(pNode) + QLatin1Char(':') + QString::number(pLogic), pid);
            }
            if (pSect > 0 && pInSect > 0) {
                portByNodeSectIn.insert(QString::number(pNode) + QLatin1Char(':') +
                                            QString::number(pSect) + QLatin1Char(':') +
                                            QString::number(pInSect),
                                        pid);
            }
            if (intCell(store, pTable, r, QStringLiteral("PORTPROTOCOLID"), 0) == 61850) {
                iec61850Ports.insert(pid);
            }
        }

        struct TwinRef {
            QString unitId;
            QString modelId;
            QString logicName;
            qint64 logicId = -1;
        };
        struct EndpointOwner {
            QString unitId;
            qint64 logicId = -1;
            QString mountKey;
            QString commAddr;
            bool is61850 = false;
        };
        QHash<QString, TwinRef> byNodeLogicId;
        QHash<QString, TwinRef> byNodeLogicName;
        QHash<QString, QVector<EndpointOwner> > byEndpoint;  // "IP:PORT" -> all EndpointOwners
        static const char *const kUnitIps[][2] = {
            {"IPA", "PORTA"}, {"IPB", "PORTB"}, {"IPC", "PORTC"}};

        for (int r = 0; r < store->rowCount(uTable); ++r) {
            const QString id = store->primaryKeyOf(uTable, r);
            const QString pageKey = QStringLiteral("db.unit:") + id;
            const qint64 nodeAlias = intCell(store, uTable, r, QStringLiteral("NODEALIAID"), 0);
            const qint64 logicId = intCell(store, uTable, r, QStringLiteral("UNITLOGICID"), -1);
            const QString modelId = normKey(store->cell(uTable, r, QStringLiteral("UNITMODELID")));
            const QString logicName =
                store->cell(uTable, r, QStringLiteral("UNITLOGICNAME")).trimmed();
            const qint64 portLogicId = intCell(store, uTable, r, QStringLiteral("PORTLOGICID"), 0);
            const qint64 sectId = intCell(store, uTable, r, QStringLiteral("SECTID"), 0);
            const qint64 mainPortInSect =
                intCell(store, uTable, r, QStringLiteral("MAINPORTINSECTID"), 0);
            const QString commAddr = normKey(store->cell(uTable, r, QStringLiteral("COMMADDR")));

            QString mountKey;
            if (portLogicId > 0) {
                const QString lk =
                    QString::number(nodeAlias) + QLatin1Char(':') + QString::number(portLogicId);
                mountKey = portByNodeLogic.contains(lk) ? (QStringLiteral("P:") + portByNodeLogic.value(lk))
                                                        : (QStringLiteral("L:") + lk);
            } else if (sectId > 0 && mainPortInSect > 0) {
                const QString sk = QString::number(nodeAlias) + QLatin1Char(':') +
                                   QString::number(sectId) + QLatin1Char(':') +
                                   QString::number(mainPortInSect);
                mountKey = portByNodeSectIn.contains(sk) ? (QStringLiteral("P:") + portByNodeSectIn.value(sk))
                                                         : (QStringLiteral("S:") + sk);
            }

            const qint64 unitProto = intCell(store, uTable, r, QStringLiteral("PROTOCOL"), 0);
            const QString resolvedPid = mountKey.startsWith(QLatin1String("P:")) ? mountKey.mid(2) : QString();
            const bool is61850 = (unitProto == 61850) || iec61850Models.contains(modelId) ||
                                 (!resolvedPid.isEmpty() && iec61850Ports.contains(resolvedPid));

            for (size_t c = 0; c < sizeof(kUnitIps) / sizeof(kUnitIps[0]); ++c) {
                const QString ipCol = QLatin1String(kUnitIps[c][0]);
                const QString portCol = QLatin1String(kUnitIps[c][1]);
                const QString ip = store->cell(uTable, r, ipCol).trimmed();
                if (ip.isEmpty()) {
                    continue;
                }
                if (!isValidIpv4(ip)) {
                    pushIssue(&issues, MessageLevel::Error, "DB.UNIT_NET",
                              StudioUi::tr("装置 %1 的 %2「%3」不是有效的 IPv4 地址")
                                  .arg(id, columnLabel(ipCol), ip),
                              pageKey, QStringLiteral("RTUNITINFO#") + ipCol);
                    continue;
                }
                qint64 port = intCell(store, uTable, r, portCol, 0);
                if (is61850 && port <= 0) {
                    port = 102;
                }
                const QString ep = ip + QLatin1Char(':') + QString::number(port);
                const QVector<EndpointOwner> prevList = byEndpoint.value(ep);
                for (int p = 0; p < prevList.size(); ++p) {
                    const EndpointOwner &prev = prevList.at(p);
                    if (sameKey(prev.unitId, id)) {
                        pushIssue(&issues, MessageLevel::Error, "DB.UNIT_NET",
                                  StudioUi::tr("装置 %1 的多网地址 %2 重复配置")
                                      .arg(id, ep),
                                  pageKey, QStringLiteral("RTUNITINFO#") + ipCol);
                        break;
                    }
                    const bool sameTwin = (logicId > 0 && prev.logicId == logicId);
                    // 非 61850 规约（IEC 104 / Modbus TCP 等通管机或网关汇集）：同一采集口下不同通讯地址的多台装置
                    // 共用该端口级对端 IP:PORT 属于正常组态，但必须逐一核对全部同端点装置防第 2/3 台撞地址。
                    const bool sharedGatewayPort =
                        (!is61850 && !prev.is61850 && !mountKey.isEmpty() &&
                         mountKey == prev.mountKey && !commAddr.isEmpty() &&
                         commAddr != prev.commAddr);
                    if (!sameTwin && !sharedGatewayPort) {
                        pushIssue(&issues, MessageLevel::Error, "DB.UNIT_NET",
                                  StudioUi::tr("装置 %1 与装置 %2 的网络地址 %3 冲突")
                                      .arg(id, prev.unitId, ep),
                                  pageKey, QStringLiteral("RTUNITINFO#") + ipCol);
                        break;
                    }
                }
                EndpointOwner owner;
                owner.unitId = id;
                owner.logicId = logicId;
                owner.mountKey = mountKey;
                owner.commAddr = commAddr;
                owner.is61850 = is61850;
                byEndpoint[ep].append(owner);
            }

            if (logicId > 0) {
                const QString key = QString::number(nodeAlias) + QLatin1Char(':') +
                                    QString::number(logicId);
                if (byNodeLogicId.contains(key)) {
                    const TwinRef &first = byNodeLogicId.value(key);
                    if (!first.modelId.isEmpty() && !modelId.isEmpty() &&
                        first.modelId != modelId) {
                        pushIssue(&issues, MessageLevel::Error, "DB.TWIN_UNIT",
                                  StudioUi::tr("主备装置 %1 与 %2 共用逻辑号 %3，但二次设备模板不一致")
                                      .arg(id, first.unitId)
                                      .arg(logicId),
                                  pageKey, QStringLiteral("RTUNITINFO#UNITMODELID"));
                    }
                    if (!first.logicName.isEmpty() && !logicName.isEmpty() &&
                        first.logicName != logicName) {
                        pushIssue(&issues, MessageLevel::Error, "DB.TWIN_UNIT",
                                  StudioUi::tr("主备装置 %1 与 %2 共用逻辑号 %3，但逻辑名称「%4」与「%5」不一致")
                                      .arg(id, first.unitId)
                                      .arg(logicId)
                                      .arg(logicName, first.logicName),
                                  pageKey, QStringLiteral("RTUNITINFO#UNITLOGICNAME"));
                    }
                } else {
                    TwinRef ref;
                    ref.unitId = id;
                    ref.modelId = modelId;
                    ref.logicName = logicName;
                    ref.logicId = logicId;
                    byNodeLogicId.insert(key, ref);
                }
            }

            if (!logicName.isEmpty()) {
                const QString key = QString::number(nodeAlias) + QLatin1Char('\n') + logicName;
                if (byNodeLogicName.contains(key)) {
                    const TwinRef &first = byNodeLogicName.value(key);
                    if (logicId <= 0 || first.logicId != logicId) {
                        pushIssue(&issues, MessageLevel::Error, "DB.TWIN_UNIT",
                                  StudioUi::tr("非互备装置 %1 与 %2 重用了相同的逻辑名称「%3」")
                                      .arg(id, first.unitId, logicName),
                                  pageKey, QStringLiteral("RTUNITINFO#UNITLOGICNAME"));
                    }
                } else {
                    TwinRef ref;
                    ref.unitId = id;
                    ref.modelId = modelId;
                    ref.logicName = logicName;
                    ref.logicId = logicId;
                    byNodeLogicName.insert(key, ref);
                }
            }
        }
    }

    // ---------------- 6. 跨表编号唯一（DB.SN_UNIQUE：WFEQUIPSN 与 YCSN 全局唯一） ----------------
    {
        QHash<QString, QString> snOwner;
        const QString eqTable = QStringLiteral("CFGEQUIP");
        for (int r = 0; r < store->rowCount(eqTable); ++r) {
            const QString sn = store->cell(eqTable, r, QStringLiteral("WFEQUIPSN")).trimmed();
            if (sn.isEmpty()) {
                continue;
            }
            const QString id = store->primaryKeyOf(eqTable, r);
            if (snOwner.contains(sn)) {
                pushIssue(&issues, MessageLevel::Error, "DB.SN_UNIQUE",
                          StudioUi::tr("一次设备 %1 的五防编号「%2」与 %3 冲突")
                              .arg(id, sn, snOwner.value(sn)),
                          equipPageKey(store, r), QStringLiteral("CFGEQUIP:") + id);
            } else {
                snOwner.insert(sn, StudioUi::tr("一次设备 %1").arg(id));
            }
        }
        const QString ycTable = QStringLiteral("RTANALOG");
        for (int r = 0; r < store->rowCount(ycTable); ++r) {
            const QString sn = store->cell(ycTable, r, QStringLiteral("YCSN")).trimmed();
            if (sn.isEmpty()) {
                continue;
            }
            const QString id = store->primaryKeyOf(ycTable, r);
            if (snOwner.contains(sn)) {
                pushIssue(&issues, MessageLevel::Error, "DB.SN_UNIQUE",
                          StudioUi::tr("遥测 %1 的遥测编号「%2」与 %3 冲突")
                              .arg(id, sn, snOwner.value(sn)),
                          pointPageKey(store->cell(ycTable, r, QStringLiteral("UNITID"))),
                          QStringLiteral("RTANALOG:") + id);
            } else {
                snOwner.insert(sn, StudioUi::tr("遥测 %1").arg(id));
            }
        }
    }

    // ---------------- 7. 信号位掩码、限值递增与互斥规则（DB.SIGNAL_RULE） ----------------
    {
        static const char *const kRuleTables[] = {"RTANALOG", "RTDIGITAL", "RTPOWER"};
        for (size_t k = 0; k < sizeof(kRuleTables) / sizeof(kRuleTables[0]); ++k) {
            const QString t = QLatin1String(kRuleTables[k]);
            for (int r = 0; r < store->rowCount(t); ++r) {
                const QString id = store->primaryKeyOf(t, r);
                const QStringList rowProblems = checkSignalRowRules(t, store->row(t, r));
                const QString pageKey = pointPageKey(store->cell(t, r, QStringLiteral("UNITID")));
                for (int p = 0; p < rowProblems.size(); ++p) {
                    pushIssue(&issues, MessageLevel::Error, "DB.SIGNAL_RULE",
                              StudioUi::tr("%1 %2：%3")
                                  .arg(tableLabel(t), id, rowProblems.at(p)),
                              pageKey, t + QLatin1Char(':') + id);
                }
            }
        }
    }

    // ---------------- 8. IEC 61850 映射一致性（DB.61850） ----------------
    {
        // 建立 (DEVICEID, APPDATATYPE, SCADALINKID) -> VARASSOC 集合与 (DEVICEID, SCADALINKID) -> SOEASSOC 集合。
        QSet<QString> varAssocSet;
        const QString varTable = QStringLiteral("VARASSOCTABLE61850");
        for (int r = 0; r < store->rowCount(varTable); ++r) {
            varAssocSet.insert(normKey(store->cell(varTable, r, QStringLiteral("DEVICEID"))) +
                               QLatin1Char(':') +
                               normKey(store->cell(varTable, r, QStringLiteral("APPDATATYPE"))) +
                               QLatin1Char(':') +
                               normKey(store->cell(varTable, r, QStringLiteral("SCADALINKID"))));
        }
        QSet<QString> soeAssocSet;
        const QString soeTable = QStringLiteral("SOEASSOCTABLE61850");
        for (int r = 0; r < store->rowCount(soeTable); ++r) {
            soeAssocSet.insert(normKey(store->cell(soeTable, r, QStringLiteral("DEVICEID"))) +
                               QLatin1Char(':') +
                               normKey(store->cell(soeTable, r, QStringLiteral("SCADALINKID"))));
        }

        const QString uTable = QStringLiteral("RTUNITINFO");
        const QString mTable = QStringLiteral("CFGUNITMODEL");
        const TableDef &ptDef = unitModelPointTable();
        const int ptIdCol = ptDef.indexOf(QStringLiteral("ID"));
        const int ycVarCol = ptDef.indexOf(QStringLiteral("YCMMSVARNAME61850"));
        const int ycDsCol = ptDef.indexOf(QStringLiteral("YCDATASETNAME61850"));
        const int ycLvlCol = ptDef.indexOf(QStringLiteral("YCLEVEL61850"));
        const int yxVarCol = ptDef.indexOf(QStringLiteral("YXMMSVARNAME61850"));
        const int yxDsCol = ptDef.indexOf(QStringLiteral("YXDATASETNAME61850"));
        const int yxLvlCol = ptDef.indexOf(QStringLiteral("YXLEVEL61850"));
        const int yxSoeTCol = ptDef.indexOf(QStringLiteral("YXSOETLEVEL61850"));
        const int ymExtCol = ptDef.indexOf(QStringLiteral("YMEXTINFO"));

        for (int r = 0; r < store->rowCount(uTable); ++r) {
            const QString modelId = store->cell(uTable, r, QStringLiteral("UNITMODELID")).trimmed();
            const int mRow = modelId.isEmpty()
                                 ? -1
                                 : store->findRow(mTable, QStringLiteral("UNITMODELID"), modelId);
            if (mRow < 0 || !sameKey(store->cell(mTable, mRow, QStringLiteral("UNITTYPE")),
                                     QStringLiteral("6"))) {
                continue;
            }
            const QString unitId = store->primaryKeyOf(uTable, r);
            const QString unitKey = normKey(unitId);
            const QString pageKey = QStringLiteral("db.unit:") + unitId;
            const QString iedName = store->cell(uTable, r, QStringLiteral("IEDNAME")).trimmed();
            const QString modelName =
                store->cell(mTable, mRow, QStringLiteral("UNITMODELNAME")).trimmed();
            const QString templateIed =
                store->cell(mTable, mRow, QStringLiteral("SERVERNAME61850")).trimmed();

            if (iedName.isEmpty()) {
                pushIssue(&issues, MessageLevel::Warning, "DB.61850",
                          StudioUi::tr("61850 装置 %1 未填写 IED 名称（IEDNAME）").arg(unitId),
                          pageKey, QStringLiteral("RTUNITINFO#IEDNAME"));
            } else if (iedName.toUtf8().size() > 20) {
                pushIssue(&issues, MessageLevel::Error, "DB.61850",
                          StudioUi::tr("61850 装置 %1 的 IEDNAME「%2」超过 20 字节列宽")
                              .arg(unitId, iedName),
                          pageKey, QStringLiteral("RTUNITINFO#IEDNAME"));
            }

            QVector<RecordRow> tplPoints;
            QString ignoredErr;
            QHash<QString, int> tplByPtId;
            QHash<QString, int> tplByMms[3];
            if (!modelName.isEmpty() && store->loadModelPoints(modelName, &tplPoints, &ignoredErr)) {
                for (int t = 0; t < tplPoints.size(); ++t) {
                    const RecordRow &tpl = tplPoints.at(t);
                    const QString pid = normKey(tpl.value(ptIdCol));
                    if (!pid.isEmpty()) {
                        tplByPtId.insert(pid, t);
                    }
                    const QString ycV = tpl.value(ycVarCol).trimmed();
                    if (!ycV.isEmpty()) {
                        tplByMms[0].insert(ycV, t);
                        tplByMms[0].insert(replaceMmsIedPrefix(ycV, templateIed, iedName), t);
                    }
                    const QString yxV = tpl.value(yxVarCol).trimmed();
                    if (!yxV.isEmpty()) {
                        tplByMms[1].insert(yxV, t);
                        tplByMms[1].insert(replaceMmsIedPrefix(yxV, templateIed, iedName), t);
                    }
                    const QString ymV = ymExtCol >= 0
                                            ? tpl.value(ymExtCol).section(QLatin1Char(';'), 0, 0).trimmed()
                                            : QString();
                    if (!ymV.isEmpty()) {
                        tplByMms[2].insert(ymV, t);
                        tplByMms[2].insert(replaceMmsIedPrefix(ymV, templateIed, iedName), t);
                    }
                }
            }

            const QString effectivePrefix = iedName.isEmpty() ? templateIed : iedName;

            // 检查 RTANALOG / RTDIGITAL / RTPOWER 的 MMSVARNAME 前缀与 VARASSOC/SOEASSOC 完备性。
            const char *const k61850Tables[] = {"RTANALOG", "RTDIGITAL", "RTPOWER"};
            const char *const kAppTypes[] = {"1", "2", "3"};
            const int varCols[3] = {ycVarCol, yxVarCol, ymExtCol};
            for (int kind = 0; kind < 3; ++kind) {
                const QString ptTable = QLatin1String(k61850Tables[kind]);
                const QString appType = QLatin1String(kAppTypes[kind]);
                for (int pr = 0; pr < store->rowCount(ptTable); ++pr) {
                    if (!sameKey(store->cell(ptTable, pr, QStringLiteral("UNITID")), unitId)) {
                        continue;
                    }
                    const qint64 prop = intCell(store, ptTable, pr, QStringLiteral("PROPERTY"), 0);
                    if ((prop & 0x08) != 0 || (prop & 0x80) != 0) {
                        continue;
                    }
                    const QString sigId = store->primaryKeyOf(ptTable, pr);
                    const QString ptPage =
                        pointPageKey(unitId);
                    const QString ptObj = ptTable + QLatin1Char(':') + sigId;
                    const QString mms =
                        store->cell(ptTable, pr, QStringLiteral("MMSVARNAME")).trimmed();
                    if (mms.isEmpty()) {
                        pushIssue(&issues, MessageLevel::Warning, "DB.61850",
                                  StudioUi::tr("61850 装置 %1 的%2 %3 缺少 MMSVARNAME")
                                      .arg(unitId, tableLabel(ptTable), sigId),
                                  ptPage, ptObj);
                    } else if (!effectivePrefix.isEmpty() && !mms.startsWith(effectivePrefix)) {
                        pushIssue(&issues, MessageLevel::Error, "DB.61850",
                                  StudioUi::tr("61850 装置 %1 的%2 %3 MMSVARNAME「%4」与装置 IED 前缀「%5」不一致")
                                      .arg(unitId, tableLabel(ptTable), sigId, mms, effectivePrefix),
                                  ptPage, ptObj);
                    }
                    int tIdx = tplByPtId.value(
                        normKey(store->cell(ptTable, pr, QStringLiteral("POINTID"))), -1);
                    if (tIdx >= 0 && varCols[kind] >= 0 &&
                        tplPoints.at(tIdx).value(varCols[kind]).trimmed().isEmpty()) {
                        tIdx = -1;
                    }
                    if (tIdx < 0 && !mms.isEmpty()) {
                        tIdx = tplByMms[kind].value(mms, -1);
                    }
                    if (tIdx >= 0) {
                        const RecordRow &tpl = tplPoints.at(tIdx);
                        QString ds;
                        QString lvl;
                        if (kind == 0) {
                            ds = tpl.value(ycDsCol).trimmed();
                            lvl = tpl.value(ycLvlCol).trimmed();
                        } else if (kind == 1) {
                            ds = tpl.value(yxDsCol).trimmed();
                            lvl = tpl.value(yxLvlCol).trimmed();
                        } else if (ymExtCol >= 0) {
                            const QStringList parts = tpl.value(ymExtCol).split(QLatin1Char(';'));
                            for (int p = 1; p < parts.size(); ++p) {
                                const QString item = parts.at(p).trimmed();
                                if (item.startsWith(QStringLiteral("数据集="))) {
                                    ds = item.mid(4).trimmed();
                                } else if (item.startsWith(QStringLiteral("层级="))) {
                                    lvl = item.mid(3).trimmed();
                                }
                            }
                        }
                        if (!ds.isEmpty() && !lvl.isEmpty()) {
                            const QString vk = unitKey + QLatin1Char(':') + appType +
                                               QLatin1Char(':') + normKey(sigId);
                            if (!varAssocSet.contains(vk)) {
                                pushIssue(&issues, MessageLevel::Error, "DB.61850",
                                          StudioUi::tr("61850 装置 %1 的%2 %3 缺失 VARASSOCTABLE61850 关联记录")
                                              .arg(unitId, tableLabel(ptTable), sigId),
                                          ptPage, ptObj);
                            }
                            if (kind == 1) {
                                const QString tLvl = tpl.value(yxSoeTCol).trimmed();
                                if (!tLvl.isEmpty() && tLvl != QLatin1String("-1")) {
                                    const QString sk = unitKey + QLatin1Char(':') + normKey(sigId);
                                    if (!soeAssocSet.contains(sk)) {
                                        pushIssue(&issues, MessageLevel::Error, "DB.61850",
                                                  StudioUi::tr("61850 装置 %1 的遥信 %2 缺失 SOEASSOCTABLE61850 时标映射")
                                                      .arg(unitId, sigId),
                                                  ptPage, ptObj);
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // ---------------- 9. 计算量与历史存储引用完整性（DB.CALC_REF） ----------------
    {
        // 检查 HTDAYSTORE 登记的测点是否仍在 RTANALOG / RTDIGITAL / RTPOWER 中（原列名为 SIGTYPE / SIGID）。
        const QString hTable = QStringLiteral("HTDAYSTORE");
        for (int r = 0; r < store->rowCount(hTable); ++r) {
            const qint64 sigType = intCell(store, hTable, r, QStringLiteral("SIGTYPE"), 0);
            const QString sigId = store->cell(hTable, r, QStringLiteral("SIGID")).trimmed();
            const QString pk = store->primaryKeyOf(hTable, r);
            if (sigType == 1 && !hasKey(ycKeys, sigId)) {
                pushIssue(&issues, MessageLevel::Error, "DB.CALC_REF",
                          StudioUi::tr("历史存储登记 %1 引用的遥测 %2 已不存在").arg(pk, sigId),
                          QString(), QStringLiteral("HTDAYSTORE:") + pk);
            } else if (sigType == 2 && !hasKey(yxKeys, sigId)) {
                pushIssue(&issues, MessageLevel::Error, "DB.CALC_REF",
                          StudioUi::tr("历史存储登记 %1 引用的遥信 %2 已不存在").arg(pk, sigId),
                          QString(), QStringLiteral("HTDAYSTORE:") + pk);
            } else if (sigType == 3 && !hasKey(ymKeys, sigId)) {
                pushIssue(&issues, MessageLevel::Error, "DB.CALC_REF",
                          StudioUi::tr("历史存储登记 %1 引用的遥脉 %2 已不存在").arg(pk, sigId),
                          QString(), QStringLiteral("HTDAYSTORE:") + pk);
            }
        }
        // 标记为计算量（PROPERTY & 0x08）的测点应关联有效且存在于 RTCALCULATION 的 CALCID（>0）。
        static const char *const kCalcTables[] = {"RTANALOG", "RTDIGITAL", "RTPOWER"};
        for (size_t k = 0; k < sizeof(kCalcTables) / sizeof(kCalcTables[0]); ++k) {
            const QString t = QLatin1String(kCalcTables[k]);
            for (int r = 0; r < store->rowCount(t); ++r) {
                const qint64 prop = intCell(store, t, r, QStringLiteral("PROPERTY"), 0);
                const qint64 calcId = intCell(store, t, r, QStringLiteral("CALCID"), 0);
                const QString id = store->primaryKeyOf(t, r);
                if ((prop & 0x08) != 0 && calcId <= 0) {
                    pushIssue(&issues, MessageLevel::Warning, "DB.CALC_REF",
                              StudioUi::tr("%1 %2 标记为计算量但未关联计算公式（CALCID=%3）")
                                  .arg(tableLabel(t), id)
                                  .arg(calcId),
                              pointPageKey(store->cell(t, r, QStringLiteral("UNITID"))),
                              t + QLatin1Char(':') + id);
                } else if (((prop & 0x08) != 0 || (!calcKeys.isEmpty() && calcId > 0)) &&
                           calcId > 0 && !hasKey(calcKeys, QString::number(calcId))) {
                    pushIssue(&issues, MessageLevel::Error, "DB.CALC_REF",
                              StudioUi::tr("%1 %2 引用的计算公式 CALCID=%3 在计算量表中不存在")
                                  .arg(tableLabel(t), id)
                                  .arg(calcId),
                              pointPageKey(store->cell(t, r, QStringLiteral("UNITID"))),
                              t + QLatin1Char(':') + id);
                }
            }
        }
        // 标记为特殊合成（PROPERTY & 0x80）的遥信应关联有效且存在于合成信号表的 SPECCOMPSIGID（>0）。
        const QString yxTable = QStringLiteral("RTDIGITAL");
        for (int r = 0; r < store->rowCount(yxTable); ++r) {
            const qint64 prop = intCell(store, yxTable, r, QStringLiteral("PROPERTY"), 0);
            const qint64 compId = intCell(store, yxTable, r, QStringLiteral("SPECCOMPSIGID"), -1);
            const QString id = store->primaryKeyOf(yxTable, r);
            if ((prop & 0x80) != 0 && compId <= 0) {
                pushIssue(&issues, MessageLevel::Warning, "DB.CALC_REF",
                          StudioUi::tr("遥信 %1 标记为特殊合成但未关联合成信号（SPECCOMPSIGID=%2）")
                              .arg(id)
                              .arg(compId),
                          pointPageKey(store->cell(yxTable, r, QStringLiteral("UNITID"))),
                          QStringLiteral("RTDIGITAL:") + id);
            } else if (((prop & 0x80) != 0 ||
                        ((!compKeys.isEmpty() || !andOrKeys.isEmpty()) && compId > 0)) &&
                       compId > 0 && !hasKey(compKeys, QString::number(compId)) &&
                       !hasKey(andOrKeys, QString::number(compId))) {
                pushIssue(&issues, MessageLevel::Error, "DB.CALC_REF",
                          StudioUi::tr("遥信 %1 引用的特殊合成信号 SPECCOMPSIGID=%2 不存在")
                              .arg(id)
                              .arg(compId),
                          pointPageKey(store->cell(yxTable, r, QStringLiteral("UNITID"))),
                          QStringLiteral("RTDIGITAL:") + id);
            }
        }
    }

    return issues;
}

bool repairDatabaseConfig(StudioStore *store, DatabaseRepairReport *report, QString *error) {
    DatabaseRepairReport localReport;
    if (store == nullptr) {
        if (report != nullptr) {
            *report = localReport;
        }
        return false;
    }
    store->beginBatch();
    bool ok = rebuildSeqInNode(store, QString(), &localReport.seqInNode, error);
    const QString uTable = QStringLiteral("RTUNITINFO");
    const QString mTable = QStringLiteral("CFGUNITMODEL");
    for (int r = 0; ok && r < store->rowCount(uTable); ++r) {
        const QString modelId = store->cell(uTable, r, QStringLiteral("UNITMODELID")).trimmed();
        const int mRow = modelId.isEmpty()
                             ? -1
                             : store->findRow(mTable, QStringLiteral("UNITMODELID"), modelId);
        if (mRow >= 0 &&
            sameKey(store->cell(mTable, mRow, QStringLiteral("UNITTYPE")), QStringLiteral("6"))) {
            const QString unitId = store->primaryKeyOf(uTable, r);
            if (!store->syncUnit61850Assoc(unitId, error)) {
                ok = false;
                break;
            }
            ++localReport.synced61850Units;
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

int reportValidationIssues(StudioContext *context, const QString &module,
                           const QVector<ValidationIssue> &issues, const QString &passText) {
    int errors = 0;
    if (context == nullptr) {
        for (int i = 0; i < issues.size(); ++i) {
            if (issues.at(i).level == MessageLevel::Error) {
                ++errors;
            }
        }
        return errors;
    }
    for (int i = 0; i < issues.size(); ++i) {
        const ValidationIssue &it = issues.at(i);
        if (it.level == MessageLevel::Error) {
            ++errors;
        }
        context->report(it.level, it.module.isEmpty() ? module : it.module, it.text, it.pageKey,
                        it.objectKey);
    }
    if (issues.isEmpty()) {
        context->report(MessageLevel::Info, module,
                        passText.isEmpty() ? StudioUi::tr("配置校验通过，未发现问题") : passText);
    }
    return errors;
}

}  // namespace studio
}  // namespace arp
