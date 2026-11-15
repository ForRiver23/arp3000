#ifndef ARP_TREND_TREND_PLOT_H
#define ARP_TREND_TREND_PLOT_H

#include "arp/trend/curve_geometry.h"
#include "arp/trend/trend_curve.h"

#include <QList>
#include <QPoint>
#include <QRect>
#include <QStringList>
#include <QWidget>

namespace arp {
namespace trend {

/*
 * 曲线绘图区（docs/ui/curve-query.md 第 4 节）。一条时间轴；纵轴按单位分，同单位共用一条，
 * 第一条在左、第二条在右，再多时左右轮流往外排。断开处不连线，下方画浅灰底带；遥脉回零或换表的时刻
 * 画一条虚线并标「回零」。游标随鼠标走，单击固定、再单击取消；滚轮以鼠标处为中心缩放时间轴，左键拖框
 * 放大，中键拖动平移，缩放平移后发 rangeRequested 由窗口重读。
 */
class TrendPlot : public QWidget {
    Q_OBJECT

public:
    struct Axis {
        QString unit;
        double low = 0.0;
        double high = 1.0;
        double step = 1.0;
        bool right = false;
        int slot = 0;
    };

    explicit TrendPlot(QWidget *parent = nullptr);

    void setCurves(const QList<TrendCurve> &curves);
    const QList<TrendCurve> &curves() const;
    void setRange(qint64 fromMs, qint64 toMs);
    qint64 fromMs() const;
    qint64 toMs() const;
    void setLineStyle(LineStyle style);
    LineStyle lineStyle() const;
    void setDrawMode(DrawMode mode);
    DrawMode drawMode() const;
    /* 实时滚动时不让缩放、平移。 */
    void setInteractive(bool interactive);

    void setCursorAt(qint64 timeMs, bool fixed);
    void clearCursor();
    bool hasCursor() const;
    bool cursorFixed() const;
    qint64 cursorMs() const;
    QList<Reading> readings() const;

    QList<Axis> axes() const;
    /* 自检用：第 index 条曲线画了几段（断开处分段）、回零标记的时刻。 */
    int runCount(int index) const;
    QList<qint64> resetMarks(int index) const;
    /* 以 centerMs 为中心把时间轴缩放 factor 倍（小于 1 放大），发 rangeRequested。 */
    void zoomAt(qint64 centerMs, double factor);

signals:
    void rangeRequested(qint64 fromMs, qint64 toMs);
    void cursorChanged();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    void rebuildAxes();
    QRect plotRect() const;
    int axisWidth() const;
    int axisOf(int curveIndex) const;
    double xOf(qint64 timeMs) const;
    qint64 timeAt(int x) const;
    double yOf(const Axis &axis, double value) const;
    void drawAxes(QPainter *painter) const;
    void drawCurve(QPainter *painter, int index) const;
    void drawGaps(QPainter *painter) const;
    void drawCursor(QPainter *painter) const;

    QList<TrendCurve> m_curves;
    QList<QList<hisstore::HistoryPoint> > m_shifted;
    QList<Axis> m_axes;
    QList<int> m_axisOfCurve;
    qint64 m_from;
    qint64 m_to;
    LineStyle m_style;
    DrawMode m_mode;
    bool m_interactive;
    bool m_hasCursor;
    bool m_fixed;
    qint64 m_cursor;
    bool m_dragging;
    bool m_panning;
    QPoint m_pressAt;
    QPoint m_dragTo;
    qint64 m_panFrom;
    qint64 m_panTo;
};

}  // namespace trend
}  // namespace arp

#endif
