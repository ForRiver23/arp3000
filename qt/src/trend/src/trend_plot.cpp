#include "arp/trend/trend_plot.h"

#include "arp/hisstore/energy_delta.h"
#include "arp/history/history_text.h"
#include "arp/history/sample_data.h"
#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"
#include "arp/ui/status_tone.h"

#include <QDateTime>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QStyle>
#include <QStyleOption>
#include <QWheelEvent>

#include <cmath>
#include <limits>

namespace arp {
namespace trend {
namespace {

const qint64 kMinSpanMs = 10000;
const int kDragThreshold = 4;
const int kStrokeChunk = 256;

QColor faded(const QColor &color, int alpha) {
    QColor out = color;
    out.setAlpha(alpha);
    return out;
}

QString valueText(const Reading &reading) {
    if (!reading.found) {
        return QStringLiteral("—");
    }
    const QString number = QString::number(reading.value, 'f', 2);
    return reading.unit.isEmpty() ? number : number + QLatin1Char(' ') + reading.unit;
}

/* 读数卡的三栏宽：名称（太长时从中间省略）、值和单位、品质（只写不正常的）。 */
struct CardColumns {
    int name = 0;
    int value = 0;
    int quality = 0;
};

CardColumns cardColumns(const QFontMetrics &metrics, const QList<Reading> &readings) {
    CardColumns columns;
    const int nameLimit = metrics.averageCharWidth() * 28;
    for (int i = 0; i < readings.size(); ++i) {
        const Reading &reading = readings.at(i);
        columns.name = qMax(columns.name, qMin(nameLimit, metrics.horizontalAdvance(reading.name)));
        columns.value = qMax(columns.value, metrics.horizontalAdvance(valueText(reading)));
        if (!reading.good) {
            columns.quality = qMax(columns.quality, metrics.horizontalAdvance(reading.quality));
        }
    }
    return columns;
}

}  // namespace

TrendPlot::TrendPlot(QWidget *parent)
    : QWidget(parent),
      m_layerValid(false),
      m_vertices(0),
      m_from(0),
      m_to(3600000),
      m_style(LineStyle::Step),
      m_points(PointStyle::None),
      m_mode(DrawMode::Points),
      m_interactive(true),
      m_hasCursor(false),
      m_fixed(false),
      m_cursor(0),
      m_dragging(false),
      m_panning(false),
      m_panFrom(0),
      m_panTo(0) {
    setObjectName(QStringLiteral("trend.plot"));
    setMouseTracking(true);
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setFocusPolicy(Qt::StrongFocus);
    const QFontMetrics metrics(font());
    setMinimumSize(metrics.averageCharWidth() * 40, metrics.height() * 12);
    relayout();
}

void TrendPlot::setCurves(const QList<TrendCurve> &curves) {
    m_curves = curves;
    m_shifted.clear();
    for (int i = 0; i < m_curves.size(); ++i) {
        m_shifted << m_curves.at(i).shiftedPoints();
    }
    rebuildAxes();
    emit cursorChanged();
}

const QList<TrendCurve> &TrendPlot::curves() const { return m_curves; }

void TrendPlot::setRange(qint64 fromMs, qint64 toMs) {
    m_from = fromMs;
    m_to = qMax(fromMs + 1, toMs);
    rebuildAxes();
    emit cursorChanged();
}

qint64 TrendPlot::fromMs() const { return m_from; }

qint64 TrendPlot::toMs() const { return m_to; }

void TrendPlot::setLineStyle(LineStyle style) {
    m_style = style;
    invalidate();
}

LineStyle TrendPlot::lineStyle() const { return m_style; }

void TrendPlot::setPointStyle(PointStyle style) {
    m_points = style;
    invalidate();
}

PointStyle TrendPlot::pointStyle() const { return m_points; }

void TrendPlot::setDrawMode(DrawMode mode) {
    m_mode = mode;
    rebuildAxes();
}

DrawMode TrendPlot::drawMode() const { return m_mode; }

void TrendPlot::setInteractive(bool interactive) { m_interactive = interactive; }

/* 纵轴：按单位分组，只看显示的曲线；范围按区间里的可用值（分段统计时按各段最大最小）。 */
void TrendPlot::rebuildAxes() {
    m_axes.clear();
    m_axisOfCurve.clear();
    QList<double> lows;
    QList<double> highs;
    QList<bool> any;
    for (int i = 0; i < m_curves.size(); ++i) {
        const TrendCurve &curve = m_curves.at(i);
        int axis = -1;
        for (int a = 0; a < m_axes.size() && !curve.unit.isEmpty(); ++a) {
            if (m_axes.at(a).unit == curve.unit) {
                axis = a;
            }
        }
        if (!curve.visible) {
            m_axisOfCurve << axis;
            continue;
        }
        if (axis < 0) {
            Axis created;
            created.unit = curve.unit;
            m_axes << created;
            lows << 0.0;
            highs << 0.0;
            any << false;
            axis = m_axes.size() - 1;
        }
        m_axisOfCurve << axis;
        double low = 0.0;
        double high = 0.0;
        bool has = false;
        if (m_mode == DrawMode::Buckets) {
            for (int b = 0; b < curve.buckets.size(); ++b) {
                const BucketBar &bar = curve.buckets.at(b);
                if (bar.valid && std::isfinite(bar.minimum) && std::isfinite(bar.maximum)) {
                    low = has ? qMin(low, bar.minimum) : bar.minimum;
                    high = has ? qMax(high, bar.maximum) : bar.maximum;
                    has = true;
                }
            }
        } else {
            // 只扫区间里的点（二分找起点），不对整条曲线做统计。
            has = valueRange(m_shifted.at(i), m_from, m_to, &low, &high);
        }
        if (has) {
            lows[axis] = any.at(axis) ? qMin(lows.at(axis), low) : low;
            highs[axis] = any.at(axis) ? qMax(highs.at(axis), high) : high;
            any[axis] = true;
        }
    }
    for (int a = 0; a < m_axes.size(); ++a) {
        Axis &axis = m_axes[a];
        niceRange(any.at(a) ? lows.at(a) : 0.0, any.at(a) ? highs.at(a) : 1.0, &axis.low,
                  &axis.high, &axis.step);
        axis.right = a % 2 == 1;
        axis.slot = a / 2;
    }
    relayout();
    invalidate();
}

int TrendPlot::axisWidth() const {
    const QFontMetrics metrics(font());
    return metrics.horizontalAdvance(QStringLiteral("-000000.0")) + ui::Metrics::gap();
}

/* 坐标框：左右按纵轴条数留出刻度宽，上面留单位和游标时刻，下面留两行刻度文字。字体、大小、纵轴条数
 * 变了才重算（每个点换坐标都要用它，改前每次都重新量字）。 */
void TrendPlot::relayout() {
    const QFontMetrics metrics(font());
    const int leftAxes = (m_axes.size() + 1) / 2;
    const int rightAxes = m_axes.size() / 2;
    const int gap = ui::Metrics::gap();
    const int left = qMax(1, leftAxes) * axisWidth() + gap;
    const int right = width() - qMax(1, rightAxes) * axisWidth() - gap;
    const int top = metrics.height() * 2 + metrics.ascent() / 2 + gap;
    const int bottom = height() - metrics.height() * 3;
    m_area = QRect(QPoint(left, top), QPoint(qMax(left + 10, right), qMax(top + 10, bottom)));
}

void TrendPlot::invalidate() {
    m_layerValid = false;
    update();
}

QRect TrendPlot::plotRect() const { return m_area; }

int TrendPlot::drawnVertices() const { return m_vertices; }

int TrendPlot::axisOf(int curveIndex) const {
    return curveIndex >= 0 && curveIndex < m_axisOfCurve.size() ? m_axisOfCurve.at(curveIndex) : -1;
}

double TrendPlot::xOf(qint64 timeMs) const {
    return m_area.left() + static_cast<double>(timeMs - m_from) * m_area.width() / (m_to - m_from);
}

qint64 TrendPlot::timeAt(int x) const {
    return m_from + static_cast<qint64>(static_cast<double>(x - m_area.left()) * (m_to - m_from) /
                                        qMax(1, m_area.width()));
}

/* 与 pixelRuns 同一个换算（坐标框按浮点算），游标处的圆点正好落在线上。 */
double TrendPlot::yOf(const Axis &axis, double value) const {
    const QRectF area(m_area);
    const double span = axis.high - axis.low;
    if (!std::isfinite(span) || !(span > 0.0)) {
        const double halfSpan = axis.high * 0.5 - axis.low * 0.5;
        if (!std::isfinite(halfSpan) || !(halfSpan > 0.0)) {
            return area.bottom();
        }
        return area.bottom() - ((value * 0.5 - axis.low * 0.5) / halfSpan) * area.height();
    }
    return area.bottom() - (value - axis.low) * area.height() / span;
}

void TrendPlot::paintEvent(QPaintEvent *) {
    const qreal ratio = devicePixelRatioF();
    if (!m_layerValid || m_layer.size() != size() * ratio || m_layer.devicePixelRatioF() != ratio) {
        renderLayer();
    }
    QPainter painter(this);
    painter.drawPixmap(0, 0, m_layer);
    painter.setRenderHint(QPainter::Antialiasing, true);
    if (m_dragging) {
        painter.setPen(QPen(palette().color(QPalette::Highlight), 1, Qt::DashLine));
        painter.setBrush(faded(palette().color(QPalette::Highlight), 40));
        painter.drawRect(QRect(m_pressAt, m_dragTo).normalized());
    }
    drawCursor(&painter);
}

/* 缓存图：坐标轴、底带、曲线。数据、范围、画法、大小、字体或调色板变了才重画。 */
void TrendPlot::renderLayer() {
    const qreal ratio = devicePixelRatioF();
    m_layer = QPixmap(size() * ratio);
    m_layer.setDevicePixelRatio(ratio);
    m_layer.fill(palette().color(QPalette::Base));
    QPainter painter(&m_layer);
    painter.setFont(font());
    painter.setRenderHint(QPainter::Antialiasing, true);
    drawAxes(&painter);
    m_vertices = 0;
    if (m_curves.isEmpty()) {
        painter.setPen(palette().color(QPalette::Disabled, QPalette::Text));
        painter.drawText(m_area, Qt::AlignCenter, tr("在左边勾选要看的点"));
    } else {
        painter.setClipRect(m_area.adjusted(0, -1, 1, 1));
        drawGaps(&painter);
        for (int i = 0; i < m_curves.size(); ++i) {
            if (m_curves.at(i).visible) {
                m_vertices += drawCurve(&painter, i);
            }
        }
    }
    m_layerValid = true;
}

void TrendPlot::resizeEvent(QResizeEvent *event) {
    const int beforeWidth = m_area.width();
    QWidget::resizeEvent(event);
    relayout();
    invalidate();
    if (m_area.width() != beforeWidth && m_area.width() > 0) {
        emit plotWidthChanged(m_area.width());
    }
}

void TrendPlot::changeEvent(QEvent *event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::FontChange || event->type() == QEvent::PaletteChange ||
        event->type() == QEvent::StyleChange) {
        relayout();
        invalidate();
    }
}

/* 时间刻度的间隔：刻度文字不重叠（按字宽量）。 */
qint64 TrendPlot::tickStepMs() const {
    const QFontMetrics metrics(font());
    const qint64 msPerPixel = qMax<qint64>(1, (m_to - m_from) / qMax(1, m_area.width()));
    const int labelWidth =
        metrics.horizontalAdvance(QStringLiteral("00:00:00")) + ui::Metrics::gap() * 3;
    qint64 step = 0;
    timeTicks(m_from, m_to, msPerPixel * labelWidth, &step);
    return step;
}

/* 坐标轴：时间刻度（跨日时第二行写日期）、竖虚网格；各纵轴的刻度、单位，第一条纵轴画横虚网格。 */
void TrendPlot::drawAxes(QPainter *painter) const {
    const QRect plot = m_area;
    const QFontMetrics metrics(font());
    const bool paper = ui::Palette::isPaper(palette());
    const QColor text = palette().color(QPalette::Text);
    const QColor muted = palette().color(QPalette::PlaceholderText);
    const QColor grid = paper ? QColor(228, 233, 241) : palette().color(QPalette::Midlight);
    const QPen gridPen(grid, 1, Qt::DashLine);
    painter->setPen(QPen(palette().color(QPalette::Mid), 1));
    painter->setBrush(Qt::NoBrush);
    painter->drawRect(plot);
    const qint64 msPerPixel = qMax<qint64>(1, (m_to - m_from) / qMax(1, plot.width()));
    const int labelWidth =
        metrics.horizontalAdvance(QStringLiteral("00:00:00")) + ui::Metrics::gap() * 3;
    qint64 step = 0;
    const QList<qint64> ticks = timeTicks(m_from, m_to, msPerPixel * labelWidth, &step);
    QDate lastDate;
    for (int i = 0; i < ticks.size(); ++i) {
        const double x = xOf(ticks.at(i));
        if (x < plot.left() || x > plot.right()) {
            continue;
        }
        painter->setPen(gridPen);
        painter->drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()));
        painter->setPen(muted);
        const QString label = tickLabel(ticks.at(i), step);
        const int w = metrics.horizontalAdvance(label);
        painter->drawText(QPointF(x - w / 2.0, plot.bottom() + metrics.height()), label);
        const QDate date = QDateTime::fromMSecsSinceEpoch(ticks.at(i)).date();
        if (step < 86400000 && date != lastDate) {
            const QString day = date.toString(QStringLiteral("MM-dd"));
            painter->drawText(QPointF(x - metrics.horizontalAdvance(day) / 2.0,
                                      plot.bottom() + metrics.height() * 2),
                              day);
        }
        lastDate = date;
    }
    for (int a = 0; a < m_axes.size(); ++a) {
        const Axis &axis = m_axes.at(a);
        const int x = axis.right ? plot.right() + axis.slot * axisWidth()
                                 : plot.left() - axis.slot * axisWidth();
        QColor color = text;
        for (int c = 0; c < m_curves.size(); ++c) {
            if (axisOf(c) == a && m_curves.at(c).visible) {
                color = m_curves.at(c).color;
                break;
            }
        }
        painter->setPen(QPen(color, 1));
        painter->drawLine(x, plot.top(), x, plot.bottom());
        if (std::isfinite(axis.low) && std::isfinite(axis.high) && std::isfinite(axis.step) &&
            axis.step > 0.0 && axis.high > axis.low) {
            const int decimals =
                axis.step >= 1.0 ? 0
                                 : qBound(0, static_cast<int>(std::ceil(-std::log10(axis.step))), 12);
            const int kMaxAxisTicks = 64;
            const double halfSpan = axis.high * 0.5 - axis.low * 0.5;
            const double rawTicks = (halfSpan / axis.step) * 2.0;
            const int maxTicks =
                std::isfinite(rawTicks) && rawTicks > 0.0
                    ? qMin(kMaxAxisTicks, static_cast<int>(std::floor(rawTicks + 0.01)))
                    : 0;
            const double limit = std::isfinite(axis.high + axis.step * 0.01)
                                     ? axis.high + axis.step * 0.01
                                     : axis.high;
            double prevV = 0.0;
            for (int i = 0; i <= maxTicks; ++i) {
                const double v = axis.low + static_cast<double>(i) * axis.step;
                if (!std::isfinite(v) || v > limit) {
                    break;
                }
                if (i > 0 && !(v > prevV)) {
                    break;
                }
                prevV = v;
                const double y = yOf(axis, v);
                if (!std::isfinite(y)) {
                    continue;
                }
                if (a == 0) {
                    painter->setPen(gridPen);
                    painter->drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
                }
                painter->setPen(color);
                const QString label = QString::number(v == 0.0 ? 0.0 : v, 'f', decimals);
                const int w = metrics.horizontalAdvance(label);
                const double tx = axis.right ? x + ui::Metrics::gap() : x - ui::Metrics::gap() - w;
                painter->drawText(QPointF(tx, y + metrics.ascent() / 2.0), label);
            }
        }
        painter->save();
        QFont unitFont = font();
        unitFont.setBold(true);
        painter->setFont(unitFont);
        const QFontMetrics unitMetrics(unitFont);
        const QString unit = axis.unit.isEmpty() ? tr("无单位") : axis.unit;
        const int w = unitMetrics.horizontalAdvance(unit);
        painter->drawText(QPointF(axis.right ? x + ui::Metrics::gap() : x - ui::Metrics::gap() - w,
                                  plot.top() - metrics.ascent() / 2.0 - metrics.descent() -
                                      ui::Metrics::gap()),
                          unit);
        painter->restore();
    }
}

