#include "arp/symbols/symbol_renderer.h"

#include "arp/symbols/symbol_kind_info.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/symbol_colors.h"
#include "symbol_shapes.h"
#include "symbol_text.h"

#include <QPainter>

namespace arp {
namespace symbols {

namespace {

bool isCurveKind(SymbolKind kind)
{
    return kind == SymbolKindRealtimeCurve || kind == SymbolKindHistCurve || kind == SymbolKindStatChart;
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

// 检修挂牌：右上角一块小牌。颜色取检修色，牌边用墨色。
void paintMaintenanceTag(detail::ShapeContext &ctx)
{
    const QColor fill = ui::StatusColors::foreground(ui::StatusTone::Maintenance, true);
    ctx.fillRect(74, 2, 24, 16, fill);
    ctx.rect(74, 2, 24, 16, ui::SymbolColors::ink(false));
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
    } else if (isSecondaryKind(kind)) {
        detail::paintSecondaryShape(ctx, kind);
    } else if (isStatusKind(kind)) {
        detail::paintStatusShape(ctx, kind, look);
    } else {
        detail::paintPrimaryShape(ctx, kind, look);
    }
}

} // namespace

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
    if (isCatalogMark(kind)) {
        detail::paintCatalogMark(painter, kind, rect, look.onDark, state);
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
                   QRectF(-rect.height() / 2.0, -rect.width() / 2.0, rect.height(), rect.width()), look);
        painter->restore();
    } else {
        paintShape(painter, kind, state, rect, look);
    }
    if ((state == SymbolState::Maintenance || look.tagged) && kind != SymbolKindBusbar) {
        detail::ShapeContext ctx(painter, rect, state, look.onDark);
        paintMaintenanceTag(ctx);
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
