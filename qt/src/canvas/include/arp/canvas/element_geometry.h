#ifndef ARP_CANVAS_ELEMENT_GEOMETRY_H
#define ARP_CANVAS_ELEMENT_GEOMETRY_H

#include "arp/canvas/export.h"

#include <QPointF>
#include <QRectF>
#include <QTransform>
#include <QVector>

namespace arp {
namespace canvas {

struct CanvasElement;

/*
 * 图元的摆放几何：编辑画面、运行画面画图元和按画面数据算端子位置（电压识别、线条吸附）都走这里，
 * 画出来的位置和算出来的位置一致。原先编辑场景、运行场景、电压识别各有一份同样的变换。
 */

/* 本体 rect 绕中心旋转 rotation 度、翻转、按 sx、sy 缩放的变换，不含图元位置 (x, y)。 */
ARP_CANVAS_EXPORT QTransform elementOrientation(const QRectF &rect, qreal rotation, bool flipX, bool flipY,
                              qreal sx = 1.0, qreal sy = 1.0);
/* 按图元的旋转、翻转摆本体；scaled 为真时再按图元的宽高相对本体缩放（宽或高为 0 的方向不缩放）。 */
ARP_CANVAS_EXPORT QTransform elementTransform(const CanvasElement &element, const QRectF &rect, bool scaled = true);
/* 图元库图元的本体：图元库里的尺寸（未知种类 48×48），母线这类扁长图元按 length 拉长。 */
ARP_CANVAS_EXPORT QRectF symbolBodyRect(const CanvasElement &element);
/* 图元的端子在画面上的位置（SymbolKindInfo::terminals 的次序）；基本图形和没有端子的图元为空。 */
ARP_CANVAS_EXPORT QVector<QPointF> elementTerminals(const CanvasElement &element);

}  // namespace canvas
}  // namespace arp

#endif