/* 工作线程预先算好的不可用区间、包络是不是正对着现在的范围。 */
bool TrendPlot::precomputed(const TrendCurve &curve) const {
    return curve.rangeToMs > curve.rangeFromMs && m_from - curve.shiftMs == curve.rangeFromMs &&
           m_to - curve.shiftMs == curve.rangeToMs;
}

/* 断开处的底带：每条曲线一条，叠在绘图区底部。 */
void TrendPlot::drawGaps(QPainter *painter) const {
    const QRect plot = m_area;
    const int band = qMax(3, QFontMetrics(font()).height() / 4);
    const QColor color = palette().color(QPalette::Mid).lighter(130);
    for (int i = 0; i < m_curves.size(); ++i) {
        const TrendCurve &curve = m_curves.at(i);
        if (!curve.visible) {
            continue;
        }
        const int y = plot.bottom() - (i + 1) * band;
        QList<QPair<qint64, qint64> > spans;
        if (m_mode == DrawMode::Buckets) {
            for (int b = 0; b < curve.buckets.size(); ++b) {
                if (!curve.buckets.at(b).valid) {
                    spans << qMakePair(curve.buckets.at(b).startMs + curve.shiftMs,
                                       curve.buckets.at(b).endMs + curve.shiftMs);
                }
            }
        } else if (precomputed(curve)) {
            for (int g = 0; g < curve.gaps.size(); ++g) {
                spans << qMakePair(curve.gaps.at(g).startMs + curve.shiftMs,
                                   curve.gaps.at(g).endMs + curve.shiftMs);
            }
        } else {
            const QList<hisstore::TimeInterval> gaps = curveGaps(m_shifted.at(i), m_from, m_to);
            for (int g = 0; g < gaps.size(); ++g) {
                spans << qMakePair(gaps.at(g).startMs, gaps.at(g).endMs);
            }
        }
        for (int s = 0; s < spans.size(); ++s) {
            const double x1 = xOf(spans.at(s).first);
            const double x2 = xOf(spans.at(s).second);
            painter->fillRect(QRectF(x1, y, qMax(1.0, x2 - x1), band - 1), color);
        }
    }
}

