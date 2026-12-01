#ifndef ARP_CANVAS_SLD_REFRESHER_H
#define ARP_CANVAS_SLD_REFRESHER_H

#include "arp/canvas/export.h"

#include "arp/canvas/chart_painter.h"
#include "arp/canvas/sld_binding.h"
#include "arp/canvas/sld_decision.h"

#include "arp/realtime/live_data_source.h"

#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVector>

#include <functional>

namespace arp {
namespace canvas {

/* 画面刷新器：每个周期对数据源做一次遥信批量读和一次遥测批量读，经决策器得到每个图元的 DisplayState，
 * 只对变化的图元发信号。变位未确认标志读断面的 unacked；确认写确认队列，不在客户端记录。
 * 周期 250–5000 ms，缺省 1000 ms；闪烁相位 500 ms；断链每 2 s 重附着。 */
class ARP_CANVAS_EXPORT SldRefresher : public QObject {
    Q_OBJECT

public:
    explicit SldRefresher(QObject *parent = nullptr);

    /* 数据源不归本类所有，调用方保证其生存期覆盖刷新器。 */
    void setSource(arp::realtime::LiveDataSource *source);
    void setBindings(const QList<ElementBinding> &bindings);
    void setPeriodMs(int periodMs);
    int periodMs() const;
    void setReattach(std::function<bool()> reattach);

    void start();
    void stop();

    /* 立即刷新一次。nowMs 由调用方给出，便于自检；周期定时器使用当前时间。 */
    void refreshAt(qint64 nowMs);

    /* 确认图元的变位：把它的遥信点写入确认队列（合位点与分位点都确认）。
     * 返回是否全部排队成功；成功后下一次刷新看到断面的 unacked 已被 scada 清掉。 */
    bool confirmChange(const QString &elementId, const QString &person);

    bool flashPhase() const;
    bool connected() const;
    DisplayState stateOf(const QString &elementId) const;
    /* 图元的绑定（读哪些点）；图元没有绑定时返回 false。 */
    bool bindingOf(const QString &elementId, ElementBinding *binding) const;
    /* 绑到这个点的图元，按画面里的次序（历史查询双击事件时定位用）。digital 为真时找遥信（分合点、
     * 挂牌点、隐藏关联点），否则找遥测。 */
    QStringList elementsOfPoint(bool digital, qint64 pointId) const;
    /* 最近一次刷新读到的遥信、遥测（悬停信息卡用）。点不在断面里、没读过或断链时返回 false。 */
    bool lastDigital(qint64 signalId, arp::realtime::LivePoint *point) const;
    bool lastAnalog(qint64 signalId, arp::realtime::LivePoint *point) const;
    int bindingCount() const;
    /* 本画面通讯中断（断链、品质无效、过期）的点数（遥信、遥测各按点号去重）和通讯中断的图元，
     * 图元按画面里的次序，画面上的「定位」依次跳过去。 */
    int interruptedPointCount() const;
    QStringList interruptedElements() const;

signals:
    void stateChanged(const arp::canvas::DisplayState &state);
    /* 实时曲线每个周期取一次样后发出：各条曲线的样点（横坐标是横轴刻度值，右端 endMs），
     * 接 WiringScene::applyChartSeries。 */
    void chartSampled(const QString &elementId, const QList<arp::canvas::ChartSeries> &series,
                      qint64 endMs);
    void flashPhaseChanged(bool phase);
    void connectionChanged(bool connected);
    /* 中断的点数或图元变了。 */
    void interruptionChanged(int points, const QStringList &elements);

private slots:
    void onCycle();
    void onFlash();
    void onReattach();

private:
    void collectIds();
    void readPoints(bool connected);
    DisplayState decideOne(const ElementBinding &binding, bool connected) const;
    void sampleChart(const ElementBinding &binding, qint64 nowMs, bool connected);
    DisplayState decideBound(const ElementBinding &binding, bool connected) const;
    void decideTable(const ElementBinding &binding, bool connected, DisplayState *state) const;
    int netStateOf(qint64 pointId, bool connected) const;
    QString gaugeText(qint64 pointId, const QString &unit, const ElementBinding &binding,
                      bool connected, bool *hasValue, double *value, bool *trusted) const;
    int manualOf(const ElementBinding &binding) const;
    bool digitalPoint(qint64 id, arp::realtime::LivePoint *point, bool *present) const;
    int countInterruptedPoints(bool connected) const;

    arp::realtime::LiveDataSource *m_source;
    QList<ElementBinding> m_bindings;
    QVector<qint64> m_digitalIds;
    QVector<qint64> m_analogIds;
    QHash<qint64, arp::realtime::LivePoint> m_digital;
    QHash<qint64, bool> m_digitalFound;
    QHash<qint64, arp::realtime::LivePoint> m_analog;
    QHash<qint64, bool> m_analogFound;
    QHash<QString, DisplayState> m_last;
    // 实时曲线的样点：横坐标是取样时刻（毫秒），发出去时换成横轴刻度值。
    QHash<QString, QList<ChartSeries> > m_chartSamples;
    int m_interruptedPoints;
    QStringList m_interruptedElements;
    std::function<bool()> m_reattach;
    int m_periodMs;
    bool m_flashPhase;
    bool m_connected;
    qint64 m_lastNowMs;
    QTimer m_cycleTimer;
    QTimer m_flashTimer;
    QTimer m_reattachTimer;
};

} // namespace canvas
} // namespace arp

#endif
