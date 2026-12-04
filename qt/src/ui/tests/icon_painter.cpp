#include "icon_painter.h"

#include <QDir>
#include <QLineF>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPointF>
#include <QRectF>
#include <QVector>

#include <cmath>
#include <initializer_list>

namespace arp {
namespace ui {

namespace {

const qreal kGrid = 24.0;
// 24 像素时 1.5 像素；小图不细于 1.25 像素，大图按比例加粗。
const qreal kStrokeAt24 = 1.5;
const qreal kMinStrokePx = 1.25;
const qreal kPi = 3.14159265358979323846;

/* 在 24 格网格上画线框的小工具：坐标都是网格单位，线宽由边长换算。 */
class Sketch {
public:
    Sketch(QPainter *painter, int side) : m_painter(painter) {
        const qreal scale = side / kGrid;
        const qreal strokePx = qMax(kMinStrokePx, side * kStrokeAt24 / kGrid);
        m_painter->setRenderHint(QPainter::Antialiasing, true);
        m_painter->scale(scale, scale);
        QPen pen(kIconInk, strokePx / scale, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        m_painter->setPen(pen);
        m_painter->setBrush(Qt::NoBrush);
    }

    void line(qreal x1, qreal y1, qreal x2, qreal y2) {
        m_painter->drawLine(QLineF(x1, y1, x2, y2));
    }
    void lines(const QVector<QPointF> &points, bool closed = false) {
        if (closed) {
            m_painter->drawPolygon(points.constData(), points.size());
        } else {
            m_painter->drawPolyline(points.constData(), points.size());
        }
    }
    void rect(qreal x, qreal y, qreal w, qreal h, qreal radius = 1.5) {
        m_painter->drawRoundedRect(QRectF(x, y, w, h), radius, radius);
    }
    void circle(qreal cx, qreal cy, qreal r) { m_painter->drawEllipse(QPointF(cx, cy), r, r); }
    void dot(qreal cx, qreal cy, qreal r) {
        m_painter->save();
        m_painter->setPen(Qt::NoPen);
        m_painter->setBrush(kIconInk);
        m_painter->drawEllipse(QPointF(cx, cy), r, r);
        m_painter->restore();
    }
    void path(const QPainterPath &p) { m_painter->drawPath(p); }
    /* 圆弧（角度按 Qt 的习惯：3 点钟方向为 0，逆时针为正），arrow 为真时在终点画箭头。 */
    void arc(qreal cx, qreal cy, qreal r, qreal startDeg, qreal spanDeg, bool arrow) {
        const QRectF box(cx - r, cy - r, r * 2.0, r * 2.0);
        QPainterPath p;
        p.arcMoveTo(box, startDeg);
        p.arcTo(box, startDeg, spanDeg);
        m_painter->drawPath(p);
        if (!arrow) {
            return;
        }
        const qreal end = (startDeg + spanDeg) * kPi / 180.0;
        const QPointF tip(cx + r * std::cos(end), cy - r * std::sin(end));
        // 逆时针走的切线方向是 (-sin, -cos)，顺时针反过来。
        const qreal sign = spanDeg >= 0.0 ? 1.0 : -1.0;
        head(tip, QPointF(-std::sin(end) * sign, -std::cos(end) * sign));
    }
    /* 箭头：尖在 tip，dir 是箭头的走向（单位向量）。 */
    void head(const QPointF &tip, const QPointF &dir, qreal size = 3.2) {
        const QPointF back = tip - dir * size;
        const QPointF side(-dir.y() * size, dir.x() * size);
        lines(QVector<QPointF>() << back + side << tip << back - side);
    }
    void plus(qreal cx, qreal cy, qreal arm) {
        line(cx - arm, cy, cx + arm, cy);
        line(cx, cy - arm, cx, cy + arm);
    }
    void dashed(qreal x1, qreal y1, qreal x2, qreal y2) {
        m_painter->save();
        QPen pen = m_painter->pen();
        pen.setCapStyle(Qt::FlatCap);
        pen.setDashPattern(QVector<qreal>() << 1.4 << 1.2);
        m_painter->setPen(pen);
        m_painter->drawLine(QLineF(x1, y1, x2, y2));
        m_painter->restore();
    }

private:
    QPainter *m_painter;
};

QVector<QPointF> pts(std::initializer_list<qreal> xy) {
    QVector<QPointF> out;
    const qreal *p = xy.begin();
    for (size_t i = 0; i + 1 < xy.size(); i += 2) {
        out.append(QPointF(p[i], p[i + 1]));
    }
    return out;
}

/* 一页纸（右上角折角），点表、新建、文档节点用。 */
void page(Sketch &s, qreal left, qreal top, qreal right, qreal bottom) {
    s.lines(pts({right, top + 4.0, right - 4.0, top, left, top, left, bottom, right, bottom}),
            true);
    s.lines(pts({right - 4.0, top, right - 4.0, top + 4.0, right, top + 4.0}));
}

/* 行操作用的小表：表头一线、两行。 */
void smallTable(Sketch &s) {
    s.rect(3.0, 4.0, 13.0, 9.0, 1.2);
    s.line(3.0, 7.0, 16.0, 7.0);
    s.line(3.0, 10.0, 16.0, 10.0);
}

void magnifier(Sketch &s) {
    s.circle(10.5, 10.5, 6.5);
    s.line(15.3, 15.3, 20.5, 20.5);
}

void tray(Sketch &s) { s.lines(pts({4.0, 14.0, 4.0, 20.0, 20.0, 20.0, 20.0, 14.0})); }

void gear(Sketch &s) {
    QPainterPath p;
    const int teeth = 8;
    for (int i = 0; i < teeth * 4; ++i) {
        // 每个齿四个点：齿根、齿顶、齿顶、齿根。
        const qreal a = (i / 4 + ((i % 4) == 0   ? -0.36
                                  : (i % 4) == 1 ? -0.2
                                  : (i % 4) == 2 ? 0.2
                                                 : 0.36)) *
                        2.0 * kPi / teeth;
        const qreal r = (i % 4 == 0 || i % 4 == 3) ? 6.6 : 9.0;
        const QPointF point(12.0 + r * std::cos(a), 12.0 + r * std::sin(a));
        if (i == 0) {
            p.moveTo(point);
        } else {
            p.lineTo(point);
        }
    }
    p.closeSubpath();
    s.path(p);
    s.circle(12.0, 12.0, 3.0);
}

void draw(Sketch &s, IconKind kind) {
    switch (kind) {
        case IconKind::New:
            s.lines(pts({16.0, 12.5, 16.0, 7.0, 12.0, 3.0, 4.0, 3.0, 4.0, 21.0, 12.5, 21.0}));
            s.lines(pts({12.0, 3.0, 12.0, 7.0, 16.0, 7.0}));
            s.plus(18.0, 18.0, 3.5);
            break;
        case IconKind::Document:
            page(s, 5.0, 3.0, 19.0, 21.0);
            s.line(8.5, 11.0, 15.5, 11.0);
            s.line(8.5, 14.5, 15.5, 14.5);
            s.line(8.5, 18.0, 13.0, 18.0);
            break;
        case IconKind::Open:
            s.lines(pts({3.0, 19.0, 3.0, 5.0, 9.0, 5.0, 11.0, 7.0, 18.5, 7.0, 18.5, 10.5}));
            s.lines(pts({3.0, 19.0, 6.5, 10.5, 21.0, 10.5, 17.5, 19.0}), true);
            break;
        case IconKind::Folder:
            s.lines(pts({3.0, 19.5, 3.0, 5.0, 9.0, 5.0, 11.0, 7.5, 21.0, 7.5, 21.0, 19.5}), true);
            s.line(3.0, 10.5, 21.0, 10.5);
            break;
        case IconKind::Save:
            s.rect(4.0, 4.0, 16.0, 16.0, 2.0);
            s.lines(pts({8.0, 4.0, 8.0, 9.0, 15.0, 9.0, 15.0, 4.0}));
            s.lines(pts({7.5, 20.0, 7.5, 13.5, 16.5, 13.5, 16.5, 20.0}));
            break;
        case IconKind::Undo:
            s.lines(pts({8.5, 5.5, 4.5, 9.5, 8.5, 13.5}));
            s.path([]() -> QPainterPath {
                QPainterPath p(QPointF(4.5, 9.5));
                p.lineTo(14.0, 9.5);
                p.cubicTo(17.5, 9.5, 19.5, 12.0, 19.5, 14.75);
                p.cubicTo(19.5, 17.5, 17.5, 20.0, 14.0, 20.0);
                p.lineTo(9.5, 20.0);
                return p;
            }());
            break;
        case IconKind::Redo:
            s.lines(pts({15.5, 5.5, 19.5, 9.5, 15.5, 13.5}));
            s.path([]() -> QPainterPath {
                QPainterPath p(QPointF(19.5, 9.5));
                p.lineTo(10.0, 9.5);
                p.cubicTo(6.5, 9.5, 4.5, 12.0, 4.5, 14.75);
                p.cubicTo(4.5, 17.5, 6.5, 20.0, 10.0, 20.0);
                p.lineTo(14.5, 20.0);
                return p;
            }());
            break;
        case IconKind::Cut:
            s.circle(7.0, 17.5, 3.0);
            s.circle(17.0, 17.5, 3.0);
            s.line(8.8, 15.1, 16.5, 3.5);
            s.line(15.2, 15.1, 7.5, 3.5);
            break;
        case IconKind::Copy:
            s.rect(8.5, 8.5, 12.0, 12.0, 1.5);
            s.lines(pts({15.5, 8.5, 15.5, 3.5, 3.5, 3.5, 3.5, 15.5, 8.5, 15.5}));
            break;
        case IconKind::Paste:
            s.lines(pts({8.5, 5.0, 5.0, 5.0, 5.0, 21.0, 19.0, 21.0, 19.0, 5.0, 15.5, 5.0}));
            s.rect(8.5, 3.0, 7.0, 4.0, 1.0);
            s.line(8.5, 12.0, 15.5, 12.0);
            s.line(8.5, 16.0, 13.5, 16.0);
            break;
        case IconKind::Delete:
            s.line(4.0, 6.5, 20.0, 6.5);
            s.lines(pts({9.0, 6.5, 9.0, 3.5, 15.0, 3.5, 15.0, 6.5}));
            s.lines(pts({6.0, 6.5, 7.0, 21.0, 17.0, 21.0, 18.0, 6.5}));
            s.line(10.0, 10.5, 10.0, 17.0);
            s.line(14.0, 10.5, 14.0, 17.0);
            break;
        case IconKind::Check:
            s.circle(12.0, 12.0, 9.0);
            s.lines(pts({7.5, 12.5, 10.5, 15.5, 16.5, 9.0}));
            break;
        case IconKind::AlignLeft:
            s.line(4.0, 3.0, 4.0, 21.0);
            s.rect(7.5, 6.0, 12.5, 4.0, 1.0);
            s.rect(7.5, 14.0, 7.5, 4.0, 1.0);
            break;
        case IconKind::AlignRight:
            s.line(20.0, 3.0, 20.0, 21.0);
            s.rect(4.0, 6.0, 12.5, 4.0, 1.0);
            s.rect(9.0, 14.0, 7.5, 4.0, 1.0);
            break;
        case IconKind::AlignTop:
            s.line(3.0, 4.0, 21.0, 4.0);
            s.rect(6.0, 7.5, 4.0, 12.5, 1.0);
            s.rect(14.0, 7.5, 4.0, 7.5, 1.0);
            break;
        case IconKind::AlignBottom:
            s.line(3.0, 20.0, 21.0, 20.0);
            s.rect(6.0, 4.0, 4.0, 12.5, 1.0);
            s.rect(14.0, 9.0, 4.0, 7.5, 1.0);
            break;
        case IconKind::AlignHorizontalCenter:
            s.line(12.0, 3.0, 12.0, 21.0);
            s.rect(5.0, 6.0, 14.0, 4.0, 1.0);
            s.rect(8.0, 14.0, 8.0, 4.0, 1.0);
            break;
        case IconKind::AlignVerticalCenter:
            s.line(3.0, 12.0, 21.0, 12.0);
            s.rect(6.0, 5.0, 4.0, 14.0, 1.0);
            s.rect(14.0, 8.0, 4.0, 8.0, 1.0);
            break;
        case IconKind::DistributeHorizontal:
            s.line(3.5, 4.0, 3.5, 20.0);
            s.line(20.5, 4.0, 20.5, 20.0);
            s.rect(7.0, 8.0, 3.5, 8.0, 1.0);
            s.rect(13.5, 8.0, 3.5, 8.0, 1.0);
            break;
        case IconKind::DistributeVertical:
            s.line(4.0, 3.5, 20.0, 3.5);
            s.line(4.0, 20.5, 20.0, 20.5);
            s.rect(8.0, 7.0, 8.0, 3.5, 1.0);
            s.rect(8.0, 13.5, 8.0, 3.5, 1.0);
            break;
        case IconKind::Rotate:
            s.arc(12.0, 12.5, 7.5, 60.0, 270.0, true);
            break;
        case IconKind::FlipHorizontal:
            s.dashed(12.0, 2.5, 12.0, 21.5);
            s.lines(pts({9.5, 6.0, 3.0, 18.0, 9.5, 18.0}), true);
            s.lines(pts({14.5, 6.0, 21.0, 18.0, 14.5, 18.0}), true);
            break;
        case IconKind::FlipVertical:
            s.dashed(2.5, 12.0, 21.5, 12.0);
            s.lines(pts({6.0, 9.5, 18.0, 3.0, 18.0, 9.5}), true);
            s.lines(pts({6.0, 14.5, 18.0, 21.0, 18.0, 14.5}), true);
            break;
        case IconKind::ZoomIn:
            magnifier(s);
            s.plus(10.5, 10.5, 3.0);
            break;
        case IconKind::ZoomOut:
            magnifier(s);
            s.line(7.5, 10.5, 13.5, 10.5);
            break;
        case IconKind::ZoomFit:
            s.lines(pts({3.0, 8.0, 3.0, 3.0, 8.0, 3.0}));
            s.lines(pts({16.0, 3.0, 21.0, 3.0, 21.0, 8.0}));
            s.lines(pts({21.0, 16.0, 21.0, 21.0, 16.0, 21.0}));
            s.lines(pts({8.0, 21.0, 3.0, 21.0, 3.0, 16.0}));
            s.rect(8.0, 8.0, 8.0, 8.0, 1.0);
            break;
        case IconKind::ZoomActual:
            magnifier(s);
            s.rect(8.5, 8.5, 4.0, 4.0, 0.6);
            break;
        case IconKind::ShapeLine:
            s.line(4.5, 19.5, 19.5, 4.5);
            s.dot(4.5, 19.5, 1.6);
            s.dot(19.5, 4.5, 1.6);
            break;
        case IconKind::ShapePolyline:
            s.lines(pts({3.5, 19.0, 9.0, 8.0, 14.5, 15.5, 20.5, 5.0}));
            break;
        case IconKind::ShapeRect:
            s.rect(4.0, 6.0, 16.0, 12.0, 0.4);
            break;
        case IconKind::ShapeRoundRect:
            s.rect(4.0, 6.0, 16.0, 12.0, 4.0);
            break;
        case IconKind::ShapeEllipse:
            s.path([]() -> QPainterPath {
                QPainterPath p;
                p.addEllipse(QPointF(12.0, 12.0), 8.5, 6.0);
                return p;
            }());
            break;
        case IconKind::ShapeArc:
            s.arc(12.0, 16.0, 8.5, 10.0, 160.0, false);
            break;
        case IconKind::ShapePolygon:
            s.lines(pts({12.0, 3.5, 20.5, 10.0, 17.0, 20.0, 7.0, 20.0, 3.5, 10.0}), true);
            break;
        case IconKind::ShapeText:
            s.line(5.0, 5.0, 19.0, 5.0);
            s.line(5.0, 5.0, 5.0, 7.5);
            s.line(19.0, 5.0, 19.0, 7.5);
            s.line(12.0, 5.0, 12.0, 19.5);
            s.line(9.0, 19.5, 15.0, 19.5);
            break;
        case IconKind::ShapeImage:
            s.rect(3.5, 5.0, 17.0, 14.0, 1.0);
            s.lines(pts({5.5, 17.0, 10.0, 11.0, 13.0, 14.0, 15.5, 11.5, 18.5, 17.0}));
            s.dot(8.5, 8.8, 1.5);
            break;
        case IconKind::ShapeButton:
            s.rect(3.0, 6.5, 18.0, 11.0, 3.0);
            s.lines(pts({10.5, 9.5, 14.0, 12.0, 10.5, 14.5}));
            break;
        case IconKind::ShapeValue:
            s.rect(3.0, 6.0, 18.0, 12.0, 1.0);
            s.rect(6.0, 9.0, 4.2, 6.0, 0.3);
            s.rect(13.5, 9.0, 4.2, 6.0, 0.3);
            s.dot(11.85, 14.6, 0.8);
            break;
        case IconKind::TextBold:
            // 字母 B：一竖加上小下大两个半圆弧。
            s.path([]() -> QPainterPath {
                QPainterPath p(QPointF(7.0, 11.75));
                p.lineTo(7.0, 4.5);
                p.lineTo(12.5, 4.5);
                p.arcTo(QRectF(8.875, 4.5, 7.25, 7.25), 90.0, -180.0);
                p.lineTo(7.0, 11.75);
                p.lineTo(13.5, 11.75);
                p.arcTo(QRectF(9.625, 11.75, 7.75, 7.75), 90.0, -180.0);
                p.lineTo(7.0, 19.5);
                p.closeSubpath();
                return p;
            }());
            break;
        case IconKind::TextItalic:
            // 斜体 I：上下两道短横，中间一道斜线。
            s.line(10.0, 4.5, 18.0, 4.5);
            s.line(6.0, 19.5, 14.0, 19.5);
            s.line(14.5, 4.5, 9.5, 19.5);
            break;
        case IconKind::TextUnderline:
            // 字母 U 加底下一道横线。
            s.path([]() -> QPainterPath {
                QPainterPath p(QPointF(7.0, 4.0));
                p.lineTo(7.0, 10.5);
                p.arcTo(QRectF(7.0, 5.5, 10.0, 10.0), 180.0, 180.0);
                p.lineTo(17.0, 4.0);
                return p;
            }());
            s.line(5.0, 20.0, 19.0, 20.0);
            break;
        case IconKind::Grid:
            s.rect(3.5, 3.5, 17.0, 17.0, 1.5);
            s.line(9.2, 3.5, 9.2, 20.5);
            s.line(14.8, 3.5, 14.8, 20.5);
            s.line(3.5, 9.2, 20.5, 9.2);
            s.line(3.5, 14.8, 20.5, 14.8);
            break;
        case IconKind::Snap:
            s.path([]() -> QPainterPath {
                QPainterPath p(QPointF(4.0, 4.0));
                p.lineTo(4.0, 12.0);
                p.cubicTo(4.0, 17.0, 7.5, 20.5, 12.0, 20.5);
                p.cubicTo(16.5, 20.5, 20.0, 17.0, 20.0, 12.0);
                p.lineTo(20.0, 4.0);
                p.lineTo(15.0, 4.0);
                p.lineTo(15.0, 12.0);
                p.cubicTo(15.0, 14.0, 13.7, 15.5, 12.0, 15.5);
                p.cubicTo(10.3, 15.5, 9.0, 14.0, 9.0, 12.0);
                p.lineTo(9.0, 4.0);
                p.closeSubpath();
                return p;
            }());
            s.line(4.0, 8.0, 9.0, 8.0);
            s.line(15.0, 8.0, 20.0, 8.0);
            break;
        case IconKind::Ruler:
            s.rect(2.5, 8.0, 19.0, 8.0, 1.0);
            s.line(6.0, 8.0, 6.0, 11.0);
            s.line(9.5, 8.0, 9.5, 12.5);
            s.line(13.0, 8.0, 13.0, 11.0);
            s.line(16.5, 8.0, 16.5, 12.5);
            break;
        case IconKind::Preview:
            s.lines(pts({8.0, 5.0, 19.0, 12.0, 8.0, 19.0}), true);
            break;
        case IconKind::AddRow:
            smallTable(s);
            s.plus(18.0, 18.0, 3.5);
            break;
        case IconKind::CopyRow:
            smallTable(s);
            s.rect(16.0, 16.0, 5.5, 5.5, 1.0);
            s.lines(pts({13.5, 19.5, 13.5, 13.5, 19.5, 13.5, 19.5, 16.0}));
            break;
        case IconKind::RemoveRow:
            smallTable(s);
            s.line(14.5, 18.0, 21.5, 18.0);
            break;
        case IconKind::RecordDetail:
            s.rect(4.0, 3.0, 16.0, 18.0, 1.5);
            s.line(8.0, 8.0, 16.0, 8.0);
            s.line(8.0, 12.0, 16.0, 12.0);
            s.line(8.0, 16.0, 13.0, 16.0);
            break;
        case IconKind::Export:
            tray(s);
            s.line(12.0, 15.5, 12.0, 3.5);
            s.lines(pts({8.0, 7.5, 12.0, 3.5, 16.0, 7.5}));
            break;
        case IconKind::Import:
            tray(s);
            s.line(12.0, 3.5, 12.0, 15.5);
            s.lines(pts({8.0, 11.5, 12.0, 15.5, 16.0, 11.5}));
            break;
        case IconKind::Reload:
            s.arc(12.0, 12.0, 8.0, 30.0, 140.0, true);
            s.arc(12.0, 12.0, 8.0, 210.0, 140.0, true);
            break;
        case IconKind::AcknowledgeAll:
            s.lines(pts({2.5, 12.5, 6.5, 16.5, 14.0, 8.0}));
            s.lines(pts({10.5, 16.5, 18.0, 8.0}));
            s.line(12.0, 20.0, 21.5, 20.0);
            break;
        case IconKind::Pause:
            s.rect(6.5, 5.0, 3.5, 14.0, 1.0);
            s.rect(14.0, 5.0, 3.5, 14.0, 1.0);
            break;
        case IconKind::Print:
            s.lines(pts({6.5, 17.0, 3.5, 17.0, 3.5, 8.5, 20.5, 8.5, 20.5, 17.0, 17.5, 17.0}));
            s.lines(pts({7.0, 8.5, 7.0, 3.5, 17.0, 3.5, 17.0, 8.5}));
            s.rect(7.0, 13.5, 10.0, 7.0, 0.8);
            s.dot(17.5, 11.5, 0.9);
            break;
        case IconKind::History:
            s.arc(12.0, 12.0, 8.5, 160.0, -320.0, true);
            s.lines(pts({12.0, 7.5, 12.0, 12.0, 15.0, 14.0}));
            break;
        case IconKind::Settings:
            gear(s);
            break;
        case IconKind::Hide:
            s.path([]() -> QPainterPath {
                QPainterPath p(QPointF(2.5, 12.0));
                p.quadTo(12.0, 3.5, 21.5, 12.0);
                p.quadTo(12.0, 20.5, 2.5, 12.0);
                return p;
            }());
            s.circle(12.0, 12.0, 2.8);
            s.line(4.0, 20.0, 20.0, 4.0);
            break;
        case IconKind::Sort:
            s.line(7.0, 4.0, 7.0, 20.0);
            s.lines(pts({4.0, 17.0, 7.0, 20.0, 10.0, 17.0}));
            s.line(13.0, 6.0, 21.0, 6.0);
            s.line(13.0, 11.0, 19.0, 11.0);
            s.line(13.0, 16.0, 17.0, 16.0);
            break;
        case IconKind::Table:
            s.rect(3.0, 4.0, 18.0, 16.0, 1.5);
            s.line(3.0, 9.0, 21.0, 9.0);
            s.line(3.0, 14.5, 21.0, 14.5);
            s.line(9.0, 9.0, 9.0, 20.0);
            break;
        case IconKind::Diagram:
            // 母线、开关、出线：电力系统的图形语言，单色。
            s.line(3.0, 4.5, 21.0, 4.5);
            s.line(12.0, 4.5, 12.0, 8.0);
            s.rect(9.5, 8.0, 5.0, 7.0, 0.8);
            s.line(12.0, 15.0, 12.0, 20.5);
            s.lines(pts({9.5, 18.0, 12.0, 20.5, 14.5, 18.0}));
            break;
        case IconKind::Alarm:
            s.path([]() -> QPainterPath {
                QPainterPath p(QPointF(6.0, 17.0));
                p.lineTo(6.0, 11.0);
                p.cubicTo(6.0, 7.5, 8.5, 5.0, 12.0, 5.0);
                p.cubicTo(15.5, 5.0, 18.0, 7.5, 18.0, 11.0);
                p.lineTo(18.0, 17.0);
                return p;
            }());
            s.line(4.0, 17.0, 20.0, 17.0);
            s.line(12.0, 3.0, 12.0, 5.0);
            s.path([]() -> QPainterPath {
                QPainterPath p(QPointF(9.8, 19.5));
                p.quadTo(12.0, 21.8, 14.2, 19.5);
                return p;
            }());
            break;
        case IconKind::Monitor:
            s.rect(3.0, 4.0, 18.0, 12.0, 1.5);
            s.line(9.0, 20.0, 15.0, 20.0);
            s.line(12.0, 16.0, 12.0, 20.0);
            s.lines(pts({6.0, 10.5, 8.5, 10.5, 10.0, 7.5, 12.5, 13.0, 14.0, 10.5, 18.0, 10.5}));
            break;
        case IconKind::Studio:
            s.lines(pts({5.0, 19.0, 6.0, 15.0, 16.0, 5.0, 19.0, 8.0, 9.0, 18.0}), true);
            s.line(14.0, 7.0, 17.0, 10.0);
            s.line(13.0, 21.0, 21.0, 21.0);
            break;
        case IconKind::Apps:
            s.rect(4.0, 4.0, 6.5, 6.5, 1.2);
            s.rect(13.5, 4.0, 6.5, 6.5, 1.2);
            s.rect(4.0, 13.5, 6.5, 6.5, 1.2);
            s.rect(13.5, 13.5, 6.5, 6.5, 1.2);
            break;
        case IconKind::User:
            s.circle(12.0, 8.0, 4.0);
            s.path([]() -> QPainterPath {
                QPainterPath p(QPointF(4.5, 20.5));
                p.cubicTo(4.5, 16.0, 7.5, 14.0, 12.0, 14.0);
                p.cubicTo(16.5, 14.0, 19.5, 16.0, 19.5, 20.5);
                return p;
            }());
            break;
        case IconKind::Power:
            s.arc(12.0, 13.0, 7.5, 120.0, 300.0, false);
            s.line(12.0, 3.0, 12.0, 11.0);
            break;
        case IconKind::Mute:
            s.lines(pts({4.0, 9.5, 8.0, 9.5, 13.0, 5.0, 13.0, 19.0, 8.0, 14.5, 4.0, 14.5}), true);
            s.line(16.0, 9.5, 21.0, 14.5);
            s.line(21.0, 9.5, 16.0, 14.5);
            break;
    }
}

}  // namespace

QImage paintInterfaceIcon(IconKind kind, int side) {
    QImage image(side, side, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    Sketch sketch(&painter, side);
    draw(sketch, kind);
    painter.end();
    return image.convertToFormat(QImage::Format_ARGB32);
}

bool generateInterfaceIcons(const QString &iconsDir, QString *error) {
    const QList<IconKind> kinds = Icons::all();
    const QList<int> sides = Icons::sides();
    for (int k = 0; k < sides.size(); ++k) {
        const QDir dir(QDir(iconsDir).filePath(QString::number(sides.at(k))));
        if (!QDir().mkpath(dir.path())) {
            *error = QStringLiteral("建不了目录 ") + dir.path();
            return false;
        }
        for (int i = 0; i < kinds.size(); ++i) {
            const QString file =
                dir.filePath(Icons::fileName(kinds.at(i)) + QStringLiteral(".png"));
            if (!paintInterfaceIcon(kinds.at(i), sides.at(k)).save(file, "PNG")) {
                *error = QStringLiteral("写不进 ") + file;
                return false;
            }
        }
    }
    return true;
}

}  // namespace ui
}  // namespace arp
