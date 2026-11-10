#include "wiring_route.h"

#include <QLineF>
#include <QtGlobal>

namespace arp {
namespace canvas {

namespace {

// 端子外伸的一段，单位与场景相同。
const qreal kStub = 12.0;

// 去掉相邻重复点，避免零长线段。
QPolygonF dedupe(const QPolygonF &points)
{
    QPolygonF out;
    for (int i = 0; i < points.size(); ++i) {
        if (out.isEmpty() || QLineF(out.last(), points.at(i)).length() > 0.01) {
            out.append(points.at(i));
        }
    }
    return out;
}

} // namespace

QPolygonF orthogonalRoute(const QPointF &a, const QPointF &dirA, const QPointF &b, const QPointF &dirB)
{
    QPolygonF pts;
    pts << a;

    const bool aVertical = qAbs(dirA.x()) < 0.5;
    const bool bVertical = qAbs(dirB.x()) < 0.5;
    const bool facing = dirA == -dirB;

    if (facing && aVertical && bVertical && qAbs(a.x() - b.x()) < 0.5) {
        pts << b;
        return dedupe(pts);
    }
    if (facing && !aVertical && !bVertical && qAbs(a.y() - b.y()) < 0.5) {
        pts << b;
        return dedupe(pts);
    }

    const QPointF a1 = a + dirA * kStub;
    const QPointF b1 = b + dirB * kStub;
    pts << a1;
    if (aVertical && bVertical) {
        qreal y = (a1.y() + b1.y()) / 2.0;
        if (dirA.y() > 0 && dirB.y() > 0) {
            y = qMax(a1.y(), b1.y());
        } else if (dirA.y() < 0 && dirB.y() < 0) {
            y = qMin(a1.y(), b1.y());
        }
        pts << QPointF(a1.x(), y) << QPointF(b1.x(), y);
    } else if (!aVertical && !bVertical) {
        qreal x = (a1.x() + b1.x()) / 2.0;
        if (dirA.x() > 0 && dirB.x() > 0) {
            x = qMax(a1.x(), b1.x());
        } else if (dirA.x() < 0 && dirB.x() < 0) {
            x = qMin(a1.x(), b1.x());
        }
        pts << QPointF(x, a1.y()) << QPointF(x, b1.y());
    } else if (aVertical) {
        pts << QPointF(a1.x(), b1.y());
    } else {
        pts << QPointF(b1.x(), a1.y());
    }
    pts << b1 << b;
    return dedupe(pts);
}

} // namespace canvas
} // namespace arp
