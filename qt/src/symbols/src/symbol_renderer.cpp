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
        detail::paintCatalogMark(painter, kind, rect, look.onDark);
        painter->restore();
        return;
    }
    detail::ShapeContext ctx(painter, rect, state, look.onDark);
    if (isCurveKind(kind)) {
        detail::paintCurveShape(ctx, kind);
    } else if (isSecondaryKind(kind)) {
        detail::paintSecondaryShape(ctx, kind);
    } else {
        detail::paintPrimaryShape(ctx, kind, look.voltageKv);
    }
    if (state == SymbolState::Maintenance && kind != SymbolKindBusbar) {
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

} // namespace symbols
} // namespace arp
