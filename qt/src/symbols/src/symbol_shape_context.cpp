#include "symbol_shape_context.h"

#include "arp/ui/status_tone.h"
#include "arp/ui/symbol_colors.h"

#include <QBrush>
#include <QPainterPath>
#include <QPen>

namespace arp {
namespace symbols {
namespace detail {

namespace {

QColor toneInk(ui::StatusTone tone, bool onDark)
{
    // 深底取前景色，浅底取背景色，保证两种底色上都看得清。
    return onDark ? ui::StatusColors::foreground(tone, true) : ui::StatusColors::background(tone, true);
}

} // namespace

ShapeContext::ShapeContext(QPainter *painter,
                           const QRectF &rect,
                           SymbolState state,
                           bool onDark,
                           const QColor &lineColor,
                           const QColor &lowSideColor)
    : m_painter(painter),
      m_rect(rect),
      m_state(state),
      m_onDark(onDark),
      m_lineColor(lineColor),
      m_lowSideColor(lowSideColor),
      m_weight(0.0),
      m_lineScale(1.0),
      m_penStyle(Qt::SolidLine)
{
    // 基准线宽：48 及以上的图元一律 2（同连线的缺省线宽，引线桩与连线粗细一致、没有台阶；放大的主变
    // 不变粗），小缩略图按比例变细，最细 1（sld-style 第 4.1 节）。
    m_weight = qBound<qreal>(1.0, qMin(rect.width(), rect.height()) / 24.0, 2.0);
}

QColor ShapeContext::ink() const
{
    if (m_state == SymbolState::CommBreak) {
        return toneInk(ui::StatusTone::CommBreak, m_onDark);
    }
    if (m_lineColor.isValid()) {
        return m_lineColor;
    }
    return ui::SymbolColors::ink(m_onDark);
}

QColor ShapeContext::lowSideInk() const
{
    if (m_state == SymbolState::CommBreak || !m_lowSideColor.isValid()) {
        return ink();
    }
    return m_lowSideColor;
}

QColor ShapeContext::earthInk() const
{
    return ui::SymbolColors::ink(m_onDark);
}

QColor ShapeContext::position() const
{
    switch (m_state) {
    case SymbolState::Closed:
        return ui::SymbolColors::closed();
    case SymbolState::Open:
        return ui::SymbolColors::open();
    case SymbolState::Indeterminate:
        return ui::SymbolColors::indeterminate();
    case SymbolState::CommBreak:
        return ink();
    case SymbolState::Normal:
    case SymbolState::Maintenance:
        break;
    }
    return ink();
}

void ShapeContext::setStroke(qreal scale, Qt::PenStyle style)
{
    m_lineScale = scale > 0.0 ? scale : 1.0;
    m_penStyle = (style >= Qt::SolidLine && style <= Qt::DashDotDotLine) ? style : Qt::SolidLine;
}

QPointF ShapeContext::p(qreal x, qreal y) const
{
    return QPointF(m_rect.left() + m_rect.width() * x / 100.0,
                   m_rect.top() + m_rect.height() * y / 100.0);
}

QRectF ShapeContext::box(qreal x, qreal y, qreal w, qreal h) const
{
    return QRectF(p(x, y), QSizeF(m_rect.width() * w / 100.0, m_rect.height() * h / 100.0));
}

void ShapeContext::line(qreal x1, qreal y1, qreal x2, qreal y2, const QColor &color, qreal scale) const
{
    QPen pen(color, m_weight * scale * m_lineScale, m_penStyle, Qt::FlatCap, Qt::MiterJoin);
    m_painter->setPen(pen);
    m_painter->setBrush(Qt::NoBrush);
    m_painter->drawLine(p(x1, y1), p(x2, y2));
}

void ShapeContext::line(qreal x1, qreal y1, qreal x2, qreal y2) const
{
    line(x1, y1, x2, y2, ink());
}

void ShapeContext::polyline(const QVector<QPointF> &points, const QColor &color, qreal scale) const
{
    if (points.size() < 2) {
        return;
    }
    QPen pen(color, m_weight * scale * m_lineScale, m_penStyle, Qt::RoundCap, Qt::RoundJoin);
    m_painter->setPen(pen);
    m_painter->setBrush(Qt::NoBrush);
    QPainterPath path;
    path.moveTo(p(points.at(0).x(), points.at(0).y()));
    for (int i = 1; i < points.size(); ++i) {
        path.lineTo(p(points.at(i).x(), points.at(i).y()));
    }
    m_painter->drawPath(path);
}

void ShapeContext::cornerPath(const QVector<QPointF> &points, const QColor &color, qreal scale,
                              bool closed) const
{
    if (points.size() < 2) {
        return;
    }
    QPen pen(color, m_weight * scale * m_lineScale, m_penStyle, Qt::FlatCap, Qt::MiterJoin);
    m_painter->setPen(pen);
    m_painter->setBrush(Qt::NoBrush);
    QPainterPath path;
    path.moveTo(p(points.at(0).x(), points.at(0).y()));
    for (int i = 1; i < points.size(); ++i) {
        path.lineTo(p(points.at(i).x(), points.at(i).y()));
    }
    if (closed) {
        path.closeSubpath();
    }
    m_painter->drawPath(path);
}

void ShapeContext::circle(qreal cx, qreal cy, qreal r, const QColor &color) const
{
    QPen pen(color, m_weight * m_lineScale, m_penStyle, Qt::FlatCap, Qt::MiterJoin);
    m_painter->setPen(pen);
    m_painter->setBrush(Qt::NoBrush);
    m_painter->drawEllipse(box(cx - r, cy - r, r * 2.0, r * 2.0));
}

void ShapeContext::fillCircle(qreal cx, qreal cy, qreal r, const QColor &color) const
{
    m_painter->setPen(Qt::NoPen);
    m_painter->setBrush(color);
    m_painter->drawEllipse(box(cx - r, cy - r, r * 2.0, r * 2.0));
}

void ShapeContext::rect(qreal x, qreal y, qreal w, qreal h, const QColor &color, qreal scale) const
{
    QPen pen(color, m_weight * scale * m_lineScale, m_penStyle, Qt::FlatCap, Qt::MiterJoin);
    m_painter->setPen(pen);
    m_painter->setBrush(Qt::NoBrush);
    m_painter->drawRect(box(x, y, w, h));
}

void ShapeContext::fillRect(qreal x, qreal y, qreal w, qreal h, const QColor &color) const
{
    m_painter->setPen(Qt::NoPen);
    m_painter->setBrush(color);
    m_painter->drawRect(box(x, y, w, h));
}

void ShapeContext::dashedRect(qreal x, qreal y, qreal w, qreal h, const QColor &color) const
{
    QPen pen(color, m_weight * m_lineScale, Qt::DashLine, Qt::FlatCap, Qt::MiterJoin);
    m_painter->setPen(pen);
    m_painter->setBrush(Qt::NoBrush);
    m_painter->drawRect(box(x, y, w, h));
}

void ShapeContext::arc(qreal cx, qreal cy, qreal r, qreal startDeg, qreal spanDeg, const QColor &color) const
{
    QPen pen(color, m_weight * m_lineScale, m_penStyle, Qt::FlatCap, Qt::MiterJoin);
    m_painter->setPen(pen);
    m_painter->setBrush(Qt::NoBrush);
    m_painter->drawArc(box(cx - r, cy - r, r * 2.0, r * 2.0), qRound(startDeg * 16.0), qRound(spanDeg * 16.0));
}

} // namespace detail
} // namespace symbols
} // namespace arp
