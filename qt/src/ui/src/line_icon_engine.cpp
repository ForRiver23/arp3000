#include "line_icon_engine.h"

#include "line_glyphs.h"

#include <QGuiApplication>
#include <QLineF>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPen>
#include <QPixmap>

namespace arp {
namespace ui {

namespace {

const qreal kGrid = 24.0;
// 同界面图标：24 像素时 1.5 像素，小图不细于 1.25 像素。
const qreal kStrokeAt24 = 1.5;
const qreal kMinStrokePx = 1.25;

/* 在 24 格网格上画实心小圆点（叹号、i、问号的点）。 */
void dot(QPainter *painter, const QColor &color, qreal cx, qreal cy) {
    painter->save();
    painter->setPen(Qt::NoPen);
    painter->setBrush(color);
    painter->drawEllipse(QPointF(cx, cy), 1.15, 1.15);
    painter->restore();
}

void chevron(QPainter *painter, Qt::ArrowType direction, const QPointF &center) {
    // 网格上半宽 5.5、高 3（同 drawChevron 的比例），线宽沿用画笔。
    const qreal half = 5.5;
    const qreal rise = half * 0.55;
    QPainterPath path;
    switch (direction) {
        case Qt::UpArrow:
            path.moveTo(center + QPointF(-half, rise));
            path.lineTo(center + QPointF(0, -rise));
            path.lineTo(center + QPointF(half, rise));
            break;
        case Qt::LeftArrow:
            path.moveTo(center + QPointF(rise, -half));
            path.lineTo(center + QPointF(-rise, 0));
            path.lineTo(center + QPointF(rise, half));
            break;
        case Qt::RightArrow:
            path.moveTo(center + QPointF(-rise, -half));
            path.lineTo(center + QPointF(rise, 0));
            path.lineTo(center + QPointF(-rise, half));
            break;
        default:
            path.moveTo(center + QPointF(-half, -rise));
            path.lineTo(center + QPointF(0, rise));
            path.lineTo(center + QPointF(half, -rise));
            break;
    }
    painter->drawPath(path);
}

void drawGlyph(QPainter *painter, LineIconEngine::Glyph glyph, const QColor &color) {
    typedef LineIconEngine::Glyph Glyph;
    switch (glyph) {
        case Glyph::Close:
            painter->drawLine(QLineF(7, 7, 17, 17));
            painter->drawLine(QLineF(7, 17, 17, 7));
            break;
        case Glyph::Float: {
            // 前面一个完整方框，后面一个只露出上边和右边。
            painter->drawRect(QRectF(5, 9, 10, 10));
            QPainterPath back;
            back.moveTo(9, 9);
            back.lineTo(9, 5);
            back.lineTo(19, 5);
            back.lineTo(19, 15);
            back.lineTo(15, 15);
            painter->drawPath(back);
            break;
        }
        case Glyph::Warning: {
            QPainterPath triangle;
            triangle.moveTo(12, 3.5);
            triangle.lineTo(21.5, 20);
            triangle.lineTo(2.5, 20);
            triangle.closeSubpath();
            painter->drawPath(triangle);
            painter->drawLine(QLineF(12, 9.5, 12, 13.5));
            dot(painter, color, 12, 16.8);
            break;
        }
        case Glyph::Information:
            painter->drawEllipse(QPointF(12, 12), 9, 9);
            dot(painter, color, 12, 7.8);
            painter->drawLine(QLineF(12, 11, 12, 16.5));
            break;
        case Glyph::Question: {
            painter->drawEllipse(QPointF(12, 12), 9, 9);
            QPainterPath hook;
            hook.moveTo(9.4, 9.6);
            hook.cubicTo(9.4, 7.9, 10.6, 6.9, 12, 6.9);
            hook.cubicTo(13.5, 6.9, 14.7, 7.9, 14.7, 9.3);
            hook.cubicTo(14.7, 11.2, 12, 11.4, 12, 13.6);
            painter->drawPath(hook);
            dot(painter, color, 12, 16.8);
            break;
        }
        case Glyph::Critical:
            painter->drawEllipse(QPointF(12, 12), 9, 9);
            painter->drawLine(QLineF(8.8, 8.8, 15.2, 15.2));
            painter->drawLine(QLineF(8.8, 15.2, 15.2, 8.8));
            break;
        case Glyph::ArrowLeft:
            chevron(painter, Qt::LeftArrow, QPointF(12, 12));
            break;
        case Glyph::ArrowRight:
            chevron(painter, Qt::RightArrow, QPointF(12, 12));
            break;
        case Glyph::ArrowUp:
            chevron(painter, Qt::UpArrow, QPointF(12, 12));
            break;
        case Glyph::ArrowDown:
            chevron(painter, Qt::DownArrow, QPointF(12, 12));
            break;
        case Glyph::MoreHorizontal:
            chevron(painter, Qt::RightArrow, QPointF(8.5, 12));
            chevron(painter, Qt::RightArrow, QPointF(15.5, 12));
            break;
        case Glyph::MoreVertical:
            chevron(painter, Qt::DownArrow, QPointF(12, 8.5));
            chevron(painter, Qt::DownArrow, QPointF(12, 15.5));
            break;
    }
}

}  // namespace

LineIconEngine::LineIconEngine(Glyph glyph) : m_glyph(glyph) {}

void LineIconEngine::paint(QPainter *painter, const QRect &rect, QIcon::Mode mode,
                           QIcon::State state) {
    Q_UNUSED(state);
    const qreal side = qMin(rect.width(), rect.height());
    if (side <= 0) {
        return;
    }
    // 禁用的取调色板的禁用字色，其余一律是界面图标的墨色。
    const QColor color = mode == QIcon::Disabled
                             ? QGuiApplication::palette().color(QPalette::Disabled, QPalette::Text)
                             : glyphInk();
    // 线宽按画到设备上的像素边长算（高分屏下 16 的图实际是 24 像素），再换回网格单位。
    const qreal scale = side / kGrid;
    const qreal deviceScale = qMax(1.0, toDevice(painter).m11());
    const qreal stroke = qMax(kMinStrokePx, side * deviceScale * kStrokeAt24 / kGrid);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->translate(QRectF(rect).center() - QPointF(side / 2.0, side / 2.0));
    painter->scale(scale, scale);
    painter->setPen(
        QPen(color, stroke / (scale * deviceScale), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter->setBrush(Qt::NoBrush);
    drawGlyph(painter, m_glyph, color);
    painter->restore();
}

QPixmap LineIconEngine::pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) {
    // QIconEngine 缺省的 pixmap 不清底，这里先铺透明。
    QPixmap pixmap(size);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    paint(&painter, QRect(QPoint(0, 0), size), mode, state);
    return pixmap;
}

QIconEngine *LineIconEngine::clone() const { return new LineIconEngine(m_glyph); }

QIcon LineIconEngine::icon(Glyph glyph) { return QIcon(new LineIconEngine(glyph)); }

}  // namespace ui
}  // namespace arp
