#ifndef ARP_SYMBOLS_SYMBOL_SHAPES_H
#define ARP_SYMBOLS_SYMBOL_SHAPES_H

#include "arp/symbols/symbol_kind.h"
#include "arp/symbols/symbol_renderer.h"
#include "symbol_shape_context.h"

#include <QRectF>

class QPainter;

namespace arp {
namespace symbols {
namespace detail {

// 一次设备、新能源、一次补充。voltageKv 只对母线生效。
void paintPrimaryShape(ShapeContext &ctx, SymbolKind kind, const SymbolLook &look);

// 曲线统计与二次目录项。
void paintCurveShape(ShapeContext &ctx, SymbolKind kind);
void paintSecondaryShape(ShapeContext &ctx, SymbolKind kind);

// 目录型标注图元（远方就地、网络状态、遥测显示、遥控、遥调）。直接按矩形画，颜色取墨色。
void paintCatalogMark(QPainter *painter, SymbolKind kind, const QRectF &rect, bool onDark);

} // namespace detail
} // namespace symbols
} // namespace arp

#endif
