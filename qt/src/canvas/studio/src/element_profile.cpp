#include "element_profile.h"

#include "arp/canvas/scene_association.h"
#include "arp/symbols/symbol_kind.h"
#include "arp/symbols/symbol_kind_info.h"
#include "arp/symbols/symbol_renderer.h"

#include <QCoreApplication>

namespace arp {
namespace canvas {

namespace {

QString trProfile(const char *text) {
    return QCoreApplication::translate("arp::canvas::ElementProfile", text);
}

bool isSwitch(qint64 graId) {
    // 横向图元按竖向的那种认；手车开关同样是开关类一次设备。
    const symbols::SymbolKind base = symbols::SymbolKindTable::baseKind(graId);
    return base == symbols::SymbolKindBreaker || base == symbols::SymbolKindDisconnector ||
           base == symbols::SymbolKindEarthingSwitch || base == symbols::SymbolKindHandcart ||
           base == symbols::SymbolKindLoadSwitch;
}

bool isTransformer(qint64 graId) {
    return graId == symbols::SymbolKindTransformer2 || graId == symbols::SymbolKindTransformer3 ||
           graId == symbols::SymbolKindBoxTransformer ||
           graId == symbols::SymbolKindStationTransformer ||
           graId == symbols::SymbolKindOltcTransformer ||
           graId == symbols::SymbolKindSplitTransformer ||
           graId == symbols::SymbolKindAutoTransformer;
}

bool isEquipment(qint64 graId) {
    const symbols::SymbolKindInfo info =
        symbols::SymbolKindTable::info(static_cast<symbols::SymbolKind>(graId));
    // 新能源动态元件（储能 SOC、出力、风向、日照）在新能源组里，但不是设备。
    return info.kind != symbols::SymbolKindNone && !symbols::SymbolRenderer::isGauge(info.kind) &&
           (info.grpId == symbols::kGrpPrimary || info.grpId == symbols::kGrpNewEnergy);
}

/* 二次和状态类图元：名称、图形、一个关联、隐藏关联。 */
ElementProfile secondary(const QString &key, const QString &title,
                         const QList<PropertyTab> &decisions, const QString &linkTitle,
                         const QList<PointTableKind> &kinds, bool buttons) {
    ElementProfile profile;
    profile.key = key;
    profile.title = title;
    profile.tabs << PropertyTab::Basic << decisions;
    profile.groups << PropertyGroup::Naming << PropertyGroup::Graphic << PropertyGroup::Link
                   << PropertyGroup::HideLink;
    profile.linkTitle = linkTitle;
    profile.linkPath = LinkPath::SiteUnitBaySignal;
    profile.linkKinds = kinds;
    profile.graphicButtons = buttons;
    return profile;
}

/* 曲线、统计图：「曲线配置」页在前（双击就是 NS3000 的曲线配置），
 * 基本属性里关联第一条曲线的遥测。 */
ElementProfile chartProfile(const QString &key, const QString &title) {
    ElementProfile profile = secondary(key, title, QList<PropertyTab>(), trProfile("曲线关联"),
                                       QList<PointTableKind>() << PointTableKind::RtAnalog, true);
    profile.tabs.prepend(PropertyTab::Chart);
    return profile;
}

/* 信号表格（用户 2026-11-23）：「表格配置」页在前，双击就是列、行数和各行的信号；基本属性里是名称、
 * 遥测表格的实时值显示格式、图形和隐藏关联。各行的信号从信号页拖到表格上，也可在表格配置里选。 */
ElementProfile tableProfile(qint64 graId) {
    ElementProfile profile;
    const bool telemetry = graId == symbols::SymbolKindTelemetryTable;
    profile.key = telemetry ? QStringLiteral("telemetryTable") : QStringLiteral("digitalTable");
    profile.title = telemetry ? trProfile("遥测表格") : trProfile("遥信表格");
    profile.tabs << PropertyTab::Table << PropertyTab::Basic;
    profile.groups << PropertyGroup::Naming;
    if (telemetry) {
        profile.groups << PropertyGroup::Value;
    }
    profile.groups << PropertyGroup::Graphic << PropertyGroup::HideLink;
    return profile;
}

/* 基本图形（@shape:）的属性窗。 */
ElementProfile shapeProfile(const QString &shape) {
    ElementProfile profile;
    profile.key = shape;
    profile.tabs << PropertyTab::Basic;
    profile.graphicButtons = false;
    if (shape == QLatin1String("analog")) {
        profile.key = QStringLiteral("analog");
        profile.title = trProfile("数值量");
        profile.tabs << PropertyTab::DisplayDecision << PropertyTab::BackgroundDecision;
        profile.groups << PropertyGroup::Value << PropertyGroup::Graphic << PropertyGroup::Link
                       << PropertyGroup::HideLink;
        profile.linkTitle = trProfile("数据关联");
        profile.linkPath = LinkPath::SiteUnitBaySignal;
        profile.linkKinds << PointTableKind::RtAnalog;
        profile.graphicButtons = true;
        return profile;
    }
    if (shape == QLatin1String("text")) {
        profile.title = trProfile("文字");
        profile.groups << PropertyGroup::Text << PropertyGroup::Graphic << PropertyGroup::HideLink;
        profile.graphicButtons = true;
        return profile;
    }
    if (shape == QLatin1String("button")) {
        // 控件：照 NS3000「动态数据连接」连画面跳转或系统量（用户 2026-11-17）。
        profile.title = trProfile("控件");
        profile.groups << PropertyGroup::Jump << PropertyGroup::Graphic << PropertyGroup::HideLink;
        profile.graphicButtons = true;
        return profile;
    }
    if (shape == QLatin1String("image")) {
        profile.title = trProfile("图片");
        profile.groups << PropertyGroup::Image << PropertyGroup::Graphic << PropertyGroup::HideLink;
        return profile;
    }
    const struct {
        const char *shape;
        const char *title;
    } titles[] = {{"line", "直线"},          {"polyline", "折线"}, {"rect", "矩形"},
                  {"roundrect", "圆角矩形"}, {"ellipse", "椭圆"},  {"arc", "圆弧"},
                  {"polygon", "多边形"}};
    profile.title = trProfile("图形");
    for (size_t i = 0; i < sizeof(titles) / sizeof(titles[0]); ++i) {
        if (shape == QLatin1String(titles[i].shape)) {
            profile.title = trProfile(titles[i].title);
        }
    }
    profile.tabs << PropertyTab::ColorDecision;
    profile.groups << PropertyGroup::Stroke << PropertyGroup::Graphic << PropertyGroup::HideLink;
    return profile;
}

}  // namespace

ElementProfile elementProfile(const CanvasElement &element) {
    const QString shape = shapeKindOf(element);
    if (!shape.isEmpty()) {
        return shapeProfile(shape);
    }
    const qint64 graId = element.graId;
    const QList<PointTableKind> digital = QList<PointTableKind>() << PointTableKind::RtDigital;
    if (isEquipment(graId)) {
        // 照 NS3000「设备」属性窗的截图：四个页签，基本属性页四组。
        ElementProfile profile;
        profile.key = QStringLiteral("device");
        profile.title = trProfile("设备");
        profile.tabs << PropertyTab::Basic << PropertyTab::SymbolDecision
                     << PropertyTab::ColorDecision << PropertyTab::BackgroundDecision;
        profile.groups << PropertyGroup::Device << PropertyGroup::Graphic << PropertyGroup::Link
                       << PropertyGroup::HideLink;
        profile.linkTitle = trProfile("设备关联");
        profile.linkPath = LinkPath::SiteBaySignal;
        profile.switchKind = isSwitch(graId);
        profile.transformer = isTransformer(graId);
        profile.handcart = symbols::SymbolKindTable::baseKind(graId) == symbols::SymbolKindBreaker;
        profile.linkKinds = profile.switchKind ? digital
                                               : QList<PointTableKind>()
                                                     << PointTableKind::RtDigital
                                                     << PointTableKind::RtAnalog;
        profile.windings =
            symbols::SymbolKindTable::windingCount(static_cast<symbols::SymbolKind>(graId));
        if (isPassiveEquipment(graId)) {
            // 无源一次设备不关联数据点，没有决策页；颜色按接线识别的电压等级（用户 2026-11-17）。
            profile.tabs = QList<PropertyTab>() << PropertyTab::Basic;
            profile.groups = QList<PropertyGroup>()
                             << PropertyGroup::Device << PropertyGroup::Graphic
                             << PropertyGroup::HideLink;
            profile.linkKinds.clear();
            profile.passiveNote = trProfile(
                "无源一次设备（如熔断器、阻波器、负荷）不关联数据点，所以没有关联组和决策页；"
                "颜色按接线识别的电压等级。");
        }
        return profile;
    }
    switch (graId) {
        case symbols::SymbolKindAnalogDisplay:
            return shapeProfile(QStringLiteral("analog"));
        case symbols::SymbolKindSignalLamp:
            return secondary(QStringLiteral("lamp"), trProfile("信号灯"),
                             QList<PropertyTab>()
                                 << PropertyTab::ColorDecision << PropertyTab::BackgroundDecision,
                             trProfile("信号关联"), digital, false);
        case symbols::SymbolKindAnnunciatorPanel:
            return secondary(QStringLiteral("annunciator"), trProfile("光字牌"),
                             QList<PropertyTab>()
                                 << PropertyTab::ColorDecision << PropertyTab::BackgroundDecision,
                             trProfile("信号关联"), digital, true);
        case symbols::SymbolKindSoftStrap:
            return secondary(QStringLiteral("softStrap"), trProfile("软压板"),
                             QList<PropertyTab>()
                                 << PropertyTab::SymbolDecision << PropertyTab::BackgroundDecision,
                             trProfile("信号关联"), digital, false);
        case symbols::SymbolKindHardStrap:
            return secondary(QStringLiteral("hardStrap"), trProfile("硬压板"),
                             QList<PropertyTab>()
                                 << PropertyTab::SymbolDecision << PropertyTab::BackgroundDecision,
                             trProfile("信号关联"), digital, false);
        case symbols::SymbolKindRemoteLocal:
            return secondary(QStringLiteral("remoteLocal"), trProfile("远方就地"),
                             QList<PropertyTab>() << PropertyTab::SymbolDecision,
                             trProfile("信号关联"), digital, false);
        case symbols::SymbolKindInterlock:
            return secondary(QStringLiteral("interlock"), trProfile("五防"),
                             QList<PropertyTab>() << PropertyTab::SymbolDecision,
                             trProfile("信号关联"), digital, false);
        case symbols::SymbolKindInOut:
            return secondary(QStringLiteral("inOut"), trProfile("投入退出"),
                             QList<PropertyTab>()
                                 << PropertyTab::SymbolDecision << PropertyTab::BackgroundDecision,
                             trProfile("信号关联"), digital, false);
        case symbols::SymbolKindStorageSoc:
        case symbols::SymbolKindPvOutput:
        case symbols::SymbolKindWindOutput:
        case symbols::SymbolKindWindDirection:
        case symbols::SymbolKindIrradiance:
        case symbols::SymbolKindPowerFlow:
        case symbols::SymbolKindDialGauge:
        case symbols::SymbolKindBarGauge:
        case symbols::SymbolKindTapChanger: {
            // 动态元件（新能源，用户 2026-11-17；四遥显示的监视元件，2026-11-29）：显示格式、
            // 主测点关联（遥测）、辅助测点和量程。
            ElementProfile profile;
            profile.key = QStringLiteral("gauge");
            profile.title =
                symbols::SymbolKindTable::info(static_cast<symbols::SymbolKind>(graId)).name;
            profile.tabs << PropertyTab::Basic;
            profile.groups << PropertyGroup::Naming << PropertyGroup::Value << PropertyGroup::Link
                           << PropertyGroup::Gauge << PropertyGroup::Graphic
                           << PropertyGroup::HideLink;
            profile.linkTitle = trProfile("%1关联").arg(gaugeMainTitle(graId));
            profile.linkPath = LinkPath::SiteUnitBaySignal;
            profile.linkKinds << PointTableKind::RtAnalog;
            return profile;
        }
        case symbols::SymbolKindDualNetDevice:
        case symbols::SymbolKindDualNetSwitch:
        case symbols::SymbolKindDualNetComputer: {
            // A/B 双网元件（用户 2026-11-17）：名称、型号、两路网络各一个遥信，不经决策。
            ElementProfile profile;
            profile.key = QStringLiteral("dualNet");
            profile.title =
                symbols::SymbolKindTable::info(static_cast<symbols::SymbolKind>(graId)).name;
            profile.tabs << PropertyTab::Basic;
            profile.groups << PropertyGroup::Naming << PropertyGroup::DualNet
                           << PropertyGroup::Graphic << PropertyGroup::HideLink;
            return profile;
        }
        case symbols::SymbolKindClock: {
            // 时间：显示系统时间，不关联信号，只有名称和图形。
            ElementProfile profile;
            profile.key = QStringLiteral("clock");
            profile.title = trProfile("时间");
            profile.tabs << PropertyTab::Basic;
            profile.groups << PropertyGroup::Naming << PropertyGroup::Graphic;
            return profile;
        }
        case symbols::SymbolKindNetStatus:
            // 节点状态、装置状态不在四遥点表里，「数据库链接」不能选，从「信号」页签拖上来。
            return secondary(QStringLiteral("netStatus"), trProfile("网络状态"),
                             QList<PropertyTab>() << PropertyTab::ColorDecision,
                             trProfile("状态关联"), QList<PointTableKind>(), false);
        case symbols::SymbolKindRemoteControl:
            return secondary(QStringLiteral("control"), trProfile("遥控"), QList<PropertyTab>(),
                             trProfile("控制关联"),
                             QList<PointTableKind>() << PointTableKind::RtControl, true);
        case symbols::SymbolKindSetpoint:
            return secondary(QStringLiteral("setpoint"), trProfile("遥调"), QList<PropertyTab>(),
                             trProfile("设定关联"),
                             QList<PointTableKind>()
                                 << PointTableKind::RtControl << PointTableKind::ArpSet,
                             true);
        case symbols::SymbolKindRealtimeCurve:
            return chartProfile(QStringLiteral("realtimeCurve"), trProfile("实时曲线"));
        case symbols::SymbolKindHistCurve:
            return chartProfile(QStringLiteral("historyCurve"), trProfile("历史曲线"));
        case symbols::SymbolKindStatChart:
            return chartProfile(QStringLiteral("statChart"), trProfile("统计图"));
        case symbols::SymbolKindTelemetryTable:
        case symbols::SymbolKindDigitalTable:
            return tableProfile(graId);
        default:
            break;
    }
    ElementProfile profile;
    profile.key = QStringLiteral("element");
    profile.title = trProfile("图元");
    profile.tabs << PropertyTab::Basic;
    profile.groups << PropertyGroup::Naming << PropertyGroup::Graphic << PropertyGroup::HideLink;
    return profile;
}

QString propertyTabTitle(PropertyTab tab) {
    switch (tab) {
        case PropertyTab::Basic:
            return trProfile("基本属性");
        case PropertyTab::SymbolDecision:
            return trProfile("图符决策");
        case PropertyTab::ColorDecision:
            return trProfile("颜色决策");
        case PropertyTab::BackgroundDecision:
            return trProfile("背景决策");
        case PropertyTab::DisplayDecision:
            return trProfile("显示决策");
        case PropertyTab::Chart:
            return trProfile("曲线配置");
        case PropertyTab::Table:
            return trProfile("表格配置");
    }
    return QString();
}

QString propertyTabKey(PropertyTab tab) {
    switch (tab) {
        case PropertyTab::Basic:
            return QStringLiteral("basic");
        case PropertyTab::SymbolDecision:
            return QStringLiteral("symbol");
        case PropertyTab::ColorDecision:
            return QStringLiteral("color");
        case PropertyTab::BackgroundDecision:
            return QStringLiteral("background");
        case PropertyTab::DisplayDecision:
            return QStringLiteral("display");
        case PropertyTab::Chart:
            return QStringLiteral("chart");
        case PropertyTab::Table:
            return QStringLiteral("table");
    }
    return QString();
}

}  // namespace canvas
}  // namespace arp
