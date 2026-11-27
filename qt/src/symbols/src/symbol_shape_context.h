#ifndef ARP_SYMBOLS_SYMBOL_SHAPE_CONTEXT_H
#define ARP_SYMBOLS_SYMBOL_SHAPE_CONTEXT_H

#include "arp/symbols/symbol_kind.h"

#include <QColor>
#include <QPainter>
#include <QPointF>
#include <QRectF>
#include <QVector>

namespace arp {
namespace symbols {
namespace detail {

// 图形绘制环境。设计坐标取 0 到 100，映射到图元矩形；所有图形都经这里换算，不直接写像素。
// 颜色只从 arp_ui 的 SymbolColors 与 StatusColors 取。
class ShapeContext
{
public:
    // lineColor、lowSideColor 是电压色，无效时退回墨色。lowSideColor 只给跨电压的设备（变压器低压侧）用。
    ShapeContext(QPainter *painter,
                 const QRectF &rect,
                 SymbolState state,
                 bool onDark,
                 const QColor &lineColor = QColor(),
                 const QColor &lowSideColor = QColor());

    QPainter *painter() const { return m_painter; }
    const QRectF &rect() const { return m_rect; }
    SymbolState state() const { return m_state; }
    bool onDark() const { return m_onDark; }
    qreal weight() const { return m_weight; }
    bool blinkAlt() const { return m_blinkAlt; }
    void setBlinkAlt(bool alt) { m_blinkAlt = alt; }

    // 墨色：有电压色时取电压色；通讯中断时换成灰色。检修不改颜色，只叠挂牌。
    QColor ink() const;
    // 低压侧墨色，规则同 ink()。
    QColor lowSideInk() const;
    // 接地符号（三道横线）的墨色：黑底白、浅底深色，不跟电压色（用户 2026-11-17「接地应该为白色的三根线」）。
    QColor earthInk() const;
    // 位置色：合为红，分为绿，不定为品红；其余状态退回墨色。用于开关的动触头、方块等可动部分。
    QColor position() const;

    // 线宽倍数和线型（图元样式）。只影响线条（line、polyline、cornerPath、circle、rect、arc），
    // 不影响实心填充。
    void setStroke(qreal scale, Qt::PenStyle style);

    QPointF p(qreal x, qreal y) const;
    QRectF box(qreal x, qreal y, qreal w, qreal h) const;

    void line(qreal x1, qreal y1, qreal x2, qreal y2, const QColor &color, qreal scale = 1.0) const;
    void line(qreal x1, qreal y1, qreal x2, qreal y2) const;
    void polyline(const QVector<QPointF> &points, const QColor &color, qreal scale = 1.0) const;
    // 一笔画的折线：拐角尖角相接、两端平头（closed 为真时首尾相接成多边形）。几段拼成的笔画
    // （绕组的 Y、Δ，调压箭头）用它画，线一粗拐角处也不缺口（用户 2026-11-19「变压器图形放大后
    // 不连贯」）。
    void cornerPath(const QVector<QPointF> &points, const QColor &color, qreal scale = 1.0,
                    bool closed = false) const;
    void circle(qreal cx, qreal cy, qreal r, const QColor &color) const;
    void fillCircle(qreal cx, qreal cy, qreal r, const QColor &color) const;
    void rect(qreal x, qreal y, qreal w, qreal h, const QColor &color, qreal scale = 1.0) const;
    void fillRect(qreal x, qreal y, qreal w, qreal h, const QColor &color) const;
    void dashedRect(qreal x, qreal y, qreal w, qreal h, const QColor &color) const;
    // 弧线，角度按 Qt 约定：0 在三点钟方向，正值逆时针。
    void arc(qreal cx, qreal cy, qreal r, qreal startDeg, qreal spanDeg, const QColor &color) const;

private:
    QPainter *m_painter;
    QRectF m_rect;
    SymbolState m_state;
    bool m_onDark;
    QColor m_lineColor;
    QColor m_lowSideColor;
    qreal m_weight;
    qreal m_lineScale;
    Qt::PenStyle m_penStyle;
    bool m_blinkAlt;
};

} // namespace detail
} // namespace symbols
} // namespace arp

#endif
