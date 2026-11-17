#include "arp/canvas/chart_painter.h"

#include <QDate>
#include <QDateTime>
#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QRectF>

#include <cmath>

namespace arp {
namespace canvas {

namespace {

const double kPi = 3.14159265358979323846;
// 刻度最多画这么多格，配错了（刻度很小、范围很大）也不至于卡住。
const int kMaxTicks = 200;
const int kMaxSamplePoints = 400;
// 曲线样式（ChartCurve::style）。
const int kStyleStep = 1;
const int kStyleBar = 2;

struct ChartLayout {
    QFont font;
    QFont titleFont;
    qreal pad = 0.0;
    QRectF title;
    QRectF legend;
    QRectF plot;
    QRectF date;
};

double span(double min, double max) { return max > min ? max - min : 1.0; }

/* 从 min 到 max 按 tick 的刻度值（含两端）。 */
QList<double> ticks(double min, double max, double tick) {
    QList<double> values;
    if (!(tick > 0.0) || !(max > min)) {
        values << min << max;
        return values;
    }
    const int count = qMin(kMaxTicks, static_cast<int>(std::floor((max - min) / tick + 1e-9)));
    for (int i = 0; i <= count; ++i) {
        values << min + tick * i;
    }
    if (max - values.last() > tick * 1e-6) {
        values << max;
    }
    return values;
}

QString yLabel(double value) { return QString::number(value, 'f', 2); }

QString xLabel(const ChartStyle &style, double x, qint64 clockEndMs) {
    if (clockEndMs > 0) {
        const qint64 ms = clockEndMs - static_cast<qint64>((style.xMax - x) * 60000.0);
        return QDateTime::fromMSecsSinceEpoch(ms).toString(QStringLiteral("hh:mm"));
    }
    return QString::number(x, 'g', 6);
}

QColor colorOr(const QColor &color, const QColor &fallback) {
    return color.isValid() ? color : fallback;
}

QColor curveColor(const ChartStyle &style, int index) {
    return colorOr(style.curves.at(index).color, defaultCurveColor(index));
}

qreal legendSquare(const QFontMetricsF &fm) { return fm.height() * 0.7; }

qreal legendEntryWidth(const QFontMetricsF &fm, const QString &name) {
    return legendSquare(fm) + fm.height() * 0.3 + fm.horizontalAdvance(name) + fm.height();
}

/* 图例在上、下时排成几行（宽度放不下就换行）。 */
int legendRows(const ChartStyle &style, const QFontMetricsF &fm, qreal width) {
    int rows = 1;
    qreal x = 0.0;
    for (int i = 0; i < style.curves.size(); ++i) {
        const qreal w = legendEntryWidth(fm, style.curves.at(i).name);
        if (x > 0.0 && x + w > width) {
            ++rows;
            x = 0.0;
        }
        x += w;
    }
    return rows;
}

ChartLayout layoutChart(const QRectF &rect, const ChartStyle &style) {
    ChartLayout l;
    const qreal px = qBound<qreal>(9.0, qMin(rect.height() / 22.0, rect.width() / 36.0), 14.0);
    l.font.setPixelSize(qRound(px));
    l.titleFont = l.font;
    l.titleFont.setPixelSize(qRound(px * 1.3));
    l.titleFont.setBold(true);
    const QFontMetricsF fm(l.font);
    const QFontMetricsF tfm(l.titleFont);
    l.pad = px * 0.6;
    QRectF inner = rect.adjusted(l.pad, l.pad, -l.pad, -l.pad);
    if (style.showTitle && !style.title.isEmpty()) {
        l.title = QRectF(inner.left(), inner.top(), inner.width(), tfm.height());
        inner.setTop(l.title.bottom() + l.pad * 0.5);
    }
    if (style.showLegend && !style.curves.isEmpty()) {
        const qreal line = fm.height() * 1.2;
        if (style.legendPosition == 2 || style.legendPosition == 3) {
            qreal w = 0.0;
            for (int i = 0; i < style.curves.size(); ++i) {
                w = qMax(w, legendEntryWidth(fm, style.curves.at(i).name));
            }
            w = qMin(w, inner.width() * 0.4);
            if (style.legendPosition == 2) {
                l.legend = QRectF(inner.left(), inner.top(), w, inner.height());
                inner.setLeft(l.legend.right() + l.pad);
            } else {
                l.legend = QRectF(inner.right() - w, inner.top(), w, inner.height());
                inner.setRight(l.legend.left() - l.pad);
            }
        } else {
            const qreal h = legendRows(style, fm, inner.width()) * line;
            if (style.legendPosition == 1) {
                l.legend = QRectF(inner.left(), inner.bottom() - h, inner.width(), h);
                inner.setBottom(l.legend.top() - l.pad * 0.5);
            } else {
                l.legend = QRectF(inner.left(), inner.top(), inner.width(), h);
                inner.setTop(l.legend.bottom() + l.pad * 0.5);
            }
        }
    }
    qreal labelWidth = 0.0;
    const QList<double> yTicks = ticks(style.yMin, style.yMax, style.yTick);
    for (int i = 0; i < yTicks.size(); ++i) {
        labelWidth = qMax(labelWidth, fm.horizontalAdvance(yLabel(yTicks.at(i))));
    }
    const qreal xLabelHeight = fm.height() + l.pad * 0.3;
    qreal bottom = xLabelHeight;
    if (style.showDate) {
        bottom += fm.height();
    }
    // 右边留出半个横轴刻度值，最右一个刻度值不出框。
    const qreal right = fm.horizontalAdvance(QStringLiteral("00:00")) / 2.0;
    l.plot = QRectF(inner.left() + labelWidth + l.pad * 0.5, inner.top() + fm.height() * 0.5,
                    inner.width() - labelWidth - l.pad * 0.5 - right,
                    inner.height() - bottom - fm.height() * 0.5);
    if (l.plot.width() < 4.0) {
        l.plot.setWidth(4.0);
    }
    if (l.plot.height() < 4.0) {
        l.plot.setHeight(4.0);
    }
    if (style.showDate) {
        l.date = QRectF(l.plot.left(), l.plot.bottom() + xLabelHeight, l.plot.width(), fm.height());
    }
    return l;
}

qreal mapX(const ChartLayout &l, const ChartStyle &style, double x) {
    return l.plot.left() + (x - style.xMin) / span(style.xMin, style.xMax) * l.plot.width();
}

qreal mapY(const ChartLayout &l, const ChartStyle &style, double y) {
    return l.plot.bottom() - (y - style.yMin) / span(style.yMin, style.yMax) * l.plot.height();
}

/* 刻度值隔几个写一个：相邻两个刻度值之间至少空出一个字宽。 */
int labelStride(qreal tickPixels, qreal labelPixels) {
    if (tickPixels <= 0.0) {
        return 1;
    }
    return qMax(1, static_cast<int>(std::ceil(labelPixels / tickPixels)));
}

void drawRuler(QPainter *painter, const ChartLayout &l, const ChartStyle &style,
               qint64 clockEndMs) {
    const QFontMetricsF fm(l.font);
    const QColor ruler = colorOr(style.rulerColor, QColor(214, 219, 226));
    const QColor text = colorOr(style.textColor, QColor(64, 64, 64));
    painter->setFont(l.font);

    const QList<double> xTicks = ticks(style.xMin, style.xMax, style.xTick);
    const QList<double> yTicks = ticks(style.yMin, style.yMax, style.yTick);
    qreal xLabelWidth = 0.0;
    for (int i = 0; i < xTicks.size(); ++i) {
        xLabelWidth =
            qMax(xLabelWidth, fm.horizontalAdvance(xLabel(style, xTicks.at(i), clockEndMs)));
    }
    const qreal xStep = xTicks.size() > 1 ? l.plot.width() / (xTicks.size() - 1) : l.plot.width();
    const qreal yStep = yTicks.size() > 1 ? l.plot.height() / (yTicks.size() - 1) : l.plot.height();
    const int xStride = labelStride(xStep, xLabelWidth + fm.height() * 0.5);
    const int yStride = labelStride(yStep, fm.height());

    if (style.showRuler) {
        painter->setPen(QPen(ruler, 1.0, Qt::SolidLine, Qt::FlatCap));
        for (int i = 0; i < xTicks.size(); ++i) {
            const qreal x = mapX(l, style, xTicks.at(i));
            painter->drawLine(QPointF(x, l.plot.top()), QPointF(x, l.plot.bottom()));
        }
        for (int i = 0; i < yTicks.size(); ++i) {
            const qreal y = mapY(l, style, yTicks.at(i));
            painter->drawLine(QPointF(l.plot.left(), y), QPointF(l.plot.right(), y));
        }
    }
    painter->setPen(QPen(ruler.darker(140), 1.0));
    painter->setBrush(Qt::NoBrush);
    painter->drawRect(l.plot);

    painter->setPen(text);
    for (int i = 0; i < xTicks.size(); i += xStride) {
        const qreal x = mapX(l, style, xTicks.at(i));
        const QRectF box(x - xLabelWidth, l.plot.bottom() + l.pad * 0.3, xLabelWidth * 2.0,
                         fm.height());
        painter->drawText(box, Qt::AlignHCenter | Qt::AlignTop,
                          xLabel(style, xTicks.at(i), clockEndMs));
    }
    for (int i = 0; i < yTicks.size(); i += yStride) {
        const qreal y = mapY(l, style, yTicks.at(i));
        // 右对齐到纵轴左边，框往左留够宽，字不会被截。
        const qreal room = fm.height() * 20.0;
        const QRectF box(l.plot.left() - l.pad * 0.5 - room, y - fm.height() / 2.0, room,
                         fm.height());
        painter->drawText(box, Qt::AlignRight | Qt::AlignVCenter, yLabel(yTicks.at(i)));
    }
}

void drawBars(QPainter *painter, const ChartLayout &l, const ChartStyle &style,
              const ChartSeries &series, const QColor &color, double scale, int barIndex,
              int barCount) {
    const double tick = style.xTick > 0.0 ? style.xTick : span(style.xMin, style.xMax) / 12.0;
    const qreal slot = tick / span(style.xMin, style.xMax) * l.plot.width();
    const qreal width = qMax<qreal>(1.0, slot * 0.7 / qMax(1, barCount));
    const double base = qBound(style.yMin, 0.0, style.yMax);
    const qreal baseY = mapY(l, style, base);
    painter->setPen(QPen(color.darker(130), 1.0));
    painter->setBrush(color);
    for (int k = 0; k < series.size(); ++k) {
        const double value = series.at(k).y() * scale;
        if (std::isnan(value)) {
            continue;
        }
        const qreal left = mapX(l, style, series.at(k).x()) - slot * 0.35 + width * barIndex;
        const qreal top = mapY(l, style, qBound(style.yMin, value, style.yMax));
        painter->drawRect(
            QRectF(QPointF(left, qMin(top, baseY)), QPointF(left + width, qMax(top, baseY))));
    }
}

void drawLine(QPainter *painter, const ChartLayout &l, const ChartStyle &style,
              const ChartSeries &series, const QColor &color, double scale, bool step) {
    QPainterPath path;
    bool open = false;
    QPointF last;
    for (int k = 0; k < series.size(); ++k) {
        const double value = series.at(k).y() * scale;
        if (std::isnan(value)) {
            open = false;
            continue;
        }
        const QPointF point(mapX(l, style, series.at(k).x()), mapY(l, style, value));
        if (!open) {
            path.moveTo(point);
            open = true;
        } else {
            if (step) {
                path.lineTo(QPointF(point.x(), last.y()));
            }
            path.lineTo(point);
        }
        last = point;
    }
    const qreal width = qMax<qreal>(1.5, l.font.pixelSize() / 7.0);
    painter->setPen(QPen(color, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter->setBrush(Qt::NoBrush);
    painter->drawPath(path);
}

void drawCurves(QPainter *painter, const ChartLayout &l, const ChartStyle &style,
                const QList<ChartSeries> &series) {
    const int count = qMin(style.curves.size(), series.size());
    int barCount = 0;
    for (int i = 0; i < count; ++i) {
        if (style.curves.at(i).style == kStyleBar) {
            ++barCount;
        }
    }
    painter->save();
    painter->setClipRect(l.plot.adjusted(-1.0, -1.0, 1.0, 1.0));
    int barIndex = 0;
    for (int i = 0; i < count; ++i) {
        const ChartCurve &curve = style.curves.at(i);
        const double scale = curve.yScale != 0.0 ? curve.yScale : 1.0;
        if (curve.style == kStyleBar) {
            drawBars(painter, l, style, series.at(i), curveColor(style, i), scale, barIndex++,
                     barCount);
        } else {
            drawLine(painter, l, style, series.at(i), curveColor(style, i), scale,
                     curve.style == kStyleStep);
        }
    }
    painter->restore();
}

void drawLegend(QPainter *painter, const ChartLayout &l, const ChartStyle &style) {
    if (l.legend.isEmpty()) {
        return;
    }
    const QFontMetricsF fm(l.font);
    const qreal line = fm.height() * 1.2;
    const qreal square = legendSquare(fm);
    const bool column = style.legendPosition == 2 || style.legendPosition == 3;
    const QColor text = colorOr(style.textColor, QColor(64, 64, 64));
    painter->setFont(l.font);
    qreal x = l.legend.left();
    qreal y = l.legend.top();
    if (!column) {
        // 只有一行时居中。
        qreal total = 0.0;
        for (int i = 0; i < style.curves.size(); ++i) {
            total += legendEntryWidth(fm, style.curves.at(i).name);
        }
        if (total <= l.legend.width()) {
            x = l.legend.center().x() - total / 2.0;
        }
    }
    for (int i = 0; i < style.curves.size(); ++i) {
        const QString name = style.curves.at(i).name;
        const qreal w = legendEntryWidth(fm, name);
        if (!column && x > l.legend.left() && x + w > l.legend.right()) {
            x = l.legend.left();
            y += line;
        }
        const QRectF box(x, y + (line - square) / 2.0, square, square);
        painter->setPen(Qt::NoPen);
        painter->setBrush(curveColor(style, i));
        painter->drawRect(box);
        painter->setPen(text);
        painter->drawText(QRectF(box.right() + fm.height() * 0.3, y, w, line),
                          Qt::AlignLeft | Qt::AlignVCenter, name);
        if (column) {
            y += line;
        } else {
            x += w;
        }
    }
}

}  // namespace

QRectF chartPlotRect(const QRectF &rect, const ChartStyle &style) {
    return layoutChart(rect, style).plot;
}

void paintChart(QPainter *painter, const QRectF &rect, const ChartStyle &style,
                const QList<ChartSeries> &series, qint64 clockEndMs) {
    if (painter == nullptr || rect.width() < 8.0 || rect.height() < 8.0) {
        return;
    }
    const ChartLayout l = layoutChart(rect, style);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    const QColor ruler = colorOr(style.rulerColor, QColor(214, 219, 226));
    if (style.showBackground) {
        painter->fillRect(rect, colorOr(style.backgroundColor, QColor(255, 255, 255)));
    }
    painter->setPen(QPen(ruler.darker(140), 1.0));
    painter->setBrush(Qt::NoBrush);
    painter->drawRect(rect.adjusted(0.5, 0.5, -0.5, -0.5));
    if (!l.title.isEmpty()) {
        painter->setFont(l.titleFont);
        painter->setPen(colorOr(style.titleColor, QColor(64, 64, 64)));
        painter->drawText(l.title, Qt::AlignCenter, style.title);
    }
    drawRuler(painter, l, style, clockEndMs);
    drawCurves(painter, l, style, series);
    drawLegend(painter, l, style);
    if (!l.date.isEmpty()) {
        const QDate date = clockEndMs > 0 ? QDateTime::fromMSecsSinceEpoch(clockEndMs).date()
                                          : QDate::currentDate();
        painter->setFont(l.font);
        painter->setPen(colorOr(style.textColor, QColor(64, 64, 64)));
        painter->drawText(l.date, Qt::AlignRight | Qt::AlignVCenter,
                          date.toString(QStringLiteral("yyyy-MM-dd")));
    }
    painter->restore();
}

QList<ChartSeries> sampleChartSeries(const ChartStyle &style) {
    QList<ChartSeries> all;
    const double xSpan = span(style.xMin, style.xMax);
    const double ySpan = span(style.yMin, style.yMax);
    const double middle = style.yMin + ySpan * 0.5;
    for (int i = 0; i < style.curves.size(); ++i) {
        const ChartCurve &curve = style.curves.at(i);
        const double scale = curve.yScale != 0.0 ? curve.yScale : 1.0;
        const bool bars = curve.style == kStyleBar;
        double step = bars ? (style.xTick > 0.0 ? style.xTick : xSpan / 12.0) : xSpan / 48.0;
        step = qMax(step, xSpan / kMaxSamplePoints);
        ChartSeries series;
        // 柱形画在两个刻度中间，折线从左端画到右端。
        for (double x = style.xMin + (bars ? step / 2.0 : 0.0); x <= style.xMax + step * 1e-6;
             x += step) {
            const double t = (x - style.xMin) / xSpan;
            const double value = middle +
                                 ySpan * (0.22 * std::sin(2.0 * kPi * (t * 1.4) + i * 0.9) +
                                          0.06 * std::sin(2.0 * kPi * (t * 5.0) + i * 1.7)) -
                                 ySpan * 0.08 * i;
            series.append(QPointF(x, value / scale));
        }
        all.append(series);
    }
    return all;
}

}  // namespace canvas
}  // namespace arp
