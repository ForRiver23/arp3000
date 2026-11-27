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


// 通讯中断 / 检修底块贴紧图元主体（缩小反白面积，不在窄开关四周铺满大块纯白）。
QRectF statusBackdropRect(SymbolKind kind, const QRectF &rect)
{
    const SymbolKind base = SymbolKindTable::baseKind(kind);
    const bool narrowSwitch = base == SymbolKindBreaker || base == SymbolKindHandcart ||
                              base == SymbolKindDisconnector || base == SymbolKindEarthingSwitch ||
                              kind == SymbolKindHardStrap;
    if (!narrowSwitch) {
        return rect;
    }
    const bool horizontal = base != kind;
    const qreal ix = rect.width() * (horizontal ? 0.08 : 0.24);
    const qreal iy = rect.height() * (horizontal ? 0.24 : 0.08);
    return rect.adjusted(ix, iy, -ix, -iy);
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
    ctx.setBlinkAlt(look.blinkAlt);
    if (isCurveKind(kind)) {
        detail::paintCurveShape(ctx, kind);
    } else if (isTableKind(kind)) {
        detail::paintTableShape(ctx, kind);
    } else if (isSecondaryKind(kind)) {
        detail::paintSecondaryShape(ctx, kind);
    } else if (isStatusKind(kind)) {
        detail::paintStatusShape(ctx, kind, look);
    } else {
        detail::paintPrimaryShape(ctx, kind, look);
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
           kind == SymbolKindIrradiance;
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
    default:
        look.gaugeHasValue = false;
        break;
    }
    return look;
}

bool SymbolRenderer::isCatalogMark(SymbolKind kind)
{
    return kind == SymbolKindRemoteLocal || kind == SymbolKindNetStatus ||
           kind == SymbolKindAnalogDisplay || kind == SymbolKindRemoteControl ||
           kind == SymbolKindSetpoint;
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
    // 新能源动态元件：数据无效时写 ***，不铺底块。
    if (isGauge(kind)) {
        detail::paintGauge(painter, kind, rect, look);
        painter->restore();
        return;
    }
    // 全部图元按「红绿黄白」（用户 2026-11-17）：合 / 动作红、分 / 正常绿，检修黄、通讯中断白。
    // 通讯中断在图元下面铺白底、检修（含挂牌）铺黄底，图元照常画在底上（按浅底的墨色），不变灰、
    // 不盖住图元；信号灯和光字牌直接把灯面画成白、黄（faceColor）。通讯中断优先于检修。
    SymbolLook shown = look;
    const bool ownFace = kind == SymbolKindSignalLamp || kind == SymbolKindAnnunciatorPanel ||
                         kind == SymbolKindAnalogDisplay || kind == SymbolKindRemoteControl ||
                         kind == SymbolKindSetpoint || kind == SymbolKindRemoteLocal ||
                         kind == SymbolKindNetStatus || kind == SymbolKindInOut;
    const bool maintenance = state == SymbolState::Maintenance || look.tagged;
    if (ownFace) {
        if (state != SymbolState::CommBreak && maintenance) {
            state = SymbolState::Maintenance;
        }
    } else if (state == SymbolState::CommBreak || maintenance) {
        const QRectF backdrop = statusBackdropRect(kind, rect);
        painter->setPen(Qt::NoPen);
        painter->setBrush(state == SymbolState::CommBreak ? ui::SymbolColors::interruptedBlock()
                                                          : ui::SymbolColors::maintenanceTag());
        painter->drawRoundedRect(backdrop, 3.0, 3.0);
        shown.onDark = false;
        if (state == SymbolState::CommBreak || state == SymbolState::Maintenance) {
            state = SymbolState::Normal;
        }
    }
    shown.tagged = false;
    if (isCatalogMark(kind)) {
        detail::paintCatalogMark(painter, kind, rect, state, shown);
        painter->restore();
        return;
    }
    const SymbolKind base = SymbolKindTable::baseKind(kind);
    if (base != SymbolKindNone && base != kind) {
        // 横向图元：把竖向的图形逆时针转 90° 画进矩形，上端到左边、下端到右边。
        painter->save();
        painter->translate(rect.center());
        painter->rotate(-90.0);
        paintShape(painter, base, state,
                   QRectF(-rect.height() / 2.0, -rect.width() / 2.0, rect.height(), rect.width()), shown);
        painter->restore();
    } else {
        paintShape(painter, kind, state, rect, shown);
    }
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

} // namespace symbols
} // namespace arp
