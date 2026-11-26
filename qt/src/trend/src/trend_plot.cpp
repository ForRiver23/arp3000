#include "arp/trend/trend_plot.h"

#include "arp/hisstore/energy_delta.h"
#include "arp/history/history_text.h"
#include "arp/history/sample_data.h"
#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"

#include <QDateTime>
#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>

#include <cmath>

namespace arp {
namespace trend {
namespace {

const qint64 kMinSpanMs = 10000;
const int kDragThreshold = 4;

QColor faded(const QColor &color, int alpha) {
    QColor out = color;
    out.setAlpha(alpha);
    return out;
}

}  // namespace

TrendPlot::TrendPlot(QWidget *parent)
    : QWidget(parent),
      m_from(0),
      m_to(3600000),
      m_style(LineStyle::Step),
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
    setAutoFillBackground(true);
    setBackgroundRole(QPalette::Base);
    setFocusPolicy(Qt::StrongFocus);
    const QFontMetrics metrics(font());
    setMinimumSize(metrics.averageCharWidth() * 40, metrics.height() * 12);
}

void TrendPlot::setCurves(const QList<TrendCurve> &curves) {
    m_curves = curves;
    m_shifted.clear();
    for (int i = 0; i < m_curves.size(); ++i) {
        m_shifted << m_curves.at(i).shiftedPoints();
    }
    rebuildAxes();
    update();
    emit cursorChanged();
}

const QList<TrendCurve> &TrendPlot::curves() const { return m_curves; }

void TrendPlot::setRange(qint64 fromMs, qint64 toMs) {
    m_from = fromMs;
    m_to = qMax(fromMs + 1, toMs);
    rebuildAxes();
    update();
    emit cursorChanged();
}

qint64 TrendPlot::fromMs() const { return m_from; }

qint64 TrendPlot::toMs() const { return m_to; }

void TrendPlot::setLineStyle(LineStyle style) {
    m_style = style;
    update();
}

LineStyle TrendPlot::lineStyle() const { return m_style; }

void TrendPlot::setDrawMode(DrawMode mode) {
    m_mode = mode;
    rebuildAxes();
    update();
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
                if (bar.valid) {
                    low = has ? qMin(low, bar.minimum) : bar.minimum;
                    high = has ? qMax(high, bar.maximum) : bar.maximum;
                    has = true;
                }
            }
        } else {
            const hisstore::HistoryAggregate aggregate =
                hisstore::aggregatePoints(m_shifted.at(i), m_from, m_to, nullptr);
            has = aggregate.hasValue;
            low = aggregate.minValue;
            high = aggregate.maxValue;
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
}

int TrendPlot::axisWidth() const {
    const QFontMetrics metrics(font());
    return metrics.horizontalAdvance(QStringLiteral("-000000.0")) + ui::Metrics::gap();
}

QRect TrendPlot::plotRect() const {
    const QFontMetrics metrics(font());
    const int leftAxes = (m_axes.size() + 1) / 2;
    const int rightAxes = m_axes.size() / 2;
    const int gap = ui::Metrics::gap();
    const int left = qMax(1, leftAxes) * axisWidth() + gap;
    const int right = width() - qMax(1, rightAxes) * axisWidth() - gap;
    const int top = metrics.height() * 2 + metrics.ascent() / 2 + gap;
    const int bottom = height() - metrics.height() * 3;
    return QRect(QPoint(left, top), QPoint(qMax(left + 10, right), qMax(top + 10, bottom)));
}

int TrendPlot::axisOf(int curveIndex) const {
    return curveIndex >= 0 && curveIndex < m_axisOfCurve.size() ? m_axisOfCurve.at(curveIndex) : -1;
}

double TrendPlot::xOf(qint64 timeMs) const {
    const QRect plot = plotRect();
    return plot.left() + static_cast<double>(timeMs - m_from) * plot.width() / (m_to - m_from);
}

qint64 TrendPlot::timeAt(int x) const {
    const QRect plot = plotRect();
    return m_from + static_cast<qint64>(static_cast<double>(x - plot.left()) * (m_to - m_from) /
                                        qMax(1, plot.width()));
}

double TrendPlot::yOf(const Axis &axis, double value) const {
    const QRect plot = plotRect();
    return plot.bottom() - (value - axis.low) * plot.height() / (axis.high - axis.low);
}

void TrendPlot::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QRect plot = plotRect();
    painter.fillRect(rect(), palette().color(QPalette::Base));
    drawAxes(&painter);
    if (m_curves.isEmpty()) {
        painter.setPen(palette().color(QPalette::Disabled, QPalette::Text));
        painter.drawText(plot, Qt::AlignCenter, tr("在左边勾选要看的点"));
        return;
    }
    painter.save();
    painter.setClipRect(plot.adjusted(0, -1, 1, 1));
    drawGaps(&painter);
    for (int i = 0; i < m_curves.size(); ++i) {
        if (m_curves.at(i).visible) {
            drawCurve(&painter, i);
        }
    }
    painter.restore();
    if (m_dragging) {
        painter.setPen(QPen(palette().color(QPalette::Highlight), 1, Qt::DashLine));
        painter.setBrush(faded(palette().color(QPalette::Highlight), 40));
        painter.drawRect(QRect(m_pressAt, m_dragTo).normalized());
    }
    drawCursor(&painter);
}

