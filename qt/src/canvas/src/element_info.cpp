#include "arp/canvas/element_info.h"

#include "arp/canvas/analog_text.h"
#include "arp/canvas/canvas_i18n.h"
#include "arp/canvas/canvas_scene_data.h"
#include "arp/canvas/scene_association.h"
#include "arp/canvas/sld_binding.h"
#include "arp/canvas/sld_refresher.h"
#include "arp/canvas/unit_text.h"
#include "arp/realtime/live_data_source.h"

namespace arp {
namespace canvas {

namespace {

/* 信号描述：运行目录里库的描述优先，其次是画面里绑点时记下的名称，都没有才给表和信号号。 */
QString signalName(const RuntimeCatalog &catalog, PointTableKind kind, qint64 id,
                   const QString &fallback) {
    QString name;
    switch (kind) {
        case PointTableKind::RtDigital:
            name = catalog.digitalNames.value(id);
            break;
        case PointTableKind::RtAnalog:
            name = catalog.analogNames.value(id);
            break;
        case PointTableKind::RtControl:
            name = catalog.controlNames.value(id);
            break;
        case PointTableKind::RtPower:
            name = catalog.powerNames.value(id);
            break;
        case PointTableKind::ArpSet:
            name = catalog.setNames.value(id);
            break;
        default:
            break;
    }
    if (name.isEmpty()) {
        name = fallback;
    }
    return name.isEmpty() ? canvasTr("%1 %2").arg(pointTableTitle(kind)).arg(id) : name;
}

/* 画面里给这个点记下的名称（主关联或隐藏关联），用作后备。 */
QString boundName(const CanvasSceneData &scene, const CanvasElement &element, qint64 id) {
    const PointBinding *binding = scene.bindingForElement(element.id);
    if (binding != nullptr && binding->signalId == id) {
        return binding->signalName;
    }
    if (element.hideLink.signalId == id) {
        return element.hideLink.signalName;
    }
    return QString();
}

int manualOfStatus(qint64 status) {
    if (status & arp::realtime::kLiveQualityBlocked) {
        return 2;
    }
    return (status & arp::realtime::kLiveQualitySubstituted) ? 1 : 0;
}

/* 一行遥信：值是 0、1 这样的整数，品质按断面的品质判。 */
ElementSignalInfo digitalLine(const QString &role, qint64 id, const QString &name,
                              const SldRefresher *refresher) {
    ElementSignalInfo line;
    line.role = role;
    line.name = name;
    if (refresher == nullptr) {
        return line;
    }
    arp::realtime::LivePoint point;
    const bool present = refresher->lastDigital(id, &point);
    line.credibility = credibilityOf(refresher->connected(), present, point.status);
    line.hasReading = present;
    line.manual = manualOfStatus(point.status);
    if (present) {
        line.value = QString::number(qRound64(point.value));
        line.time = QDateTime::fromMSecsSinceEpoch(point.timeTag);
    }
    return line;
}

ElementSignalInfo analogLine(const QString &role, qint64 id, const QString &name,
                             const QString &unit, int decimals, const SldRefresher *refresher) {
    ElementSignalInfo line;
    line.role = role;
    line.name = name;
    if (refresher == nullptr) {
        return line;
    }
    arp::realtime::LivePoint point;
    const bool present = refresher->lastAnalog(id, &point);
    line.credibility = credibilityOf(refresher->connected(), present, point.status);
    line.hasReading = present;
    line.manual = manualOfStatus(point.status);
    if (present) {
        line.value = QString::number(point.value, 'f', decimals);
        if (!unit.isEmpty()) {
            line.value += QStringLiteral(" ") + unit;
        }
        line.time = QDateTime::fromMSecsSinceEpoch(point.timeTag);
    }
    return line;
}

/* 设备所在的厂站、间隔：关联了设备时取设备的间隔，否则取第一个关联点的厂站、间隔。 */
void placeOf(const RuntimeCatalog &catalog, const CanvasElement &element,
             const ElementBinding &binding, ElementInfo *info) {
    qint64 bayId = 0;
    qint64 siteId = 0;
    if (element.equipId > 0 && catalog.equips.contains(element.equipId)) {
        const EquipPlace equip = catalog.equips.value(element.equipId);
        if (!equip.name.isEmpty()) {
            info->name = equip.name;
        }
        bayId = equip.bayId;
    }
    SignalPlace place;
    if (binding.closedPointId > 0 && catalog.digitalPlaces.contains(binding.closedPointId)) {
        place = catalog.digitalPlaces.value(binding.closedPointId);
    } else if (binding.analogPointId > 0 && catalog.analogPlaces.contains(binding.analogPointId)) {
        place = catalog.analogPlaces.value(binding.analogPointId);
    }
    if (bayId == 0) {
        bayId = place.bayId;
    }
    siteId = catalog.siteByBay.value(bayId, place.siteId);
    info->bay = catalog.bayNames.value(bayId);
    info->site = catalog.siteNames.value(siteId);
}

QString positionText(SwitchPosition position) {
    switch (position) {
        case SwitchPosition::Closed:
            return canvasTr("合");
        case SwitchPosition::Open:
            return canvasTr("分");
        case SwitchPosition::Indeterminate:
            return canvasTr("不定");
        case SwitchPosition::Unknown:
            break;
    }
    return QString();
}

}  // namespace

QString credibilityText(Credibility credibility) {
    switch (credibility) {
        case Credibility::Normal:
            return canvasTr("正常");
        case Credibility::Invalid:
            return canvasTr("无效");
        case Credibility::Stale:
            return canvasTr("过期");
        case Credibility::Disconnected:
            return canvasTr("中断");
    }
    return QString();
}

QString qualityText(const ElementSignalInfo &line) {
    if (line.manual == 1) {
        return canvasTr("置数");
    }
    if (line.manual == 2) {
        return canvasTr("封锁");
    }
    return credibilityText(line.credibility);
}

ElementInfo describeElement(const CanvasSceneData &scene, const RuntimeCatalog &catalog,
                            const SldRefresher *refresher, const QString &elementId) {
    ElementInfo info;
    info.elementId = elementId;
    const CanvasElement *element = scene.findElement(elementId);
    if (element == nullptr) {
        return info;
    }
    info.name = element->label;
    info.equipId = element->equipId;
    if (info.equipId <= 0) {
        const PointBinding *point = scene.bindingForElement(elementId);
        info.equipId = point != nullptr ? point->equipId : 0;
    }
    ElementBinding binding;
    if (refresher == nullptr || !refresher->bindingOf(elementId, &binding)) {
        const QList<ElementBinding> all = compileBindings(scene, catalog);
        for (int i = 0; i < all.size(); ++i) {
            if (all.at(i).elementId == elementId) {
                binding = all.at(i);
            }
        }
    }
    placeOf(catalog, *element, binding, &info);

    if (binding.kind == RuntimeKind::Switch || binding.kind == RuntimeKind::Indicator) {
        const qint64 closed = binding.closedPointId;
        const QString closedName = signalName(catalog, PointTableKind::RtDigital, closed,
                                              boundName(scene, *element, closed));
        QString role = canvasTr("数据关联");
        if (binding.kind == RuntimeKind::Switch) {
            role = binding.doublePoint ? canvasTr("合位") : canvasTr("位置");
        }
        info.lines << digitalLine(role, closed, closedName, refresher);
        info.digitalIds << closed;
        if (binding.doublePoint && binding.openPointId > 0) {
            const qint64 open = binding.openPointId;
            info.lines << digitalLine(canvasTr("分位"), open,
                                      signalName(catalog, PointTableKind::RtDigital, open,
                                                 boundName(scene, *element, open)),
                                      refresher);
            info.digitalIds << open;
        }
        const qint64 control = catalog.linkedControlByYx.value(closed, 0);
        if (control > 0) {
            ElementSignalInfo line;
            line.role = canvasTr("遥控");
            line.name = signalName(catalog, PointTableKind::RtControl, control, QString());
            info.lines << line;
        }
        if (binding.kind == RuntimeKind::Switch && refresher != nullptr) {
            info.position = positionText(refresher->stateOf(elementId).position);
        }
    } else if (binding.kind == RuntimeKind::Telemetry) {
        const qint64 id = binding.analogPointId;
        const int decimals = analogFormatDecimals(binding.textFormat.format);
        info.lines << analogLine(
            canvasTr("数据关联"), id,
            signalName(catalog, PointTableKind::RtAnalog, id, boundName(scene, *element, id)),
            catalog.analogUnits.value(id), decimals, refresher);
        info.analogIds << id;
    } else if (binding.kind == RuntimeKind::Gauge) {
        /* 新能源动态元件：主测点、辅助测点各一行，角色写它们的叫法（SOC、出力、风速……）。 */
        const qint64 ids[2] = {binding.analogPointId, binding.auxPointId};
        const QString roles[2] = {gaugeMainTitle(element->graId), gaugeAuxTitle(element->graId)};
        const int decimals = analogFormatDecimals(binding.textFormat.format);
        for (int n = 0; n < 2; ++n) {
            if (ids[n] <= 0) {
                continue;
            }
            const QString fallback = n == 0 ? boundName(scene, *element, ids[n]) : QString();
            info.lines << analogLine(
                roles[n], ids[n], signalName(catalog, PointTableKind::RtAnalog, ids[n], fallback),
                catalog.analogUnits.value(ids[n]), decimals, refresher);
            info.analogIds << ids[n];
        }
    } else if (binding.kind == RuntimeKind::DualNet) {
        /* 双网元件：A网、B网各一行。 */
        const qint64 ids[2] = {binding.closedPointId, binding.openPointId};
        const QString roles[2] = {canvasTr("A网"), canvasTr("B网")};
        for (int n = 0; n < 2; ++n) {
            if (ids[n] <= 0) {
                continue;
            }
            info.lines << digitalLine(
                roles[n], ids[n], signalName(catalog, PointTableKind::RtDigital, ids[n], QString()),
                refresher);
            info.digitalIds << ids[n];
        }
    } else if (binding.kind == RuntimeKind::Table) {
        /* 信号表格（用户 2026-11-23）：每个关联行一行，角色写「第 n 行」。 */
        const TableStyle table = tableStyleOf(*element);
        const int decimals = analogFormatDecimals(binding.textFormat.format);
        for (int r = 0; r < binding.tablePointIds.size() && r < table.rows.size(); ++r) {
            const qint64 id = binding.tablePointIds.at(r);
            if (id <= 0) {
                continue;
            }
            const QString role = canvasTr("第 %1 行").arg(r + 1);
            const QString fallback = table.rows.at(r).name;
            if (binding.tableDigital) {
                info.lines << digitalLine(
                    role, id, signalName(catalog, PointTableKind::RtDigital, id, fallback),
                    refresher);
                info.digitalIds << id;
            } else {
                const QString rowUnit = table.rows.at(r).unit.trimmed();
                const QString unit =
                    rowUnit.isEmpty() ? catalog.analogUnits.value(id) : displayUnitText(rowUnit);
                const QString name =
                    signalName(catalog, PointTableKind::RtAnalog, id, fallback);
                info.lines << analogLine(role, id, name, unit, decimals, refresher);
                info.analogIds << id;
            }
        }
    } else if (binding.kind == RuntimeKind::Chart) {
        /* 曲线元件：每条关联了遥测的曲线一行，角色写曲线名。 */
        const ChartStyle style = chartStyleOf(*element);
        for (int c = 0; c < binding.chartPointIds.size() && c < style.curves.size(); ++c) {
            const qint64 id = binding.chartPointIds.at(c);
            if (id <= 0) {
                continue;
            }
            const QString fallback =
                c == 0 ? boundName(scene, *element, id) : style.curves.at(c).signalName;
            info.lines << analogLine(style.curves.at(c).name, id,
                                     signalName(catalog, PointTableKind::RtAnalog, id, fallback),
                                     catalog.analogUnits.value(id), 2, refresher);
            info.analogIds << id;
        }
    } else {
        /* 遥控、遥调、遥脉这类图元：只有描述，刷新器不读它们的值。 */
        const PointBinding *point = scene.bindingForElement(elementId);
        if (point != nullptr && point->signalId > 0) {
            ElementSignalInfo line;
            line.role = point->tableKind == PointTableKind::RtControl
                            ? canvasTr("遥控")
                            : (point->tableKind == PointTableKind::ArpSet ? canvasTr("遥设")
                                                                          : canvasTr("数据关联"));
            line.name = signalName(catalog, point->tableKind, point->signalId, point->signalName);
            info.lines << line;
        }
    }
    if (binding.hidePointId > 0) {
        const qint64 hide = binding.hidePointId;
        info.lines << digitalLine(
            canvasTr("隐藏关联"), hide,
            signalName(catalog, PointTableKind::RtDigital, hide, element->hideLink.signalName),
            refresher);
        info.digitalIds << hide;
    }

    /* 挂牌：画面上与图元重合的挂牌标志，或运行中的挂牌遥信。 */
    for (int i = 0; i < catalog.tagMarks.size(); ++i) {
        const TagMark &mark = catalog.tagMarks.at(i);
        if (qAbs(mark.x - element->x) <= 0.5 && qAbs(mark.y - element->y) <= 0.5) {
            info.tagged = true;
            info.tagText = mark.text;
        }
    }
    if (refresher != nullptr && refresher->stateOf(elementId).tagged) {
        info.tagged = true;
    }
    return info;
}

}  // namespace canvas
}  // namespace arp