/* 画一条曲线，返回画了几个点。 */
int TrendPlot::drawCurve(QPainter *painter, int index) const {
    const TrendCurve &curve = m_curves.at(index);
    const int axisIndex = axisOf(index);
    if (axisIndex < 0) {
        return 0;
    }
    const Axis &axis = m_axes.at(axisIndex);
    // 线宽 1.5（PlotJuggler 用 1.3）：八条叠在一起也分得清，比原来的 1.8 利落。
    QPen pen(curve.color, 1.5, curve.penStyle, Qt::RoundCap, Qt::RoundJoin);
    painter->setPen(pen);
    painter->setBrush(Qt::NoBrush);
    int vertices = 0;
    if (m_mode == DrawMode::Buckets) {
        for (int b = 0; b < curve.buckets.size(); ++b) {
            const BucketBar &bar = curve.buckets.at(b);
            if (!bar.valid || !std::isfinite(bar.average) || !std::isfinite(bar.minimum) ||
                !std::isfinite(bar.maximum)) {
                continue;
            }
            const double x1 = xOf(bar.startMs + curve.shiftMs);
            const double x2 = xOf(bar.endMs + curve.shiftMs);
            painter->setPen(pen);
            painter->drawLine(QPointF(x1, yOf(axis, bar.average)),
                              QPointF(x2, yOf(axis, bar.average)));
            painter->setPen(QPen(faded(curve.color, 150), 1));
            const double mid = (x1 + x2) / 2.0;
            painter->drawLine(QPointF(mid, yOf(axis, bar.minimum)),
                              QPointF(mid, yOf(axis, bar.maximum)));
            vertices += 4;
        }
        return vertices;
    }
    if (m_mode == DrawMode::Envelope) {
        const int width = qMax(1, m_area.width());
        QList<EnvelopeColumn> columns;
        if (precomputed(curve) && curve.envelope.size() == width) {
            columns = curve.envelope;
        } else if (precomputed(curve) && !curve.envelope.isEmpty()) {
            // 窗口缩放期间先按已有预计算包络 O(width) 重采样绘制，避免在 GUI 线程同步遍历百万原始点；
            // 精确像素列包络由 TrendWindow 防抖后在后台线程异步补算。
            columns.reserve(width);
            const int srcCount = curve.envelope.size();
            for (int c = 0; c < width; ++c) {
                const int lo = (c * srcCount) / width;
                int hi = ((c + 1) * srcCount) / width;
                if (hi <= lo) {
                    hi = qMin(srcCount, lo + 1);
                }
                EnvelopeColumn merged;
                double sum = 0.0;
                int validCount = 0;
                for (int s = lo; s < hi; ++s) {
                    const EnvelopeColumn &src = curve.envelope.at(s);
                    if (!src.valid || !std::isfinite(src.minimum) || !std::isfinite(src.maximum) ||
                        !std::isfinite(src.average)) {
                        continue;
                    }
                    if (validCount == 0) {
                        merged.minimum = src.minimum;
                        merged.maximum = src.maximum;
                    } else {
                        merged.minimum = qMin(merged.minimum, src.minimum);
                        merged.maximum = qMax(merged.maximum, src.maximum);
                    }
                    sum += src.average;
                    ++validCount;
                }
                if (validCount > 0) {
                    merged.valid = true;
                    merged.average = sum / validCount;
                }
                columns.append(merged);
            }
        } else {
            columns = envelope(m_shifted.at(index), m_from, m_to, width);
        }
        QPainterPath average;
        bool open = false;
        painter->setPen(QPen(faded(curve.color, 90), 1));
        for (int c = 0; c < columns.size(); ++c) {
            const EnvelopeColumn &column = columns.at(c);
            const double x = m_area.left() + c + 0.5;
            if (!column.valid || !std::isfinite(column.minimum) || !std::isfinite(column.maximum) ||
                !std::isfinite(column.average)) {
                open = false;
                continue;
            }
            painter->drawLine(QPointF(x, yOf(axis, column.minimum)),
                              QPointF(x, yOf(axis, column.maximum)));
            const QPointF at(x, yOf(axis, column.average));
            open ? average.lineTo(at) : average.moveTo(at);
            open = true;
            vertices += 3;
        }
        painter->setPen(pen);
        painter->drawPath(average);
        return vertices;
    }
    if (m_points != PointStyle::Only) {
        const QList<QPolygonF> runs = pixelRuns(m_shifted.at(index), m_from, m_to, m_style,
                                                QRectF(m_area), axis.low, axis.high);
        // 长折线分成几百个点一截来画（相邻两截共用一个点）：抗锯齿描边一整条上万个点的折线很慢。
        for (int r = 0; r < runs.size(); ++r) {
            const QPolygonF &run = runs.at(r);
            for (int at = 0; at + 1 < run.size() || (at == 0 && run.size() == 1);
                 at += kStrokeChunk) {
                painter->drawPolyline(run.constData() + at,
                                      qMin(kStrokeChunk + 1, run.size() - at));
            }
            vertices += run.size();
        }
    }
    if (m_points != PointStyle::None) {
        const QPolygonF dots =
            pixelPoints(m_shifted.at(index), m_from, m_to, QRectF(m_area), axis.low, axis.high);
        if (m_points == PointStyle::Only) {
            painter->setPen(QPen(curve.color, 3.5, Qt::SolidLine, Qt::RoundCap));
            painter->drawPoints(dots);
            vertices += dots.size();
        } else if (dots.size() * 4 <= m_area.width()) {
            // 线上的点：底色描一圈再点色，压在线上也看得出是点。
            painter->setPen(
                QPen(palette().color(QPalette::Base), 7.0, Qt::SolidLine, Qt::RoundCap));
            painter->drawPoints(dots);
            painter->setPen(QPen(curve.color, 4.5, Qt::SolidLine, Qt::RoundCap));
            painter->drawPoints(dots);
            vertices += dots.size();
        }
    }
    if (curve.isEnergy()) {
        const QList<qint64> resets = resetMarks(index);
        const QFontMetrics metrics(font());
        for (int i = 0; i < resets.size(); ++i) {
            const double x = xOf(resets.at(i));
            painter->setPen(QPen(curve.color, 1, Qt::DashLine));
            painter->drawLine(QPointF(x, m_area.top()), QPointF(x, m_area.bottom()));
            painter->setPen(curve.color);
            painter->drawText(QPointF(x + 3, m_area.top() + metrics.height()), tr("回零"));
        }
    }
    return vertices;
}

