#include "arp/symbols/symbol_renderer.h"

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
    if (isCurveKind(kind)) {
        detail::paintCurveShape(ctx, kind);
    } else if (isSecondaryKind(kind)) {
        detail::paintSecondaryShape(ctx, kind);
    } else if (isStatusKind(kind)) {
        detail::paintStatusShape(ctx, kind, look);
    } else {
        detail::paintPrimaryShape(ctx, kind, look);
    }
    if ((state == SymbolState::Maintenance || look.tagged) && kind != SymbolKindBusbar) {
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
