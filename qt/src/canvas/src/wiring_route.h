#ifndef ARP_CANVAS_WIRING_ROUTE_H
#define ARP_CANVAS_WIRING_ROUTE_H

#include <QPointF>
#include <QPolygonF>

namespace arp {
namespace canvas {

// 正交走线。a、b 是两个端子的场景坐标，dirA、dirB 是它们向外的单位方向（轴向）。
// 线先从端子沿外方向伸出一小段，再只走水平和竖直段连到对方端子。
// 两端朝向相对且对齐时直接连一段直线；同向时绕到两端外侧，避免穿过元件本体。
QPolygonF orthogonalRoute(const QPointF &a, const QPointF &dirA, const QPointF &b, const QPointF &dirB);

} // namespace canvas
} // namespace arp

#endif