/* 游标：竖线、顶上的时刻、各曲线在游标处的圆点和旁边的读数卡。 */
void TrendPlot::drawCursor(QPainter *painter) const {
    if (!m_hasCursor) {
        return;
    }
    const QRect plot = m_area;
    const double x = xOf(m_cursor);
    if (x < plot.left() || x > plot.right()) {
        return;
    }
    const QColor ink = ui::Palette::isPaper(palette()) ? QColor(30, 41, 59)
                                                       : palette().color(QPalette::Text);
    painter->setPen(QPen(ink, m_fixed ? 1.5 : 1.0, m_fixed ? Qt::SolidLine : Qt::DashLine));
    painter->drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()));
    const QFontMetrics metrics(font());
    const QString label =
        QDateTime::fromMSecsSinceEpoch(m_cursor).toString(QStringLiteral("HH:mm:ss"));
    const int w = metrics.horizontalAdvance(label) + ui::Metrics::gap() * 3;
    const int h = metrics.height() + 2;
    const QRectF box(x - w / 2.0, plot.top() - h - 2, w, h);
    painter->setPen(Qt::NoPen);
    painter->setBrush(ink);
    painter->drawRoundedRect(box, 3.0, 3.0);
    painter->setPen(QColor(255, 255, 255));
    painter->drawText(box, Qt::AlignCenter, label);

    // 圆点：曲线在游标处的值，底色描边，压在线上也看得清。
    const QList<Reading> list = readings();
    const double radius = qMax(3.0, metrics.ascent() / 4.0);
    for (int i = 0; i < list.size(); ++i) {
        const Reading &reading = list.at(i);
        const int axisIndex = axisOf(reading.curve);
        if (!reading.found || !reading.good || axisIndex < 0) {
            continue;
        }
        const double y = yOf(m_axes.at(axisIndex), reading.value);
        if (y < plot.top() || y > plot.bottom()) {
            continue;
        }
        painter->setPen(QPen(palette().color(QPalette::Base), 1.5));
        painter->setBrush(reading.color);
        painter->drawEllipse(QPointF(x, y), radius, radius);
    }
    drawCard(painter, list);
}