/* 坐标轴：时间刻度（跨日时第二行写日期）、竖虚网格；各纵轴的刻度、单位，第一条纵轴画横虚网格。 */
void TrendPlot::drawAxes(QPainter *painter) const {
    const QRect plot = plotRect();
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
        const int decimals =
            axis.step >= 1.0 ? 0 : static_cast<int>(std::ceil(-std::log10(axis.step)));
        for (double v = axis.low; v <= axis.high + axis.step * 0.01; v += axis.step) {
            const double y = yOf(axis, v);
            if (a == 0) {
                painter->setPen(gridPen);
                painter->drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
            }
            painter->setPen(color);
            const QString label = QString::number(v, 'f', decimals);
            const int w = metrics.horizontalAdvance(label);
            const double tx = axis.right ? x + ui::Metrics::gap() : x - ui::Metrics::gap() - w;
            painter->drawText(QPointF(tx, y + metrics.ascent() / 2.0), label);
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

/* 断开处的底带：每条曲线一条，叠在绘图区底部。 */
void TrendPlot::drawGaps(QPainter *painter) const {
    const QRect plot = plotRect();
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

void TrendPlot::drawCurve(QPainter *painter, int index) const {
    const TrendCurve &curve = m_curves.at(index);
    const int axisIndex = axisOf(index);
    if (axisIndex < 0) {
        return;
    }
    const Axis &axis = m_axes.at(axisIndex);
    QPen pen(curve.color, 1.8, curve.penStyle, Qt::RoundCap, Qt::RoundJoin);
    painter->setPen(pen);
    painter->setBrush(Qt::NoBrush);
    if (m_mode == DrawMode::Buckets) {
        for (int b = 0; b < curve.buckets.size(); ++b) {
            const BucketBar &bar = curve.buckets.at(b);
            if (!bar.valid) {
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
        }
        return;
    }
    if (m_mode == DrawMode::Envelope) {
        const QList<EnvelopeColumn> columns =
            envelope(m_shifted.at(index), m_from, m_to, qMax(1, plotRect().width()));
        QPainterPath average;
        bool open = false;
        for (int c = 0; c < columns.size(); ++c) {
            const EnvelopeColumn &column = columns.at(c);
            const double x = plotRect().left() + c + 0.5;
            if (!column.valid) {
                open = false;
                continue;
            }
            painter->setPen(QPen(faded(curve.color, 90), 1));
            painter->drawLine(QPointF(x, yOf(axis, column.minimum)),
                              QPointF(x, yOf(axis, column.maximum)));
            const QPointF at(x, yOf(axis, column.average));
            open ? average.lineTo(at) : average.moveTo(at);
            open = true;
        }
        painter->setPen(pen);
        painter->drawPath(average);
        return;
    }
    const QList<QList<QPointF> > runs = curveRuns(m_shifted.at(index), m_from, m_to, m_style);
    for (int r = 0; r < runs.size(); ++r) {
        QPainterPath path;
        for (int p = 0; p < runs.at(r).size(); ++p) {
            const QPointF at(xOf(static_cast<qint64>(runs.at(r).at(p).x())),
                             yOf(axis, runs.at(r).at(p).y()));
            p == 0 ? path.moveTo(at) : path.lineTo(at);
        }
        painter->drawPath(path);
    }
    if (curve.isEnergy()) {
        const QList<qint64> resets = resetMarks(index);
        const QFontMetrics metrics(font());
        for (int i = 0; i < resets.size(); ++i) {
            const double x = xOf(resets.at(i));
            painter->setPen(QPen(curve.color, 1, Qt::DashLine));
            painter->drawLine(QPointF(x, plotRect().top()), QPointF(x, plotRect().bottom()));
            painter->setPen(curve.color);
            painter->drawText(QPointF(x + 3, plotRect().top() + metrics.height()), tr("回零"));
        }
    }
}

void TrendPlot::drawCursor(QPainter *painter) const {
    if (!m_hasCursor) {
        return;
    }
    const QRect plot = plotRect();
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

/* 游标处各条显示的曲线的读数：不晚于游标的最后一个点；分段统计时是所在段的平均。 */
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
            reading.found = found && point.value == point.value;
            reading.value = point.value;
            reading.good = found && hisstore::isGoodPoint(point);
            reading.quality = found ? history::qualityText(point.quality, point.value)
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
    const QRect plot = plotRect();
    if (m_panning) {
        const qint64 shift = timeAt(m_pressAt.x()) - timeAt(event->pos().x());
        m_from = m_panFrom + shift;
        m_to = m_panTo + shift;
        update();
        return;
    }
    if ((event->buttons() & Qt::LeftButton) && m_interactive &&
        (event->pos() - m_pressAt).manhattanLength() > kDragThreshold) {
        m_dragging = true;
        m_dragTo = event->pos();
        update();
        return;
    }
    if (!m_fixed && plot.contains(event->pos())) {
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
    } else if (plotRect().contains(event->pos())) {
        setCursorAt(timeAt(event->pos().x()), true);
    }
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
