#include "bay_actions.h"

#include "arp/studio/schema.h"
#include "arp/studio/seq_in_node.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_store.h"
#include "arp/ui/metrics.h"
#include "arp/ui/widgets.h"
#include "database_pages.h"
#include "field_rules.h"
#include "studio_ui.h"
#include "unit_page.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QGuiApplication>
#include <QHash>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QScreen>
#include <QVBoxLayout>
#include <QWindow>

#include <memory>

namespace arp {
namespace studio {

namespace {

const char *const kPointTables[] = {"RTANALOG", "RTDIGITAL", "RTCONTROL", "RTPOWER", "ARPSET"};

QString cellOf(const StudioStore *store, const QString &table, const QString &key,
               const char *column) {
    const TableDef *def = findTable(table);
    const int row = def == nullptr ? -1 : store->findRow(table, def->primaryKey, key);
    return row < 0 ? QString() : store->cell(table, row, QLatin1String(column));
}

const char *nameColumnOf(const QString &table) {
    if (table == QLatin1String("RTANALOG")) {
        return "YCSIGNALNAME";
    }
    if (table == QLatin1String("RTDIGITAL")) {
        return "YXSIGNALNAME";
    }
    if (table == QLatin1String("RTCONTROL")) {
        return "CTRLSIGNALNAME";
    }
    if (table == QLatin1String("RTPOWER")) {
        return "YMSIGNALNAME";
    }
    return "YSSIGNALNAME";
}

QString moduleName() { return StudioUi::tr("数据库组态"); }

/* 一列的空白值（NOT NULL 的数字列是 0）：解除关联、移出间隔时写它。 */
QString blankOf(const QString &table, const QString &column) {
    const TableDef *def = findTable(table);
    const int c = def == nullptr ? -1 : def->indexOf(column);
    return c < 0 ? QString() : blankValue(def->columns.at(c));
}

bool noBay(const QString &bayId) {
    const QString trimmed = bayId.trimmed();
    return trimmed.isEmpty() || trimmed == QLatin1String("0");
}

QString normalizedBayOfUnit(const StudioStore *store, const QString &unitId) {
    const QString raw = cellOf(store, QStringLiteral("RTUNITINFO"), unitId, "BAYID").trimmed();
    return noBay(raw) ? QString() : raw;
}

/* 装置（及同间隔装置）名下的一类点选项。 */
QVector<ParamChoice> pointsForUnitOrBay(const StudioStore *store, const QString &table,
                                        const QString &unitId, const QString &bayId) {
    QVector<ParamChoice> points;
    for (int r = 0; r < store->rowCount(table); ++r) {
        const bool sameUnit = sameKey(store->cell(table, r, QStringLiteral("UNITID")), unitId);
        const bool sameBay =
            !noBay(bayId) && sameKey(store->cell(table, r, QStringLiteral("BAYID")), bayId);
        if (sameUnit || sameBay) {
            points.append(ParamChoice{store->primaryKeyOf(table, r),
                                      store->cell(table, r, QLatin1String(nameColumnOf(table)))});
        }
    }
    return points;
}

/* 按主键改一行的几列；没有这一行时什么也不做。 */
bool updateByKey(StudioStore *store, const QString &table, const QString &key,
                 const QHash<QString, QString> &values, QString *error) {
    const TableDef *def = findTable(table);
    const int row = def == nullptr ? -1 : store->findRow(table, def->primaryKey, key);
    return row < 0 || store->updateCells(table, row, values, error);
}

/* 一批写库的收尾：前面失败时整批回滚，提交失败时报提交的原因。 */
bool finishBatch(StudioStore *store, bool ok, QString *error) {
    if (!ok) {
        store->failBatch(error != nullptr ? *error : QString());
    }
    QString commitError;
    if (!store->endBatch(&commitError) && ok) {
        if (error != nullptr) {
            *error = commitError;
        }
        return false;
    }
    return ok;
}

/* 间隔里的装置（UNITID、名称）。 */
QVector<ParamChoice> unitsInBay(const StudioStore *store, const QString &bayId) {
    QVector<ParamChoice> units;
    const QString table = QStringLiteral("RTUNITINFO");
    for (int r = 0; r < store->rowCount(table); ++r) {
        if (sameKey(store->cell(table, r, QStringLiteral("BAYID")), bayId)) {
            const QString id = store->cell(table, r, QStringLiteral("UNITID"));
            units.append(
                ParamChoice{id, recordCaption(store, table, id, QStringLiteral("UNITNAME"))});
        }
    }
    return units;
}

/* 间隔里一类点（遥信、遥控）的选项。 */
QVector<ParamChoice> pointsInBay(const StudioStore *store, const QString &table,
                                 const QString &bayId) {
    QVector<ParamChoice> points;
    for (int r = 0; r < store->rowCount(table); ++r) {
        if (sameKey(store->cell(table, r, QStringLiteral("BAYID")), bayId)) {
            points.append(ParamChoice{store->primaryKeyOf(table, r),
                                      store->cell(table, r, QLatin1String(nameColumnOf(table)))});
        }
    }
    return points;
}

/* 一台装置连同名下的点、关联到它的一次设备移到 bayId（为空表示不属于间隔）。 */
bool moveUnit(StudioStore *store, const QString &unitId, const QString &bayId, QString *error) {
    QHash<QString, QString> unit;
    unit.insert(QStringLiteral("BAYID"), bayId);
    bool ok = updateByKey(store, QStringLiteral("RTUNITINFO"), unitId, unit, error);
    QStringList tables;
    for (size_t t = 0; t < sizeof(kPointTables) / sizeof(kPointTables[0]); ++t) {
        tables << QLatin1String(kPointTables[t]);
    }
    tables << QStringLiteral("CFGEQUIP");
    for (int t = 0; ok && t < tables.size(); ++t) {
        const QString &table = tables.at(t);
        const QString owner = table == QLatin1String("CFGEQUIP") ? QStringLiteral("LINKUNITID")
                                                                 : QStringLiteral("UNITID");
        QHash<QString, QString> values;
        values.insert(QStringLiteral("BAYID"),
                      bayId.isEmpty() ? blankOf(table, QStringLiteral("BAYID")) : bayId);
        for (int r = 0; ok && r < store->rowCount(table); ++r) {
            if (sameKey(store->cell(table, r, owner), unitId)) {
                ok = store->updateCells(table, r, values, error);
            }
        }
    }
    return ok;
}

}  // namespace

bool insertBayEquip(StudioStore *store, const QString &bayId, const EquipEdit &edit, QString *newId,
                    QString *error) {
    const QString table = QStringLiteral("CFGEQUIP");
    const TableDef *def = findTable(table);
    RecordRow row = store->blankRow(table);
    const QString id = store->suggestId(table);
    QHash<QString, QString> values = edit.values;
    values.insert(def->primaryKey, id);
    values.insert(QStringLiteral("BAYID"),
                  noBay(bayId) ? blankOf(table, QStringLiteral("BAYID")) : bayId);
    values.insert(QStringLiteral("STATEYXID"),
                  edit.stateYx.isEmpty() ? QStringLiteral("-1") : edit.stateYx);
    for (QHash<QString, QString>::const_iterator it = values.constBegin(); it != values.constEnd();
         ++it) {
        const int c = def->indexOf(it.key());
        if (c >= 0) {
            row[c] = it.value();
        }
    }
    store->beginBatch();
    bool ok = store->insertRow(table, row, error);
    // 位置遥信、遥控挂到这台设备上，位置遥信指向遥控（运行时据此弹「遥控…」、进操作票、做五防）。
    if (ok && !edit.stateYx.isEmpty()) {
        QHash<QString, QString> yx;
        yx.insert(QStringLiteral("EQUIPID"), id);
        yx.insert(QStringLiteral("LINKCTRLID"),
                  edit.control.isEmpty()
                      ? blankOf(QStringLiteral("RTDIGITAL"), QStringLiteral("LINKCTRLID"))
                      : edit.control);
        ok = updateByKey(store, QStringLiteral("RTDIGITAL"), edit.stateYx, yx, error);
    }
    if (ok && !edit.control.isEmpty()) {
        QHash<QString, QString> yk;
        yk.insert(QStringLiteral("EQUIPID"), id);
        ok = updateByKey(store, QStringLiteral("RTCONTROL"), edit.control, yk, error);
    }
    ok = finishBatch(store, ok, error);
    if (ok && newId != nullptr) {
        *newId = id;
    }
    return ok;
}

bool addBayEquip(StudioContext *context, const QString &bayId, QWidget *parent) {
    StudioStore *store = context->store();
    EquipEdit initial;
    const QVector<ParamChoice> units = unitsInBay(store, bayId);
    if (!units.isEmpty()) {
        initial.values.insert(QStringLiteral("LINKUNITID"), units.first().value);
    }
    EquipDialog dialog(store, units, pointsInBay(store, QStringLiteral("RTDIGITAL"), bayId),
                       pointsInBay(store, QStringLiteral("RTCONTROL"), bayId), initial, false,
                       parent);
    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    QString id;
    QString error;
    if (!insertBayEquip(store, bayId, dialog.result(), &id, &error)) {
        context->report(MessageLevel::Error, moduleName(), error);
        arp::ui::Notice::warning(parent, StudioUi::tr("添加一次设备"), error);
        return false;
    }
    context->report(MessageLevel::Info, moduleName(),
                    StudioUi::tr("已添加一次设备「%1」")
                        .arg(dialog.result().values.value(QStringLiteral("EQUIPNAME"))));
    return true;
}

SignalImportDialog *createBayImportDialog(StudioContext *context, const QString &bayId,
                                          const QString &unitId, QWidget *parent) {
    const StudioStore *store = context->store();
    QHash<QString, QString> unit;
    const char *columns[] = {"UNITNAME", "SITEID", "UNITMODELID", "NODEALIAID", "IEDNAME"};
    for (size_t i = 0; i < sizeof(columns) / sizeof(columns[0]); ++i) {
        unit.insert(QLatin1String(columns[i]),
                    cellOf(store, QStringLiteral("RTUNITINFO"), unitId, columns[i]).trimmed());
    }
    unit.insert(QStringLiteral("UNITID"), unitId);
    unit.insert(QStringLiteral("BAYID"), bayId);
    const auto imported = [store, unitId](const QString &table, const QString &pointNo) {
        for (int r = 0; r < store->rowCount(table); ++r) {
            if (!sameKey(store->cell(table, r, QStringLiteral("UNITID")), unitId)) {
                continue;
            }
            if (table == QLatin1String("RTCONTROL")) {
                if (sameKey(store->cell(table, r, QStringLiteral("CLOSEPOINTID")), pointNo) ||
                    sameKey(store->cell(table, r, QStringLiteral("TRIPPOINTID")), pointNo) ||
                    sameKey(store->cell(table, r, QStringLiteral("STOPPOINTID")), pointNo)) {
                    return true;
                }
            } else if (sameKey(store->cell(table, r, QStringLiteral("POINTID")), pointNo)) {
                return true;
            }
        }
        return false;
    };
    const auto names = [store, bayId](const QString &table) {
        QStringList taken;
        const QVector<ParamChoice> points = pointsInBay(store, table, bayId);
        for (int i = 0; i < points.size(); ++i) {
            taken.append(points.at(i).text.trimmed());
        }
        return taken;
    };
    QVector<ParamChoice> equips;
    const QString equipTable = QStringLiteral("CFGEQUIP");
    for (int r = 0; r < store->rowCount(equipTable); ++r) {
        const bool sameUnit =
            sameKey(store->cell(equipTable, r, QStringLiteral("LINKUNITID")), unitId);
        const bool sameBay =
            !noBay(bayId) && sameKey(store->cell(equipTable, r, QStringLiteral("BAYID")), bayId);
        if (sameUnit || sameBay) {
            equips.append(ParamChoice{store->primaryKeyOf(equipTable, r),
                                      store->cell(equipTable, r, QStringLiteral("EQUIPNAME"))});
        }
    }
    return new SignalImportDialog(context, unit, imported, names, equips, parent);
}

SignalImportDialog *createUnitImportDialog(StudioContext *context, const QString &unitId,
                                           QWidget *parent) {
    const QString bayId = normalizedBayOfUnit(context->store(), unitId);
    return createBayImportDialog(context, bayId, unitId, parent);
}

bool addUnitEquip(StudioContext *context, const QString &unitId, QWidget *parent) {
    if (context == nullptr || context->store() == nullptr || unitId.trimmed().isEmpty()) {
        return false;
    }
    StudioStore *store = context->store();
    if (store->findRow(QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"), unitId) < 0) {
        return false;
    }
    UnitPage *openUnit = dynamic_cast<UnitPage *>(
        context->findOpenPage(QStringLiteral("db.unit:") + unitId));
    if (openUnit != nullptr && openUnit->isModified()) {
        context->requestOpen(openUnit->pageKey());
        const QString bay = normalizedBayOfUnit(store, unitId);
        QVector<ParamChoice> units;
        units.append(ParamChoice{
            unitId, recordCaption(store, QStringLiteral("RTUNITINFO"), unitId,
                                  QStringLiteral("UNITNAME"))});
        const QVector<ParamChoice> bayUnits = unitsInBay(store, bay);
        for (int i = 0; i < bayUnits.size(); ++i) {
            if (!sameKey(bayUnits.at(i).value, unitId)) {
                units.append(bayUnits.at(i));
            }
        }
        EquipEdit initial;
        initial.values.insert(QStringLiteral("LINKUNITID"), unitId);
        EquipDialog dialog(store, units,
                           pointsForUnitOrBay(store, QStringLiteral("RTDIGITAL"), unitId, bay),
                           pointsForUnitOrBay(store, QStringLiteral("RTCONTROL"), unitId, bay),
                           initial, false, openUnit);
        if (dialog.exec() != QDialog::Accepted) {
            return false;
        }
        const QString id = openUnit->applyEquipEdit(QString(), dialog.result());
        openUnit->focusObject(QStringLiteral("CFGEQUIP:") + id);
        context->report(MessageLevel::Info, moduleName(),
                        StudioUi::tr("已在打开的装置页添加一次设备「%1」，保存后写库")
                            .arg(dialog.result().values.value(QStringLiteral("EQUIPNAME"))),
                        openUnit->pageKey(), QStringLiteral("CFGEQUIP:") + id);
        return true;
    }
    const QString bayId = normalizedBayOfUnit(store, unitId);
    QVector<ParamChoice> units;
    units.append(ParamChoice{
        unitId, recordCaption(store, QStringLiteral("RTUNITINFO"), unitId,
                              QStringLiteral("UNITNAME"))});
    if (!noBay(bayId)) {
        const QVector<ParamChoice> bayUnits = unitsInBay(store, bayId);
        for (int i = 0; i < bayUnits.size(); ++i) {
            if (!sameKey(bayUnits.at(i).value, unitId)) {
                units.append(bayUnits.at(i));
            }
        }
    }
    EquipEdit initial;
    initial.values.insert(QStringLiteral("LINKUNITID"), unitId);
    EquipDialog dialog(store, units,
                       pointsForUnitOrBay(store, QStringLiteral("RTDIGITAL"), unitId, bayId),
                       pointsForUnitOrBay(store, QStringLiteral("RTCONTROL"), unitId, bayId),
                       initial, false, parent);
    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    QString id;
    QString error;
    if (!insertBayEquip(store, bayId, dialog.result(), &id, &error)) {
        context->report(MessageLevel::Error, moduleName(), error);
        arp::ui::Notice::warning(parent, StudioUi::tr("添加一次设备"), error);
        return false;
    }
    context->report(MessageLevel::Info, moduleName(),
                    StudioUi::tr("已添加一次设备「%1」")
                        .arg(dialog.result().values.value(QStringLiteral("EQUIPNAME"))),
                    QStringLiteral("db.unit:") + unitId, QStringLiteral("CFGEQUIP:") + id);
    return true;
}

bool importUnitSignals(StudioContext *context, const QString &unitId, QWidget *parent) {
    if (context == nullptr || context->store() == nullptr || unitId.trimmed().isEmpty()) {
        return false;
    }
    StudioStore *store = context->store();
    if (store->findRow(QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"), unitId) < 0) {
        return false;
    }
    UnitPage *openUnit = dynamic_cast<UnitPage *>(
        context->findOpenPage(QStringLiteral("db.unit:") + unitId));
    if (openUnit != nullptr && openUnit->isModified()) {
        context->requestOpen(openUnit->pageKey());
        std::unique_ptr<SignalImportDialog> dialog(openUnit->createImportDialog(openUnit));
        if (dialog->exec() != QDialog::Accepted) {
            return false;
        }
        const int added = openUnit->importPoints(dialog->points());
        context->report(MessageLevel::Info, moduleName(),
                        StudioUi::tr("信号导入 %1 个点，保存后写库").arg(added),
                        openUnit->pageKey());
        return true;
    }
    const QString bayId = normalizedBayOfUnit(store, unitId);
    std::unique_ptr<SignalImportDialog> dialog(createUnitImportDialog(context, unitId, parent));
    if (dialog->exec() != QDialog::Accepted) {
        return false;
    }
    QString error;
    const int added = insertBaySignals(store, bayId, unitId, dialog->points(), &error);
    if (added < 0) {
        context->report(MessageLevel::Error, moduleName(), error);
        arp::ui::Notice::warning(parent, StudioUi::tr("五遥信号导入"), error);
        return false;
    }
    context->report(MessageLevel::Info, moduleName(), StudioUi::tr("信号导入 %1 个点").arg(added),
                    QStringLiteral("db.unit:") + unitId);
    return true;
}

int insertBaySignals(StudioStore *store, const QString &bayId, const QString &unitId,
                     const QVector<ImportedPoint> &points, QString *error) {
    store->beginBatch();
    bool ok = true;
    QHash<QString, QStringList> taken;
    for (int i = 0; ok && i < points.size(); ++i) {
        const QString table = points.at(i).table;
        const TableDef *def = findTable(table);
        RecordRow row = points.at(i).row;
        const QString id = store->suggestId(table, taken.value(table));
        taken[table].append(id);
        row[def->indexOf(def->primaryKey)] = id;
        row[def->indexOf(QStringLiteral("UNITID"))] = unitId;
        row[def->indexOf(QStringLiteral("BAYID"))] =
            noBay(bayId) ? blankOf(table, QStringLiteral("BAYID")) : bayId;
        ok = store->insertRow(table, row, error);
    }
    if (ok) {
        ok = store->syncUnit61850Assoc(unitId, error);
    }
    const QString alias =
        cellOf(store, QStringLiteral("RTUNITINFO"), unitId, "NODEALIAID").trimmed();
    if (ok && !alias.isEmpty() && alias != QLatin1String("0")) {
        ok = rebuildSeqInNode(store, alias, nullptr, error);
    }
    return finishBatch(store, ok, error) ? points.size() : -1;
}

bool importBaySignals(StudioContext *context, const QString &bayId, QWidget *parent) {
    StudioStore *store = context->store();
    const QVector<ParamChoice> units = unitsInBay(store, bayId);
    if (units.isEmpty()) {
        arp::ui::Notice::warning(parent, StudioUi::tr("五遥信号导入"),
                                 StudioUi::tr("间隔里还没有装置。先用「间隔信号单元选择…」把装置归"
                                              "进来，或在二次设备配置里新建装置。"));
        return false;
    }
    QString unitId = units.first().value;
    if (units.size() > 1) {
        QStringList names;
        for (int i = 0; i < units.size(); ++i) {
            names << units.at(i).text;
        }
        bool ok = false;
        const QString picked =
            QInputDialog::getItem(parent, StudioUi::tr("五遥信号导入"),
                                  StudioUi::tr("从哪台装置导入："), names, 0, false, &ok);
        if (!ok) {
            return false;
        }
        unitId = units.at(names.indexOf(picked)).value;
    }
    std::unique_ptr<SignalImportDialog> dialog(
        createBayImportDialog(context, bayId, unitId, parent));
    if (dialog->exec() != QDialog::Accepted) {
        return false;
    }
    QString error;
    const int added = insertBaySignals(store, bayId, unitId, dialog->points(), &error);
    if (added < 0) {
        context->report(MessageLevel::Error, moduleName(), error);
        arp::ui::Notice::warning(parent, StudioUi::tr("五遥信号导入"), error);
        return false;
    }
    context->report(MessageLevel::Info, moduleName(), StudioUi::tr("信号导入 %1 个点").arg(added),
                    QStringLiteral("db.unit:") + unitId);
    return true;
}

bool setBayUnits(StudioStore *store, const QString &bayId, const QStringList &unitIds,
                 QString *error) {
    const QString siteId = cellOf(store, QStringLiteral("CFGBAY"), bayId, "SITEID");
    const QString table = QStringLiteral("RTUNITINFO");
    QStringList moveIn;
    QStringList moveOut;
    for (int r = 0; r < store->rowCount(table); ++r) {
        if (!sameKey(store->cell(table, r, QStringLiteral("SITEID")), siteId)) {
            continue;
        }
        const QString id = store->cell(table, r, QStringLiteral("UNITID"));
        bool wanted = false;
        for (int i = 0; i < unitIds.size() && !wanted; ++i) {
            wanted = sameKey(unitIds.at(i), id);
        }
        const bool now = sameKey(store->cell(table, r, QStringLiteral("BAYID")), bayId);
        if (wanted && !now) {
            moveIn << id;
        } else if (!wanted && now) {
            moveOut << id;
        }
    }
    store->beginBatch();
    bool ok = true;
    for (int i = 0; ok && i < moveIn.size(); ++i) {
        ok = moveUnit(store, moveIn.at(i), bayId, error);
    }
    for (int i = 0; ok && i < moveOut.size(); ++i) {
        ok = moveUnit(store, moveOut.at(i), QString(), error);
    }
    return finishBatch(store, ok, error);
}

bool copyBay(StudioStore *store, const QString &bayId, const QString &siteId, QString *newId,
             QString *error) {
    const QString table = QStringLiteral("CFGBAY");
    const TableDef *def = findTable(table);
    const int from = store->findRow(table, def->primaryKey, bayId);
    if (from < 0) {
        if (error != nullptr) {
            *error = StudioUi::tr("要复制的间隔已经不在了");
        }
        return false;
    }
    QStringList names;
    for (int r = 0; r < store->rowCount(table); ++r) {
        if (sameKey(store->cell(table, r, QStringLiteral("SITEID")), siteId)) {
            names << store->cell(table, r, QStringLiteral("BAYNAME")).trimmed();
        }
    }
    const QString base =
        StudioUi::tr("%1 副本").arg(store->cell(table, from, QStringLiteral("BAYNAME")).trimmed());
    QString name = base;
    for (int n = 2; names.contains(name); ++n) {
        name = base + QString::number(n);
    }
    RecordRow row = store->row(table, from);
    const QString id = store->suggestId(table);
    row[def->indexOf(def->primaryKey)] = id;
    row[def->indexOf(QStringLiteral("BAYNAME"))] = name;
    row[def->indexOf(QStringLiteral("SITEID"))] = siteId;
    row[def->indexOf(QStringLiteral("BAYWFLOCKYXID"))] = QStringLiteral("-1");
    if (!store->insertRow(table, row, error)) {
        return false;
    }
    if (newId != nullptr) {
        *newId = id;
    }
    return true;
}

bool moveBayToSite(StudioStore *store, const QString &bayId, const QString &siteId,
                   QString *error) {
    const QString table = QStringLiteral("CFGBAY");
    const int row = store->findRow(table, QStringLiteral("BAYID"), bayId);
    if (row < 0 || sameKey(store->cell(table, row, QStringLiteral("SITEID")), siteId)) {
        return row >= 0;
    }
    QStringList owners;
    owners << QStringLiteral("RTUNITINFO") << QStringLiteral("CFGEQUIP");
    for (size_t t = 0; t < sizeof(kPointTables) / sizeof(kPointTables[0]); ++t) {
        owners << QLatin1String(kPointTables[t]);
    }
    for (int t = 0; t < owners.size(); ++t) {
        for (int r = 0; r < store->rowCount(owners.at(t)); ++r) {
            if (sameKey(store->cell(owners.at(t), r, QStringLiteral("BAYID")), bayId)) {
                if (error != nullptr) {
                    *error = StudioUi::tr(
                        "间隔下还挂着装置、点或一次设备，不能移到别的厂站。先把它们移走或删掉。");
                }
                return false;
            }
        }
    }
    QHash<QString, QString> values;
    values.insert(QStringLiteral("SITEID"), siteId);
    return store->updateCells(table, row, values, error);
}

int replaceBayNames(StudioStore *store, const QString &siteId, const QString &needle,
                    const QString &replacement, QString *error) {
    const QString table = QStringLiteral("CFGBAY");
    if (needle.isEmpty()) {
        return 0;
    }
    store->beginBatch();
    bool ok = true;
    int changed = 0;
    for (int r = 0; ok && r < store->rowCount(table); ++r) {
        const QString name = store->cell(table, r, QStringLiteral("BAYNAME"));
        if (!sameKey(store->cell(table, r, QStringLiteral("SITEID")), siteId) ||
            !name.contains(needle)) {
            continue;
        }
        QString next = name;
        QHash<QString, QString> values;
        values.insert(QStringLiteral("BAYNAME"), next.replace(needle, replacement));
        ok = store->updateCells(table, r, values, error);
        ++changed;
    }
    return finishBatch(store, ok, error) ? changed : -1;
}

/* 本站装置逐行一个勾选框，后面写现在所属的间隔；勾上的是这个间隔的装置。 */
bool chooseBayUnits(StudioContext *context, const QString &bayId, QWidget *parent) {
    StudioStore *store = context->store();
    const QString siteId = cellOf(store, QStringLiteral("CFGBAY"), bayId, "SITEID");
    const QString bayName =
        recordCaption(store, QStringLiteral("CFGBAY"), bayId, QStringLiteral("BAYNAME"));
    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("bayUnitsDialog"));
    dialog.setWindowTitle(StudioUi::tr("间隔信号单元选择"));
    QListWidget *list = new QListWidget(&dialog);
    list->setObjectName(QStringLiteral("bayUnits.list"));
    const QString table = QStringLiteral("RTUNITINFO");
    for (int r = 0; r < store->rowCount(table); ++r) {
        if (!sameKey(store->cell(table, r, QStringLiteral("SITEID")), siteId)) {
            continue;
        }
        const QString id = store->cell(table, r, QStringLiteral("UNITID"));
        const QString bay = store->cell(table, r, QStringLiteral("BAYID")).trimmed();
        const QString where =
            bay.isEmpty() || bay == QLatin1String("0")
                ? StudioUi::tr("不属于间隔")
                : recordCaption(store, QStringLiteral("CFGBAY"), bay, QStringLiteral("BAYNAME"));
        QListWidgetItem *item = new QListWidgetItem(
            StudioUi::tr("%1（%2）")
                .arg(recordCaption(store, table, id, QStringLiteral("UNITNAME")), where),
            list);
        item->setData(Qt::UserRole, id);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable);
        item->setCheckState(sameKey(bay, bayId) ? Qt::Checked : Qt::Unchecked);
    }
    QDialogButtonBox *buttons = new QDialogButtonBox(&dialog);
    buttons->addButton(StudioUi::tr("确定"), QDialogButtonBox::AcceptRole);
    buttons->addButton(StudioUi::tr("取消"), QDialogButtonBox::RejectRole);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QVBoxLayout *root = new QVBoxLayout(&dialog);
    root->setSpacing(arp::ui::Metrics::gap());
    QLabel *hint = new QLabel(
        StudioUi::tr("勾上的装置归入间隔「%1」，名下的点和一次设备一起移过来；"
                     "取消勾选的移出间隔。")
            .arg(bayName),
        &dialog);
    hint->setWordWrap(true);
    root->addWidget(hint);
    root->addWidget(list, 1);
    root->addWidget(buttons);
    const QFontMetrics metrics(dialog.font());
    QSize size(metrics.averageCharWidth() * 52, metrics.height() * 20);
    const QScreen *screen =
        (parent != nullptr && parent->window() != nullptr &&
         parent->window()->windowHandle() != nullptr)
            ? parent->window()->windowHandle()->screen()
            : QGuiApplication::primaryScreen();
    if (screen != nullptr) {
        size = size.boundedTo(screen->availableGeometry().size() * 9 / 10);
    }
    const QWidget *host = parent != nullptr ? parent->window() : nullptr;
    if (host != nullptr && host->isVisible() && host->width() > 0 && host->height() > 0) {
        size = size.boundedTo(host->size() * 9 / 10);
    }
    dialog.resize(size);
    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    QStringList checked;
    for (int i = 0; i < list->count(); ++i) {
        if (list->item(i)->checkState() == Qt::Checked) {
            checked << list->item(i)->data(Qt::UserRole).toString();
        }
    }
    QString error;
    if (!setBayUnits(store, bayId, checked, &error)) {
        context->report(MessageLevel::Error, moduleName(), error);
        arp::ui::Notice::warning(parent, StudioUi::tr("间隔信号单元选择"), error);
        return false;
    }
    return true;
}

}  // namespace studio
}  // namespace arp