/*
 * 读数卡的位置和大小：贴着游标放在右边，放不下时放左边，顶到坐标框上沿。第一行是时刻，下面每条显示的
 * 曲线一行：色块、名称、值和单位，品质不正常时再写品质。
 */
QRect TrendPlot::cardRectFor(const QList<Reading> &readings) const {
    if (!m_hasCursor || readings.isEmpty()) {
        return QRect();
    }
    const QFontMetrics metrics(font());
    const int gap = ui::Metrics::gap();
    const CardColumns columns = cardColumns(metrics, readings);
    int width = metrics.ascent() + gap + columns.name + gap * 3 + columns.value;
    if (columns.quality > 0) {
        width += gap * 2 + columns.quality;
    }
    const QString head =
        QDateTime::fromMSecsSinceEpoch(m_cursor).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")) +
        (m_fixed ? QStringLiteral("  ") + tr("已固定") : QString());
    width = qMax(width, metrics.horizontalAdvance(head)) + gap * 4;
    const int height = metrics.height() * (readings.size() + 1) + gap * 5;
    // 左右：游标右边放得下放右边，否则放左边；两边都放不下时放空处多的一边，可以压到纵轴刻度上，
    // 不压游标线。
    const int cursorX = qRound(xOf(m_cursor));
    const int rightRoom = m_area.right() - gap - (cursorX + gap * 3);
    const int leftRoom = (cursorX - gap * 3) - (m_area.left() + gap);
    int left = cursorX + gap * 3;
    if (width > rightRoom && (width <= leftRoom || leftRoom > rightRoom)) {
        left = qMax(0, cursorX - gap * 3 - width);
    }
    // 上下：躲开游标处的圆点（各曲线这一刻的值），圆点大多在上半时放到下面。
    double dots = 0.0;
    int count = 0;
    for (int i = 0; i < readings.size(); ++i) {
        const int axisIndex = axisOf(readings.at(i).curve);
        if (readings.at(i).found && readings.at(i).good && axisIndex >= 0) {
            dots += yOf(m_axes.at(axisIndex), readings.at(i).value);
            ++count;
        }
    }
    int top = m_area.top() + gap * 2;
    if (count > 0 && dots / count < m_area.center().y()) {
        top = qMax(m_area.top(), m_area.bottom() - gap * 2 - height);
    }
    return QRect(left, top, width, height);
}

