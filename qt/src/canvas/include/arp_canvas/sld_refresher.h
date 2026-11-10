#ifndef ARP_CANVAS_SLD_REFRESHER_H
#define ARP_CANVAS_SLD_REFRESHER_H

#include "arp_canvas/sld_binding.h"
#include "arp_canvas/sld_decision.h"

#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QTimer>

#include <functional>

namespace arp {
namespace realtime {
class LiveDataSource;
}

namespace canvas {

/* 画面刷新器：按绑定表从数据源读点，经决策器得到每个图元的 DisplayState，只对变化的图元发信号。
 * 周期 250–5000 ms，缺省 1000 ms；闪烁相位 500 ms；断链每 2 s 尝试重附着。 */
class SldRefresher : public QObject {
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

    /* 确认变位：之后该图元不再闪烁，直到下一次变位。 */
    void confirmChange(const QString &elementId);

    bool flashPhase() const;
    bool connected() const;
    DisplayState stateOf(const QString &elementId) const;
    int bindingCount() const;

signals:
    void stateChanged(const arp::canvas::DisplayState &state);
    void flashPhaseChanged(bool phase);
    void connectionChanged(bool connected);

private slots:
    void onCycle();
    void onFlash();
    void onReattach();

private:
    DisplayState decideOne(const ElementBinding &binding, bool connected, qint64 nowMs);
    DisplayState decideSwitchElement(const ElementBinding &binding, bool connected, qint64 nowMs);
    DisplayState decideIndicatorElement(const ElementBinding &binding, bool connected, qint64 nowMs);
    DisplayState decideTelemetryElement(const ElementBinding &binding, bool connected, qint64 nowMs);

    arp::realtime::LiveDataSource *m_source;
    QList<ElementBinding> m_bindings;
    QHash<QString, DisplayState> m_last;
    QHash<QString, SwitchPosition> m_knownPosition;
    QSet<QString> m_unconfirmed;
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
