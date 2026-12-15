#include "arp/canvas/sld_binding.h"

#include "arp/canvas/sld_decision.h"
#include "arp/symbols/symbol_kind_info.h"
#include "arp/symbols/symbol_renderer.h"

namespace arp {
namespace canvas {

namespace {

/* 图形种类编号：断路器 1、隔离开关 2、接地刀闸 3。手车也是断路器。 */
const int kBreakerGraId = 1;
const int kIsolatorGraId = 2;
const int kEarthingGraId = 3;

bool isSwitchGraId(qint64 graId)
{
    // 横向图元按竖向的那种认；手车开关、负荷开关与遥控按钮按关联开关状态显示合/分。
    const qint64 base = symbols::SymbolKindTable::baseKind(graId);
    return base == kBreakerGraId || base == kIsolatorGraId || base == kEarthingGraId ||
           base == symbols::SymbolKindHandcart || base == symbols::SymbolKindLoadSwitch ||
           graId == symbols::SymbolKindRemoteControl;
}

qint64 linkedDigitalForControl(const RuntimeCatalog &catalog, qint64 ctrlId)
{
    if (ctrlId <= 0) {
        return 0;
    }
    if (catalog.linkedDigitalByCtrl.contains(ctrlId)) {
        return catalog.linkedDigitalByCtrl.value(ctrlId);
    }
    for (QHash<qint64, qint64>::const_iterator it = catalog.linkedControlByYx.constBegin();
         it != catalog.linkedControlByYx.constEnd(); ++it) {
        if (it.value() == ctrlId) {
            return it.key();
        }
    }
    return 0;
}

QList<DecisionStateEffect> defaultStates()
{
    QList<DecisionStateEffect> states;
    for (int i = 0; i < 4; ++i) {
        states.append(DecisionStateEffect());
    }
    states[2].blink = true;
    return states;
}

} // namespace

DigitalPointInfo::DigitalPointInfo()
    : pointType(0),
      closedPointId(0),
      openPointId(0)
{
}

AnalogLimits::AnalogLimits()
    : hasTop(false), top(0.0), hasBottom(false), bottom(0.0), flash(false) {}

TagMark::TagMark()
    : x(0.0),
      y(0.0),
      signType(0)
{
}

ElementBinding::ElementBinding()
    : kind(RuntimeKind::Unbound),
      doublePoint(false),
      closedPointId(0),
      openPointId(0),
      analogPointId(0),
      tagPointId(0),
      staticTagged(false),
      hidePointId(0),
      chartWindowMs(0),
      chartXMax(0.0),
      auxPointId(0),
      tableDigital(false) {}

namespace {

/* 曲线元件：各条曲线的遥测点；只有实时曲线（曲线类型 0）在画面上取样，留横轴那么长的样。 */
void compileChart(const Element &element, qint64 analogId, ElementBinding *binding) {
    binding->kind = RuntimeKind::Chart;
    const ChartStyle style = chartStyleOf(element);
    for (int c = 0; c < style.curves.size(); ++c) {
        qint64 id = style.curves.at(c).signalId;
        if (id <= 0 && c == 0) {
            id = analogId > 0 ? analogId : element.chart.analogSignalId;
        }
        binding->chartPointIds.append(id > 0 ? id : 0);
    }
    if (style.curveType == 0 && style.xMax > style.xMin) {
        binding->chartWindowMs = static_cast<qint64>((style.xMax - style.xMin) * 60000.0);
        binding->chartXMax = style.xMax;
    }
}

/* 信号表格：各行关联的点按行的次序排，遥信表格读遥信、遥测表格读遥测。 */
void compileTable(const Element &element, ElementBinding *binding) {
    binding->kind = RuntimeKind::Table;
    const TableStyle style = tableStyleOf(element);
    binding->tableDigital = style.type == SignalTableType::Digital;
    for (int r = 0; r < style.rows.size(); ++r) {
        binding->tablePointIds.append(qMax<qint64>(0, style.rows.at(r).signalId));
    }
}

}  // namespace

QList<ElementBinding> compileBindings(const SceneData &scene, const RuntimeCatalog &catalog)
{
    QList<ElementBinding> bindings;
    const QList<Element> &elements = scene.elements();
    for (int i = 0; i < elements.size(); ++i) {
        const Element &element = elements.at(i);
        ElementBinding binding;
        binding.elementId = element.id;

        /* 点来源：优先画面里的测点绑定（PointBinding），没有则用图元的决策配置。 */
        qint64 digitalId = 0;
        qint64 analogId = 0;
        const PointBinding *point = scene.bindingForElement(element.id);
        if (point != nullptr && point->tableKind == PointTableKind::RtDigital) {
            digitalId = point->signalId;
        }
        if (point != nullptr && point->tableKind == PointTableKind::RtAnalog) {
            analogId = point->signalId;
        }
        // 遥控按钮按关联遥信（RTDIGITAL.LINKCTRLID）实时显示开关实际合分状态；
        // 遥调按钮按关联遥测（RTANALOG.LINKCTRLID）实时显示当前档位/设定回读值。
        if (point != nullptr && point->tableKind == PointTableKind::RtControl &&
            point->signalId > 0) {
            if (element.graId == symbols::SymbolKindRemoteControl && digitalId == 0) {
                digitalId = linkedDigitalForControl(catalog, point->signalId);
            } else if (element.graId == symbols::SymbolKindSetpoint && analogId == 0) {
                analogId = catalog.linkedAnalogByCtrl.value(point->signalId, 0);
            }
        }
        if (digitalId == 0 && element.decision.signalKind == PointTableKind::RtDigital) {
            digitalId = element.decision.signalId;
        }
        if (analogId == 0 && element.decision.signalKind == PointTableKind::RtAnalog) {
            analogId = element.decision.signalId;
        }

        if (chartKindOf(element) != ChartElementKind::None) {
            compileChart(element, analogId, &binding);
        } else if (isSignalTable(element.graId)) {
            compileTable(element, &binding);
        } else if (arp::symbols::SymbolRenderer::isGauge(
                       static_cast<arp::symbols::SymbolKind>(element.graId))) {
            binding.kind = RuntimeKind::Gauge;
            binding.analogPointId = analogId;
            binding.auxPointId = element.auxYcId;
            binding.unit = catalog.analogUnits.value(analogId);
            binding.auxUnit = catalog.analogUnits.value(element.auxYcId);
            // 表盘、棒图、潮流方向越限时换告警红：限值同遥测显示，取主测点的（运行目录装入）。
            if (catalog.analog.contains(analogId)) {
                binding.limits = catalog.analog.value(analogId);
            }
        } else if (arp::symbols::SymbolRenderer::isDualNet(
                       static_cast<arp::symbols::SymbolKind>(element.graId))) {
            binding.kind = RuntimeKind::DualNet;
            binding.closedPointId = element.netAYxId;
            binding.openPointId = element.netBYxId;
        } else if (analogId > 0) {
            binding.kind = RuntimeKind::Telemetry;
            binding.analogPointId = analogId;
            if (catalog.analog.contains(analogId)) {
                const AnalogLimits limits = catalog.analog.value(analogId);
                binding.limits = limits;
            }
        } else if (digitalId > 0) {
            binding.kind = isSwitchGraId(element.graId) ? RuntimeKind::Switch
                                                       : RuntimeKind::Indicator;
            binding.closedPointId = digitalId;
            if (catalog.digital.contains(digitalId)) {
                const DigitalPointInfo info = catalog.digital.value(digitalId);
                if (info.pointType == kDoublePointType) {
                    binding.doublePoint = true;
                    binding.closedPointId = info.closedPointId;
                    binding.openPointId = info.openPointId;
                }
            }
        }
        if (catalog.tagPointByElement.contains(element.id)) {
            binding.tagPointId = catalog.tagPointByElement.value(element.id);
        }
        for (int m = 0; m < catalog.tagMarks.size(); ++m) {
            const TagMark &mark = catalog.tagMarks.at(m);
            if (qAbs(mark.x - element.x) <= 0.5 && qAbs(mark.y - element.y) <= 0.5) {
                binding.staticTagged = true;
            }
        }
        /* 策略：优先按 (GRPID, POLID) 精确匹配库里的 SYMBOLGRPPOLICYINFO.REMARK，防止不同符号组同 POLID
         * 跨组覆盖；无组号或未命中时再退回按 POLID 或画面内嵌副本。 */
        const quint64 grpPolKey =
            RuntimeCatalog::policyKey(element.decision.GRPID, element.decision.POLID);
        if (element.decision.GRPID > 0 && catalog.remarkByGroupPolicy.contains(grpPolKey)) {
            binding.states = DecisionPolicyCodec::decodeRemarkV2(
                catalog.remarkByGroupPolicy.value(grpPolKey));
        } else if (element.decision.GRPID <= 0 &&
                   catalog.remarkByPolicy.contains(element.decision.POLID)) {
            binding.states = DecisionPolicyCodec::decodeRemarkV2(
                catalog.remarkByPolicy.value(element.decision.POLID));
        } else if (!element.decision.remark.isEmpty()) {
            binding.states = DecisionPolicyCodec::decodeRemarkV2(element.decision.remark);
        } else if (catalog.remarkByPolicy.contains(element.decision.POLID)) {
            binding.states = DecisionPolicyCodec::decodeRemarkV2(
                catalog.remarkByPolicy.value(element.decision.POLID));
        } else {
            binding.states = defaultStates();
        }
        binding.textFormat = analogTextFormatOf(element.style);
        if (element.hideLink.signalId > 0 &&
            element.hideLink.tableKind == PointTableKind::RtDigital) {
            binding.hidePointId = element.hideLink.signalId;
        }
        bindings.append(binding);
    }
    return bindings;
}

} // namespace canvas
} // namespace arp