QRect TrendPlot::cardRect() const { return cardRectFor(readings()); }

void TrendPlot::drawCard(QPainter *painter, const QList<Reading> &readings) const {
    const QRect card = cardRectFor(readings);
    if (card.isEmpty()) {
        return;
    }
    // 底和框同程序里的悬停提示（Style 画 PE_PanelTipLabel）。
    QStyleOptionFrame option;
    option.initFrom(this);
    option.rect = card;
    style()->drawPrimitive(QStyle::PE_PanelTipLabel, &option, painter, this);
    const QFontMetrics metrics(font());
    const int gap = ui::Metrics::gap();
    const QColor text = palette().color(QPalette::ToolTipText);
    const QColor muted = palette().color(QPalette::PlaceholderText);
    const QColor bad = ui::StatusColors::foreground(palette(), ui::StatusTone::CommBreak, true);
    int y = card.top() + gap * 2;
    const int left = card.left() + gap * 2;
    painter->setPen(text);
    const QString time =
        QDateTime::fromMSecsSinceEpoch(m_cursor).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    painter->drawText(QPoint(left, y + metrics.ascent()), time);
    if (m_fixed) {
        painter->setPen(muted);
        painter->drawText(QPoint(left + metrics.horizontalAdvance(time + QStringLiteral("  ")),
                                 y + metrics.ascent()),
                          tr("已固定"));
    }
    y += metrics.height() + gap;
    const CardColumns columns = cardColumns(metrics, readings);
    const int swatch = metrics.ascent();
    const int nameX = left + swatch + gap;
    const int valueRight = nameX + columns.name + gap * 3 + columns.value;
    for (int i = 0; i < readings.size(); ++i) {
        const Reading &reading = readings.at(i);
        const int base = y + metrics.ascent();
        painter->fillRect(
            QRect(left, y + (metrics.height() - swatch) / 2 + 1, swatch - 2, swatch - 2),
            reading.color);
        painter->setPen(text);
        painter->drawText(QPoint(nameX, base),
                          metrics.elidedText(reading.name, Qt::ElideMiddle, columns.name));
        const QString value = valueText(reading);
        painter->drawText(QPoint(valueRight - metrics.horizontalAdvance(value), base), value);
        if (!reading.good) {
            painter->setPen(bad);
            painter->drawText(QPoint(valueRight + gap * 2, base), reading.quality);
        }
        y += metrics.height();
    }
}

