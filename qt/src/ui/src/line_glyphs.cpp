#include "line_glyphs.h"

#include "arp/ui/palette.h"

#include <QFontMetrics>
#include <QGuiApplication>
#include <QPaintDevice>
#include <QPainter>
#include <QPainterPath>
#include <QPen>

namespace arp {
namespace ui {

QColor glyphInk() { return Palette::iconInkFor(QGuiApplication::palette()); }

qreal glyphPenWidth(const QFontMetrics &metrics) { return qMax(1.25, metrics.height() / 14.0); }

qreal chevronHalfWidth(const QFontMetrics &metrics) { return qMax(3.0, metrics.height() * 0.24); }

int arrowCellWidth(const QFontMetrics &metrics) { return qMax(16, metrics.height()); }

void drawChevron(QPainter *painter, const QRectF &area, Qt::ArrowType direction,
                 const QColor &color, qreal half, qreal pen) {
    // 折角的高是半宽的 0.55 倍（同下拉框原来的箭头），尖朝 direction。
    const qreal rise = half * 0.55;
    const QPointF c = area.center();
    QPainterPath path;
    switch (direction) {
        case Qt::UpArrow:
            path.moveTo(c.x() - half, c.y() + rise);
            path.lineTo(c.x(), c.y() - rise);
            path.lineTo(c.x() + half, c.y() + rise);
            break;
        case Qt::LeftArrow:
            path.moveTo(c.x() + rise, c.y() - half);
            path.lineTo(c.x() - rise, c.y());
            path.lineTo(c.x() + rise, c.y() + half);
            break;
        case Qt::RightArrow:
            path.moveTo(c.x() - rise, c.y() - half);
            path.lineTo(c.x() + rise, c.y());
            path.lineTo(c.x() - rise, c.y() + half);
            break;
        default:
            path.moveTo(c.x() - half, c.y() - rise);
            path.lineTo(c.x(), c.y() + rise);
            path.lineTo(c.x() + half, c.y() - rise);
            break;
    }
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(QPen(color, pen, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter->setBrush(Qt::NoBrush);
    painter->drawPath(path);
    painter->restore();
}

void drawCheckMark(QPainter *painter, const QRectF &box, const QColor &color, qreal pen) {
    const qreal s = qMin(box.width(), box.height());
    const QPointF origin = box.center() - QPointF(s / 2.0, s / 2.0);
    QPainterPath path;
    path.moveTo(origin + QPointF(s * 0.22, s * 0.52));
    path.lineTo(origin + QPointF(s * 0.42, s * 0.72));
    path.lineTo(origin + QPointF(s * 0.78, s * 0.30));
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(QPen(color, pen, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter->setBrush(Qt::NoBrush);
    painter->drawPath(path);
    painter->restore();
}

QTransform toDevice(const QPainter *painter) {
    QTransform device = painter->deviceTransform();
    const qreal ratio = painter->device() != nullptr ? painter->device()->devicePixelRatioF() : 1.0;
    // 有的绘制设备的 deviceTransform 不含高分屏缩放，这时补上。
    if (ratio > 1.0 && qAbs(device.m11() - ratio) > 0.01 && qAbs(device.m11() - 1.0) < 0.01) {
        device = device * QTransform::fromScale(ratio, ratio);
    }
    return device;
}

QRect deviceSquare(const QTransform &device, const QRectF &box, int minSide) {
    const qreal scale = qMax(1.0, device.m11());
    int side = qMax(minSide, qRound(qMin(box.width(), box.height()) * scale));
    side -= side % 2 == 0 ? 1 : 0;
    const QPointF center = device.map(box.center());
    return QRect(qRound(center.x() - side / 2.0), qRound(center.y() - side / 2.0), side, side);
}

void fillDevice(QPainter *painter, const QTransform &logical, const QRect &deviceRect,
                const QColor &color) {
    painter->fillRect(logical.mapRect(QRectF(deviceRect)), color);
}

void drawDeviceFrame(QPainter *painter, const QRect &rect, const QColor &color) {
    const QTransform device = toDevice(painter);
    bool invertible = false;
    const QTransform logical = device.inverted(&invertible);
    if (!invertible || rect.isEmpty()) {
        return;
    }
    const QRectF mapped = device.mapRect(QRectF(rect));
    const QRect r(QPoint(qRound(mapped.left()), qRound(mapped.top())),
                  QPoint(qRound(mapped.right()) - 1, qRound(mapped.bottom()) - 1));
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);
    fillDevice(painter, logical, QRect(r.left(), r.top(), r.width(), 1), color);
    fillDevice(painter, logical, QRect(r.left(), r.bottom(), r.width(), 1), color);
    fillDevice(painter, logical, QRect(r.left(), r.top(), 1, r.height()), color);
    fillDevice(painter, logical, QRect(r.right(), r.top(), 1, r.height()), color);
    painter->restore();
}

}  // namespace ui
}  // namespace arp
