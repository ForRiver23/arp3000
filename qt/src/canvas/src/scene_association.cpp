#include "arp/canvas/scene_association.h"

#include "arp/canvas/canvas_i18n.h"
#include "arp/canvas/signal_point_records.h"
#include "arp/symbols/symbol_kind.h"
#include "arp/symbols/symbol_kind_info.h"
#include "arp/symbols/symbol_renderer.h"

#include <QMap>
#include <QStringList>

namespace arp {
namespace canvas {

namespace {

bool isSwitchKind(qint64 graId)
{
    // 横向图元按竖向的那种认；手车开关、负荷开关同样属于开关类。
    const arp::symbols::SymbolKind base = arp::symbols::SymbolKindTable::baseKind(graId);
    return base == arp::symbols::SymbolKindBreaker ||
           base == arp::symbols::SymbolKindDisconnector ||
           base == arp::symbols::SymbolKindEarthingSwitch ||
           base == arp::symbols::SymbolKindHandcart || base == arp::symbols::SymbolKindLoadSwitch;
}

/* 运行状态类点（节点、装置、系统参数）不带装置号。 */
bool isStatusKind(PointTableKind kind)
{
    return kind == PointTableKind::NodeStatus || kind == PointTableKind::UnitStatus
           || kind == PointTableKind::SysInfo;
}

int findElementIndex(const CanvasSceneData &data, const QString &id)
{
    for (int i = 0; i < data.elements().size(); ++i) {
        if (data.elements().at(i).id == id) {
            return i;
        }
    }
    return -1;
}

bool sameBinding(const PointBinding &a, const PointBinding &b)
{
    return a.elementId == b.elementId && a.tableKind == b.tableKind && a.signalId == b.signalId
           && a.signalName == b.signalName && a.pointId == b.pointId && a.equipId == b.equipId
           && a.unitId == b.unitId && a.unitModelId == b.unitModelId;
}

bool sameDecision(const ElementDecisionConfig &a, const ElementDecisionConfig &b)
{
    return a.signalKind == b.signalKind && a.signalId == b.signalId && a.GRPID == b.GRPID
           && a.policyRowId == b.policyRowId && a.POLID == b.POLID && a.symbolFileId == b.symbolFileId;
}

AssociationIssue makeIssue(AssociationProblem problem, const QString &elementId, const QString &detail)
{
    AssociationIssue issue;
    issue.problem = problem;
    issue.elementId = elementId;
    issue.detail = detail;
    return issue;
}

} // namespace

void PointIndex::addPoint(PointTableKind kind, qint64 signalId, qint64 bayId)
{
    m_bays[static_cast<int>(kind)].insert(signalId, bayId);
}

bool PointIndex::contains(PointTableKind kind, qint64 signalId) const
{
    return m_bays.value(static_cast<int>(kind)).contains(signalId);
}

bool PointIndex::bayOf(PointTableKind kind, qint64 signalId, qint64 *bayId) const
{
    const QHash<qint64, qint64> table = m_bays.value(static_cast<int>(kind));
    if (!table.contains(signalId)) {
        return false;
    }
    if (bayId != 0) {
        *bayId = table.value(signalId);
    }
    return true;
}

bool isPassiveEquipment(qint64 graId) {
    switch (graId) {
        case arp::symbols::SymbolKindTransformer2:
        case arp::symbols::SymbolKindTransformer3:
        case arp::symbols::SymbolKindStationTransformer:
        case arp::symbols::SymbolKindGroundingTransformer:
        case arp::symbols::SymbolKindOltcTransformer:
        case arp::symbols::SymbolKindSplitTransformer:
        case arp::symbols::SymbolKindAutoTransformer:
        case arp::symbols::SymbolKindFuse:
        case arp::symbols::SymbolKindWaveTrap:
        case arp::symbols::SymbolKindGroundingResistor:
        case arp::symbols::SymbolKindLoad:
        case arp::symbols::SymbolKindBusbar:
        case arp::symbols::SymbolKindCurrentTransformer:
        case arp::symbols::SymbolKindVoltageTransformer:
        case arp::symbols::SymbolKindArrester:
        case arp::symbols::SymbolKindCapacitor:
        case arp::symbols::SymbolKindReactor:
        case arp::symbols::SymbolKindFeeder:
        case arp::symbols::SymbolKindGroundWire:
            return true;
        default:
            break;
    }
    return false;
}

QString gaugeMainTitle(qint64 graId) {
    switch (graId) {
        case arp::symbols::SymbolKindStorageSoc:
            return canvasTr("SOC");
        case arp::symbols::SymbolKindPvOutput:
        case arp::symbols::SymbolKindWindOutput:
            return canvasTr("出力");
        case arp::symbols::SymbolKindWindDirection:
            return canvasTr("风向");
        case arp::symbols::SymbolKindIrradiance:
            return canvasTr("辐照度");
        case arp::symbols::SymbolKindPowerFlow:
            return canvasTr("潮流");
        case arp::symbols::SymbolKindDialGauge:
        case arp::symbols::SymbolKindBarGauge:
            return canvasTr("测量值");
        case arp::symbols::SymbolKindTapChanger:
            return canvasTr("档位");
        default:
            break;
    }
    return QString();
}

QString gaugeAuxTitle(qint64 graId) {
    if (graId == arp::symbols::SymbolKindStorageSoc) {
        return canvasTr("充放电功率");
    }
    if (graId == arp::symbols::SymbolKindWindDirection) {
        return canvasTr("风速");
    }
    // 档位升降指示：辅助遥测为正时正在升档、为负时正在降档（调压动作方向，待现场确认）。
    if (graId == arp::symbols::SymbolKindTapChanger) {
        return canvasTr("升降指示");
    }
    return QString();
}

QString gaugeScaleTitle(qint64 graId) {
    if (graId == arp::symbols::SymbolKindPvOutput || graId == arp::symbols::SymbolKindWindOutput) {
        return canvasTr("额定容量");
    }
    if (graId == arp::symbols::SymbolKindIrradiance || graId == arp::symbols::SymbolKindDialGauge ||
        graId == arp::symbols::SymbolKindBarGauge) {
        return canvasTr("量程");
    }
    // 储能的额定功率只定充放电箭头的快慢；潮流方向的还定待机门槛和流动的快慢。
    if (graId == arp::symbols::SymbolKindStorageSoc || graId == arp::symbols::SymbolKindPowerFlow) {
        return canvasTr("额定功率");
    }
    if (graId == arp::symbols::SymbolKindTapChanger) {
        return canvasTr("最高档位");
    }
    return QString();
}

bool bindingAllowed(const CanvasElement &element, PointTableKind kind, QString *reason)
{
    const qint64 graId = element.graId;
    if (shapeKindOf(element).isEmpty() && isPassiveEquipment(graId)) {
        if (reason != 0) {
            *reason = canvasTr("「%1」是无源一次设备，不关联数据点，颜色按接线的电压等级。")
                          .arg(element.label.isEmpty() ? element.kind : element.label);
        }
        return false;
    }
    bool allowed = false;
    QString accepts;
    if (graId == arp::symbols::SymbolKindRemoteLocal) {
        allowed = kind == PointTableKind::RtDigital || kind == PointTableKind::SysInfo;
        accepts = canvasTr("遥信或闭锁");
    } else if (graId == arp::symbols::SymbolKindNetStatus) {
        allowed = kind == PointTableKind::NodeStatus || kind == PointTableKind::UnitStatus;
        accepts = canvasTr("节点状态或装置状态");
    } else if (arp::symbols::SymbolRenderer::isGauge(
                   static_cast<arp::symbols::SymbolKind>(graId))) {
        allowed = kind == PointTableKind::RtAnalog;
        accepts = canvasTr("遥测");
    } else if (graId == arp::symbols::SymbolKindAnalogDisplay) {
        allowed = kind == PointTableKind::RtAnalog;
        accepts = canvasTr("遥测");
    } else if (graId == arp::symbols::SymbolKindRemoteControl) {
        allowed = kind == PointTableKind::RtControl;
        accepts = canvasTr("遥控");
    } else if (graId == arp::symbols::SymbolKindSetpoint) {
        allowed = kind == PointTableKind::RtControl || kind == PointTableKind::ArpSet;
        accepts = canvasTr("遥控设定或遥设");
    } else if (isSwitchKind(graId)) {
        allowed = kind == PointTableKind::RtDigital;
        accepts = canvasTr("遥信");
    } else {
        allowed = kind == PointTableKind::RtDigital || kind == PointTableKind::RtAnalog;
        accepts = canvasTr("遥信或遥测");
    }
    if (!allowed && reason != 0) {
        *reason = canvasTr("%1 不能绑到图元「%2」，该图元需要%3。")
                      .arg(pointTableTitle(kind))
                      .arg(element.label)
                      .arg(accepts);
    }
    return allowed;
}

bool controlTypeIsRegulating(qint64 controlType)
{
    return controlType >= 4 && controlType <= 7;
}

ControlChannel controlChannelFor(qint64 graId)
{
    if (graId == arp::symbols::SymbolKindRemoteControl) {
        return ControlChannel::Switching;
    }
    if (graId == arp::symbols::SymbolKindSetpoint) {
        return ControlChannel::Regulating;
    }
    return ControlChannel::Any;
}

bool controlChannelAllowed(qint64 graId, qint64 controlType, QString *reason)
{
    const ControlChannel channel = controlChannelFor(graId);
    const bool regulating = controlTypeIsRegulating(controlType);
    if (channel == ControlChannel::Switching && regulating) {
        if (reason != 0) {
            *reason = canvasTr("遥调点不能关联到遥控元件，请用遥调元件。");
        }
        return false;
    }
    if (channel == ControlChannel::Regulating && !regulating) {
        if (reason != 0) {
            *reason = canvasTr("遥控点不能关联到遥调元件，请用遥控元件。");
        }
        return false;
    }
    return true;
}

bool requiresBinding(const CanvasElement &element)
{
    const qint64 graId = element.graId;
    return isSwitchKind(graId) || graId == arp::symbols::SymbolKindRemoteLocal
           || graId == arp::symbols::SymbolKindNetStatus || graId == arp::symbols::SymbolKindAnalogDisplay
           || graId == arp::symbols::SymbolKindRemoteControl || graId == arp::symbols::SymbolKindSetpoint;
}

bool takesSignalDescription(qint64 graId)
{
    return graId == arp::symbols::SymbolKindAnnunciatorPanel || graId == arp::symbols::SymbolKindSignalLamp
           || graId == arp::symbols::SymbolKindSoftStrap || graId == arp::symbols::SymbolKindHardStrap
           || graId == arp::symbols::SymbolKindInOut;
}

bool applyPointBinding(CanvasSceneData &data, const PointBinding &binding)
{
    const int index = findElementIndex(data, binding.elementId);
    if (index < 0) {
        return false;
    }
    const PointBinding *current = data.bindingForElement(binding.elementId);
    bool changed = current == 0 || !sameBinding(*current, binding);
    data.setBinding(binding);

    const qint64 equipId = isStatusKind(binding.tableKind) ? 0 : binding.equipId;
    QList<CanvasElement> &elements = data.elements();
    if (elements.at(index).equipId != equipId) {
        elements[index].equipId = equipId;
        changed = true;
    }
    return changed;
}

bool applyDecisionSignal(CanvasSceneData &data,
                         const QString &elementId,
                         const ElementDecisionConfig &decision,
                         const PointBinding &binding)
{
    const int index = findElementIndex(data, elementId);
    if (index < 0) {
        return false;
    }
    QList<CanvasElement> &elements = data.elements();
    bool changed = !sameDecision(elements.at(index).decision, decision);
    elements[index].decision = decision;

    PointBinding bound = binding;
    bound.elementId = elementId;
    changed = applyPointBinding(data, bound) || changed;
    return changed;
}

QList<AssociationIssue> checkAssociations(const CanvasSceneData &data, const PointIndex &index)
{
    QList<AssociationIssue> issues;
    const QList<CanvasElement> &elements = data.elements();

    for (int i = 0; i < elements.size(); ++i) {
        const CanvasElement &element = elements.at(i);
        if (requiresBinding(element) && data.bindingForElement(element.id) == 0) {
            issues.append(makeIssue(AssociationProblem::Unbound, element.id, canvasTr("图元未关联点")));
        }
    }

    for (int i = 0; i < data.bindings().size(); ++i) {
        const PointBinding &binding = data.bindings().at(i);
        if (!index.contains(binding.tableKind, binding.signalId)) {
            issues.append(makeIssue(AssociationProblem::PointMissing, binding.elementId,
                                    canvasTr("%1 %2 不在点表中")
                                        .arg(pointTableTitle(binding.tableKind))
                                        .arg(binding.signalId)));
        }
    }

    // 同一点只能由一个开关图元关联；按「类别:点号」分组，凡多于一个的全部记下。
    QMap<QString, QStringList> switchesByPoint;
    for (int i = 0; i < elements.size(); ++i) {
        const CanvasElement &element = elements.at(i);
        const PointBinding *binding = data.bindingForElement(element.id);
        if (!isSwitchKind(element.graId) || binding == 0) {
            continue;
        }
        const QString key = QString::number(static_cast<int>(binding->tableKind)) + QLatin1Char(':')
                            + QString::number(binding->signalId);
        switchesByPoint[key] << element.id;
    }
    for (QMap<QString, QStringList>::const_iterator it = switchesByPoint.constBegin();
         it != switchesByPoint.constEnd(); ++it) {
        if (it.value().size() < 2) {
            continue;
        }
        for (int k = 0; k < it.value().size(); ++k) {
            issues.append(makeIssue(AssociationProblem::PointSharedBySwitches, it.value().at(k),
                                    canvasTr("同一点被 %1 个开关图元关联").arg(it.value().size())));
        }
    }

    // 遥控与同一装置的遥信必须在同一间隔。
    for (int i = 0; i < data.bindings().size(); ++i) {
        const PointBinding &control = data.bindings().at(i);
        if (control.tableKind != PointTableKind::RtControl || control.equipId == 0) {
            continue;
        }
        qint64 controlBay = 0;
        if (!index.bayOf(PointTableKind::RtControl, control.signalId, &controlBay)) {
            continue;
        }
        for (int j = 0; j < data.bindings().size(); ++j) {
            const PointBinding &signal = data.bindings().at(j);
            if (signal.tableKind != PointTableKind::RtDigital || signal.equipId != control.equipId) {
                continue;
            }
            qint64 signalBay = 0;
            if (!index.bayOf(PointTableKind::RtDigital, signal.signalId, &signalBay) || signalBay == controlBay) {
                continue;
            }
            issues.append(makeIssue(AssociationProblem::ControlSignalBayMismatch, control.elementId,
                                    canvasTr("遥控与装置 %1 的遥信不在同一间隔").arg(control.equipId)));
            break;
        }
    }
    return issues;
}

} // namespace canvas
} // namespace arp
