#include "arp/symbols/symbol_renderer.h"

#include "arp/symbols/symbol_kind_info.h"
#include "arp/ui/symbol_colors.h"
#include "symbol_shapes.h"
#include "symbol_text.h"

#include <QFont>
#include <QPainter>

namespace arp {
namespace symbols {

namespace {

bool isCurveKind(SymbolKind kind)
{
    return kind == SymbolKindRealtimeCurve || kind == SymbolKindHistCurve || kind == SymbolKindStatChart;
}

bool isTableKind(SymbolKind kind)
{
    return kind == SymbolKindTelemetryTable || kind == SymbolKindDigitalTable;
}

bool isSecondaryKind(SymbolKind kind)
{
    return kind == SymbolKindAnnunciatorPanel || kind == SymbolKindSignalLamp ||
           kind == SymbolKindSoftStrap || kind == SymbolKindHardStrap;
}

bool isStatusKind(SymbolKind kind)
{
    return kind == SymbolKindInterlock || kind == SymbolKindInOut || kind == SymbolKindClock;
}


QColor voltageColor(double kv)
{
    if (kv > 0.0 && ui::SymbolColors::hasVoltage(kv)) {
        return ui::SymbolColors::voltage(kv);
    }
    return QColor();
}


// 图形本体（不含伸到端子的引线）在竖向设计坐标（0～100）里占的范围，取各画法里的坐标
// （symbol_shapes_primary.cpp）。手车的触头分位时伸到 1、99，整个高度都算本体；尖角半宽 11。没列的图元
// （母线、压板、五防等）本体就是整个图元框。刀闸类（隔离开关、接地刀闸、负荷开关）只在分位
// （bladeOpen）时把斜开的刀片算进去；合位、不定、常态的刀片竖直，块左右对称地包住横杠和刀片，
// 不再为分位刀片往右空出一大块（用户 2026-11-30 截图：拉长后检修黄块偏在刀闸右边）。
QRectF bodyBox(SymbolKind base, bool handcart, bool bladeOpen)
{
    switch (base) {
    case SymbolKindBreaker:
        return handcart ? QRectF(QPointF(38, 0), QPointF(62, 100))
                        : QRectF(QPointF(38, 16), QPointF(62, 84));
    case SymbolKindHandcart:
        return QRectF(QPointF(38, 0), QPointF(62, 100));
    case SymbolKindDisconnector:
        return QRectF(QPointF(34, 16), QPointF(bladeOpen ? 82 : 66, 84));
    case SymbolKindEarthingSwitch:
        return QRectF(QPointF(28, 16), QPointF(bladeOpen ? 76 : 72, 92));
    case SymbolKindTransformer2:
        return QRectF(QPointF(31, 19), QPointF(69, 81));
    case SymbolKindTransformer3:
        return QRectF(QPointF(18, 18), QPointF(82, 78));
    case SymbolKindCurrentTransformer:
        return QRectF(QPointF(32, 32), QPointF(68, 68));
    case SymbolKindVoltageTransformer:
        return QRectF(QPointF(26, 28), QPointF(52, 72));
    case SymbolKindArrester:
        return QRectF(QPointF(36, 28), QPointF(64, 88));
    case SymbolKindCapacitor:
        return QRectF(QPointF(28, 40), QPointF(72, 52));
    case SymbolKindReactor:
        return QRectF(QPointF(43, 22), QPointF(57, 78));
    case SymbolKindGenerator:
        return QRectF(QPointF(26, 26), QPointF(74, 74));
    case SymbolKindPhotovoltaic:
        return QRectF(QPointF(2, 2), QPointF(86, 76));
    case SymbolKindWind:
        return QRectF(QPointF(22, 2), QPointF(78, 86));
    case SymbolKindStorage:
        return QRectF(QPointF(30, 16), QPointF(84, 84));
    case SymbolKindInverter:
    case SymbolKindSvg:
        return QRectF(QPointF(22, 22), QPointF(78, 78));
    case SymbolKindBoxTransformer:
        return QRectF(QPointF(14, 10), QPointF(86, 88));
    case SymbolKindCombinerBox:
        return QRectF(QPointF(20, 20), QPointF(80, 80));
    case SymbolKindDcPanel:
        return QRectF(QPointF(16, 16), QPointF(84, 84));
    case SymbolKindFeeder:
        return QRectF(QPointF(38, 84), QPointF(62, 100));
    case SymbolKindBayDoor:
        return QRectF(QPointF(18, 10), QPointF(82, 90));
    case SymbolKindGroundWire:
        return QRectF(QPointF(18, 34), QPointF(82, 58));
    case SymbolKindStationTransformer:
        return QRectF(QPointF(31, 19), QPointF(92, 81));
    case SymbolKindGroundingTransformer:
        return QRectF(QPointF(31, 19), QPointF(69, 98));
    case SymbolKindOltcTransformer:
        return QRectF(QPointF(31, 18), QPointF(88, 81));
    // 厂站高频补充的设备（symbol_shapes_station.cpp）。
    case SymbolKindFuse:
        return QRectF(QPointF(40, 30), QPointF(60, 70));
    case SymbolKindLoadSwitch:
        return QRectF(QPointF(34, 16), QPointF(bladeOpen ? 76 : 66, 84));
    case SymbolKindSplitTransformer:
        return QRectF(QPointF(20, 15), QPointF(80, 77));
    case SymbolKindAutoTransformer:
        return QRectF(QPointF(28, 21), QPointF(72, 80));
    case SymbolKindArcSuppressionCoil:
        return QRectF(QPointF(32, 15), QPointF(70, 90));
    case SymbolKindGroundingResistor:
        return QRectF(QPointF(36, 24), QPointF(64, 90));
    case SymbolKindMotor:
        return QRectF(QPointF(26, 26), QPointF(74, 74));
    case SymbolKindLoad:
        return QRectF(QPointF(30, 40), QPointF(70, 80));
    case SymbolKindWaveTrap:
        return QRectF(QPointF(18, 22), QPointF(57, 78));
    case SymbolKindSvc:
    case SymbolKindCharger:
    case SymbolKindPcs:
        return QRectF(QPointF(22, 22), QPointF(78, 78));
    case SymbolKindBatteryBank:
        return QRectF(QPointF(30, 22), QPointF(82, 68));
    case SymbolKindDieselGenerator:
        return QRectF(QPointF(28, 24), QPointF(72, 90));
    default:
        return QRectF(0, 0, 100, 100);
    }
}

// 通讯中断白底块、检修黄底块（用户 2026-11-27「优化反白区域」）：只铺在图形本体上，四周留
// 短边的 7%（2～5 像素），不铺满图元框，引线留在块外。横向图元按竖向的范围转 90°（竖向的
// 上端到左边）。
QRectF statusBackdropRect(SymbolKind kind, const QRectF &rect, bool handcart, bool bladeOpen)
{
    const SymbolKind base = SymbolKindTable::baseKind(kind);
    QRectF box = bodyBox(base != SymbolKindNone ? base : kind, handcart, bladeOpen);
    if (base != SymbolKindNone && base != kind) {
        box = QRectF(QPointF(box.top(), 100.0 - box.right()),
                     QPointF(box.bottom(), 100.0 - box.left()));
    }
    const qreal pad = qBound<qreal>(2.0, qMin(rect.width(), rect.height()) * 0.07, 5.0);
    const QRectF block(rect.left() + rect.width() * box.left() / 100.0 - pad,
                       rect.top() + rect.height() * box.top() / 100.0 - pad,
                       rect.width() * box.width() / 100.0 + pad * 2.0,
                       rect.height() * box.height() / 100.0 + pad * 2.0);
    return block.intersected(rect);
}

// 图形本体（不含检修挂牌）：按种类分到各组的画法。
void paintShape(QPainter *painter, SymbolKind kind, SymbolState state, const QRectF &rect,
                const SymbolLook &look)
{
    // 黑底时所有一次设备按电压着色；浅色底只有母线着色（在 paintBusbar 里处理）。
    QColor lineColor;
    QColor lowSideColor;
    if (look.onDark) {
        lineColor = voltageColor(look.voltageKv);
        lowSideColor = voltageColor(look.lowVoltageKv > 0.0 ? look.lowVoltageKv : look.voltageKv);
    }
    if (look.inkOverride.isValid()) {
        lineColor = look.inkOverride;
        lowSideColor = look.inkOverride;
    }
    detail::ShapeContext ctx(painter, rect, state, look.onDark, lineColor, lowSideColor);
    ctx.setStroke(look.lineScale, static_cast<Qt::PenStyle>(look.lineStyle));
    if (isCurveKind(kind)) {
        detail::paintCurveShape(ctx, kind);
    } else if (isTableKind(kind)) {
        detail::paintTableShape(ctx, kind);
    } else if (isSecondaryKind(kind)) {
        detail::paintSecondaryShape(ctx, kind, look);
    } else if (isStatusKind(kind)) {
        detail::paintStatusShape(ctx, kind, look);
    } else {
        detail::paintPrimaryShape(ctx, kind, look);
    }
}

// 标注型图元、横向图元和其余图元分开画；铺底块的图元要画两遍（SymbolRenderer::paint）。
void paintBody(QPainter *painter, SymbolKind kind, SymbolState state, const QRectF &rect,
               const SymbolLook &look)
{
    if (SymbolRenderer::isCatalogMark(kind)) {
        detail::paintCatalogMark(painter, kind, rect, state, look);
        return;
    }
    const SymbolKind base = SymbolKindTable::baseKind(kind);
    if (base != SymbolKindNone && base != kind) {
        // 横向图元：把竖向的图形逆时针转 90° 画进矩形，上端到左边、下端到右边。
        painter->save();
        painter->translate(rect.center());
        painter->rotate(-90.0);
        paintShape(painter, base, state,
                   QRectF(-rect.height() / 2.0, -rect.width() / 2.0, rect.height(), rect.width()),
                   look);
        painter->restore();
    } else {
        paintShape(painter, kind, state, rect, look);
    }
}

} // namespace

bool SymbolRenderer::isDualNet(SymbolKind kind)
{
    return kind == SymbolKindDualNetDevice || kind == SymbolKindDualNetSwitch ||
           kind == SymbolKindDualNetComputer;
}

bool SymbolRenderer::isGauge(SymbolKind kind)
{
    return kind == SymbolKindStorageSoc || kind == SymbolKindPvOutput ||
           kind == SymbolKindWindOutput || kind == SymbolKindWindDirection ||
           kind == SymbolKindIrradiance || kind == SymbolKindPowerFlow ||
           kind == SymbolKindDialGauge || kind == SymbolKindBarGauge ||
           kind == SymbolKindTapChanger;
}

bool SymbolRenderer::isAnimatedGauge(SymbolKind kind)
{
    return kind == SymbolKindWindOutput || kind == SymbolKindStorageSoc ||
           kind == SymbolKindPvOutput || kind == SymbolKindPowerFlow;
}

qreal SymbolRenderer::gaugeAnimationRate(SymbolKind kind, const SymbolLook &look)
{
    return detail::gaugeAnimationRate(kind, look);
}

QString SymbolRenderer::windDirectionName(double degrees)
{
    return detail::directionName(degrees);
}

SymbolLook SymbolRenderer::gaugeSample(SymbolKind kind, const SymbolLook &base)
{
    SymbolLook look = base;
    look.gaugeHasValue = true;
    switch (kind) {
    case SymbolKindStorageSoc:
        look.gaugeValue = 65.0;
        look.gaugeHasAux = true;
        look.gaugeAux = -0.8;
        break;
    case SymbolKindPvOutput:
        look.gaugeValue = 6.2;
        look.gaugeMax = 10.0;
        look.animAngle = 150.0;
        break;
    case SymbolKindWindOutput:
        look.gaugeValue = 1.8;
        look.gaugeMax = 3.0;
        look.animAngle = 20.0;
        break;
    case SymbolKindWindDirection:
        look.gaugeValue = 225.0;
        look.gaugeHasAux = true;
        look.gaugeAux = 5.6;
        break;
    case SymbolKindIrradiance:
        look.gaugeValue = 820.0;
        look.gaugeMax = 1200.0;
        break;
    case SymbolKindPowerFlow:
        look.gaugeValue = 12.6;
        look.gaugeMax = 50.0;
        break;
    case SymbolKindDialGauge:
        look.gaugeValue = 62.0;
        look.gaugeMax = 100.0;
        break;
    case SymbolKindBarGauge:
        look.gaugeValue = 68.0;
        look.gaugeMax = 100.0;
        break;
    case SymbolKindTapChanger:
        look.gaugeValue = 9.0;
        look.gaugeMax = 17.0;
        look.gaugeHasAux = true;
        look.gaugeAux = 1.0;
        break;
    default:
        look.gaugeHasValue = false;
        break;
    }
    return look;
}

QRectF SymbolRenderer::bodyRect(SymbolKind kind, const QRectF &rect, bool handcart)
{
    // 挂牌、签牌按分位刀片的外包放，分合变位时不跳。
    return statusBackdropRect(kind, rect, handcart, true);
}

bool SymbolRenderer::isCatalogMark(SymbolKind kind)
{
    return kind == SymbolKindRemoteLocal || kind == SymbolKindNetStatus ||
           kind == SymbolKindAnalogDisplay || kind == SymbolKindRemoteControl ||
           kind == SymbolKindSetpoint;
}

// 凸边框窄（用户 2026-11-27「光字牌白边收敛」）：短边的 6%，2～3 像素，够画出亮暗两面。
QRectF SymbolRenderer::annunciatorFace(const QRectF &rect)
{
    const qreal bevel = qBound<qreal>(2.0, qMin(rect.width(), rect.height()) * 0.06, 3.0);
    const QRectF face = rect.adjusted(bevel, bevel, -bevel, -bevel);
    return face.isValid() ? face : QRectF(rect.center(), QSizeF(0.0, 0.0));
}

void SymbolRenderer::paint(QPainter *painter,
                           SymbolKind kind,
                           SymbolState state,
                           const QRectF &rect,
                           const SymbolLook &look)
{
    if (painter == nullptr || rect.width() < 2.0 || rect.height() < 2.0) {
        return;
    }
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    // 各种画法里的字都从画笔的字体出发（只改字号），这里换成图元样式的字体、粗体、斜体。
    QFont font = painter->font();
    if (!look.fontFamily.isEmpty()) {
        font.setFamily(look.fontFamily);
    }
    if (look.bold) {
        font.setBold(true);
    }
    if (look.italic) {
        font.setItalic(true);
    }
    painter->setFont(font);
    // 双网元件的两路状态画在网口上，通讯中断也不铺底块。
    if (isDualNet(kind)) {
        detail::paintDualNet(painter, kind, rect, look);
        painter->restore();
        return;
    }
    // 动态元件：数据无效时写 ***，不铺底块；检修（含挂牌）在外圈画检修黄边框，不盖读数
    // （sld-style 第 4 节「红绿黄白」）。
    if (isGauge(kind)) {
        detail::paintGauge(painter, kind, rect, look);
        if (state == SymbolState::Maintenance || look.tagged) {
            const qreal side = qMin(rect.width(), rect.height());
            const qreal pen = qBound<qreal>(2.0, side * 0.035, 4.0);
            painter->setPen(QPen(ui::SymbolColors::maintenanceTag(), pen));
            painter->setBrush(Qt::NoBrush);
            painter->drawRoundedRect(rect.adjusted(pen / 2, pen / 2, -pen / 2, -pen / 2),
                                     side * 0.06, side * 0.06);
        }
        painter->restore();
        return;
    }
    // 全部图元按「红绿黄白」（用户 2026-11-17）：合 / 动作红、分 / 正常绿，检修黄、通讯中断白。
    // 通讯中断在图形本体下面铺白底、检修（含挂牌）铺黄底，本体照常画在底上（按浅底的墨色），
    // 不变灰、不盖住图元，位置色不变；伸出底块的引线照黑底画，同连着的导线一色（用户 2026-11-27
    // 「优化反白区域」）。信号灯和光字牌检修时直接把灯面画成黄（faceColor）；通讯中断时灯面、
    // 牌面留位置色（用户 2026-11-27「通讯中断反白不应该保留原色彩吗」），信号灯铺白底块，光字牌
    // 盖满图元框，不铺底块，边框画白。通讯中断优先于检修。
    SymbolLook shown = look;
    shown.tagged = false;
    const bool lampFace = kind == SymbolKindSignalLamp || kind == SymbolKindAnnunciatorPanel;
    const bool ownFace = kind == SymbolKindAnalogDisplay || kind == SymbolKindRemoteControl ||
                         kind == SymbolKindSetpoint || kind == SymbolKindRemoteLocal ||
                         kind == SymbolKindNetStatus || kind == SymbolKindInOut;
    const bool interrupted = state == SymbolState::CommBreak || look.interrupted;
    const bool maintenance = state == SymbolState::Maintenance || look.tagged;
    const bool statusState = state == SymbolState::CommBreak || state == SymbolState::Maintenance;
    shown.interrupted = interrupted;
    if (lampFace && !interrupted && maintenance) {
        state = SymbolState::Maintenance;
    } else if (ownFace) {
        if (state != SymbolState::CommBreak && maintenance) {
            state = SymbolState::Maintenance;
        }
    } else if (kind == SymbolKindAnnunciatorPanel) {
        if (statusState) {
            state = SymbolState::Normal;
        }
    } else if (interrupted || maintenance) {
        if (statusState) {
            state = SymbolState::Normal;
        }
        const QRectF block =
            statusBackdropRect(kind, rect, look.handcart, state == SymbolState::Open);
        // 黑底上先整个照黑底画一遍（块外的引线），铺块后只在块里按浅底再画。
        if (look.onDark) {
            paintBody(painter, kind, state, rect, shown);
        }
        painter->setPen(Qt::NoPen);
        painter->setBrush(interrupted ? ui::SymbolColors::interruptedBlock()
                                      : ui::SymbolColors::maintenanceTag());
        painter->drawRoundedRect(block, 3.0, 3.0);
        if (look.onDark) {
            painter->setClipRect(block, Qt::IntersectClip);
        }
        shown.onDark = false;
    }
    paintBody(painter, kind, state, rect, shown);
    painter->restore();
}

void SymbolRenderer::paintName(QPainter *painter,
                               const QRectF &rect,
                               const QString &name,
                               const SymbolLook &look)
{
    if (painter == nullptr || name.isEmpty()) {
        return;
    }
    detail::drawFittedText(painter, rect, name, ui::SymbolColors::ink(look.onDark));
}

QRectF SymbolRenderer::nameBounds(const QRectF &rect, const QString &name, const QFont &base)
{
    return detail::fittedTextBounds(base, rect, name);
}

/* 常见接线（用户 2026-11-17；双分裂、自耦 2026-11-29）：主变（双绕组、有载调压）YN/Δ，三绕组
 * YN/YN/Δ，站用变 Δ/YN，接地变 YN/Y，双分裂 YN/Δ/Δ（两路分裂低压同为 Δ），自耦 YN/YN。 */
void SymbolRenderer::defaultWindings(SymbolKind kind, int windings[3])
{
    windings[0] = WindingNone;
    windings[1] = WindingNone;
    windings[2] = WindingNone;
    switch (kind) {
    case SymbolKindTransformer2:
    case SymbolKindOltcTransformer:
        windings[0] = WindingYn;
        windings[2] = WindingDelta;
        break;
    case SymbolKindTransformer3:
        windings[0] = WindingYn;
        windings[1] = WindingYn;
        windings[2] = WindingDelta;
        break;
    case SymbolKindStationTransformer:
        windings[0] = WindingDelta;
        windings[2] = WindingYn;
        break;
    case SymbolKindGroundingTransformer:
        windings[0] = WindingYn;
        windings[2] = WindingY;
        break;
    case SymbolKindSplitTransformer:
        windings[0] = WindingYn;
        windings[1] = WindingDelta;
        windings[2] = WindingDelta;
        break;
    case SymbolKindAutoTransformer:
        windings[0] = WindingYn;
        windings[2] = WindingYn;
        break;
    default:
        break;
    }
}

} // namespace symbols
} // namespace arp