void TrendPlot::setCursorAt(qint64 timeMs, bool fixed) {
    m_hasCursor = true;
    m_fixed = fixed;
    m_cursor = timeMs;
    update();
    emit cursorChanged();
}

void TrendPlot::clearCursor() {
    m_hasCursor = false;
    m_fixed = false;
    update();
    emit cursorChanged();
}

bool TrendPlot::hasCursor() const { return m_hasCursor; }

bool TrendPlot::cursorFixed() const { return m_hasCursor && m_fixed; }

qint64 TrendPlot::cursorMs() const { return m_cursor; }

/* 游标处各条显示的曲线的读数：不晚于游标的最后一个点（二分查找）；分段统计时是所在段的平均。 */
QList<Reading> TrendPlot::readings() const {
    QList<Reading> out;
    if (!m_hasCursor) {
        return out;
    }
    for (int i = 0; i < m_curves.size(); ++i) {
        const TrendCurve &curve = m_curves.at(i);
        if (!curve.visible) {
            continue;
        }
        Reading reading;
        reading.curve = i;
        reading.name = curve.name;
        reading.color = curve.color;
        reading.unit = curve.unit;
        reading.atMs = m_cursor - curve.shiftMs;
        if (m_mode == DrawMode::Buckets) {
            for (int b = 0; b < curve.buckets.size(); ++b) {
                const BucketBar &bar = curve.buckets.at(b);
                if (reading.atMs >= bar.startMs && reading.atMs < bar.endMs && bar.valid) {
                    reading.found = true;
                    reading.value = bar.average;
                    reading.good = true;
                }
            }
            reading.quality =
                reading.found ? history::HistoryText::tr("正常") : history::HistoryText::tr("缺数");
        } else {
            bool found = false;
            const hisstore::HistoryPoint point = pointAt(curve.points, reading.atMs, &found);
            const bool finite = std::isfinite(point.value);
            reading.found = found && finite;
            reading.value = point.value;
            reading.good = found && arp::trend::isGoodPoint(point);
            reading.quality =
                found ? history::qualityText(
                            point.quality,
                            finite ? point.value : std::numeric_limits<double>::quiet_NaN())
                      : history::HistoryText::tr("缺数");
        }
        out << reading;
    }
    return out;
}

QList<TrendPlot::Axis> TrendPlot::axes() const { return m_axes; }

int TrendPlot::runCount(int index) const {
    if (index < 0 || index >= m_curves.size()) {
        return 0;
    }
    return curveRuns(m_shifted.at(index), m_from, m_to, m_style).size();
}

QList<qint64> TrendPlot::resetMarks(int index) const {
    if (index < 0 || index >= m_curves.size() || !m_curves.at(index).isEnergy()) {
        return QList<qint64>();
    }
    // 回零或换表的时刻：hisstore 的表底增量给出的回零段，标在回零后的第一个读数上。
    const hisstore::EnergyDelta energy = hisstore::energyDelta(m_shifted.at(index), m_from, m_to);
    QList<qint64> marks;
    for (int i = 0; i < energy.resets.size(); ++i) {
        marks << energy.resets.at(i).afterMs;
    }
    return marks;
}

void TrendPlot::zoomAt(qint64 centerMs, double factor) {
    const qint64 span = qMax<qint64>(kMinSpanMs, static_cast<qint64>((m_to - m_from) * factor));
    const double ratio = static_cast<double>(centerMs - m_from) / qMax<qint64>(1, m_to - m_from);
    const qint64 from = centerMs - static_cast<qint64>(span * ratio);
    emit rangeRequested(from, from + span);
}

/* 显示的曲线里，timeMs 之后（forward）或之前最近的一个数据点；没有时原样返回。 */
qint64 TrendPlot::adjacentPoint(qint64 timeMs, bool forward) const {
    qint64 best = timeMs;
    bool found = false;
    for (int i = 0; i < m_curves.size(); ++i) {
        if (!m_curves.at(i).visible) {
            continue;
        }
        const QList<hisstore::HistoryPoint> &points = m_shifted.at(i);
        const int index = forward ? upperIndex(points, timeMs) : upperIndex(points, timeMs - 1) - 1;
        if (index < 0 || index >= points.size()) {
            continue;
        }
        const qint64 at = points.at(index).timeMs;
        if (!found || (forward ? at < best : at > best)) {
            best = at;
            found = true;
        }
    }
    return best;
}

void TrendPlot::mousePressEvent(QMouseEvent *event) {
    m_pressAt = event->pos();
    m_dragTo = event->pos();
    if (event->button() == Qt::MiddleButton && m_interactive) {
        m_panning = true;
        m_panFrom = m_from;
        m_panTo = m_to;
    }
}

void TrendPlot::mouseMoveEvent(QMouseEvent *event) {
    if (m_panning) {
        const qint64 shift = timeAt(m_pressAt.x()) - timeAt(event->pos().x());
        m_from = m_panFrom + shift;
        m_to = m_panTo + shift;
        invalidate();
        return;
    }
    if ((event->buttons() & Qt::LeftButton) && m_interactive &&
        (event->pos() - m_pressAt).manhattanLength() > kDragThreshold) {
        m_dragging = true;
        m_dragTo = event->pos();
        update();
        return;
    }
    if (!m_fixed && m_area.contains(event->pos())) {
        setCursorAt(timeAt(event->pos().x()), false);
    }
}

void TrendPlot::mouseReleaseEvent(QMouseEvent *event) {
    if (m_panning && event->button() == Qt::MiddleButton) {
        m_panning = false;
        emit rangeRequested(m_from, m_to);
        return;
    }
    if (event->button() != Qt::LeftButton) {
        return;
    }
    if (m_dragging) {
        m_dragging = false;
        const qint64 a = timeAt(qMin(m_pressAt.x(), event->pos().x()));
        const qint64 b = timeAt(qMax(m_pressAt.x(), event->pos().x()));
        update();
        if (b - a >= kMinSpanMs) {
            emit rangeRequested(a, b);
        }
        return;
    }
    if (m_fixed) {
        m_fixed = false;
        setCursorAt(timeAt(event->pos().x()), false);
    } else if (m_area.contains(event->pos())) {
        setCursorAt(timeAt(event->pos().x()), true);
    }
}

void TrendPlot::mouseDoubleClickEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton && m_interactive) {
        emit resetRequested();
    }
}

/* 左右方向键：游标跳到前后一个数据点（Shift：一个刻度）并固定；Esc 取消游标。 */
void TrendPlot::keyPressEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Escape && m_hasCursor) {
        clearCursor();
        return;
    }
    if (event->key() != Qt::Key_Left && event->key() != Qt::Key_Right) {
        QWidget::keyPressEvent(event);
        return;
    }
    const bool forward = event->key() == Qt::Key_Right;
    const qint64 from = m_hasCursor ? m_cursor : (forward ? m_from - 1 : m_to);
    qint64 to = (event->modifiers() & Qt::ShiftModifier)
                    ? from + (forward ? tickStepMs() : -tickStepMs())
                    : adjacentPoint(from, forward);
    to = qBound(m_from, to, m_to - 1);
    setCursorAt(to, true);
}

void TrendPlot::wheelEvent(QWheelEvent *event) {
    if (!m_interactive || event->angleDelta().y() == 0) {
        return;
    }
#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
    const int x = qRound(event->position().x());
#else
    const int x = event->pos().x();
#endif
    zoomAt(timeAt(x), event->angleDelta().y() > 0 ? 0.8 : 1.25);
}

void TrendPlot::leaveEvent(QEvent *) {
    if (!m_fixed && m_hasCursor) {
        clearCursor();
    }
}

}  // namespace trend
}  // namespace arp
