#include "arp_canvas/sld_refresher.h"

#include "arp/realtime/live_data_source.h"

#include <QDateTime>
#include <QtGlobal>

namespace arp {
namespace canvas {

namespace {

const int kDefaultPeriodMs = 1000;
const int kMinPeriodMs = 250;
const int kMaxPeriodMs = 5000;
const int kFlashPeriodMs = 500;
const int kReattachPeriodMs = 2000;

/* 双点的两位可信度取较差者：断链 > 品质无效 > 过期 > 正常。 */
int credibilityRank(Credibility credibility)
{
    switch (credibility) {
    case Credibility::Disconnected:
        return 3;
    case Credibility::Invalid:
        return 2;
    case Credibility::Stale:
        return 1;
    case Credibility::Normal:
        break;
    }
    return 0;
}

Credibility worse(Credibility a, Credibility b)
{
    return credibilityRank(a) >= credibilityRank(b) ? a : b;
}

} // namespace

SldRefresher::SldRefresher(QObject *parent)
    : QObject(parent),
      m_source(nullptr),
      m_periodMs(kDefaultPeriodMs),
      m_flashPhase(false),
      m_connected(true),
      m_lastNowMs(0)
{
    m_cycleTimer.setInterval(m_periodMs);
    connect(&m_cycleTimer, SIGNAL(timeout()), this, SLOT(onCycle()));
    m_flashTimer.setInterval(kFlashPeriodMs);
    connect(&m_flashTimer, SIGNAL(timeout()), this, SLOT(onFlash()));
    m_reattachTimer.setInterval(kReattachPeriodMs);
    connect(&m_reattachTimer, SIGNAL(timeout()), this, SLOT(onReattach()));
}

void SldRefresher::setSource(arp::realtime::LiveDataSource *source)
{
    m_source = source;
}

void SldRefresher::setBindings(const QList<ElementBinding> &bindings)
{
    m_bindings = bindings;
    m_last.clear();
    m_knownPosition.clear();
    m_unconfirmed.clear();
}

void SldRefresher::setPeriodMs(int periodMs)
{
    m_periodMs = qBound(kMinPeriodMs, periodMs, kMaxPeriodMs);
    m_cycleTimer.setInterval(m_periodMs);
}

int SldRefresher::periodMs() const
{
    return m_periodMs;
}

void SldRefresher::setReattach(std::function<bool()> reattach)
{
    m_reattach = reattach;
}

void SldRefresher::start()
{
    m_cycleTimer.start();
    m_flashTimer.start();
    m_reattachTimer.start();
    onCycle();
}

void SldRefresher::stop()
{
    m_cycleTimer.stop();
    m_flashTimer.stop();
    m_reattachTimer.stop();
}

void SldRefresher::refreshAt(qint64 nowMs)
{
    m_lastNowMs = nowMs;
    const bool connected = m_source != nullptr && m_source->connected();
    if (connected != m_connected) {
        m_connected = connected;
        emit connectionChanged(connected);
    }
    for (int i = 0; i < m_bindings.size(); ++i) {
        const ElementBinding &binding = m_bindings.at(i);
        if (binding.kind == RuntimeKind::Unbound) {
            continue;
        }
        const DisplayState state = decideOne(binding, connected, nowMs);
        const QString key = binding.elementId;
        if (!m_last.contains(key) || m_last.value(key) != state) {
            m_last.insert(key, state);
            emit stateChanged(state);
        }
    }
}

void SldRefresher::confirmChange(const QString &elementId)
{
    m_unconfirmed.remove(elementId);
    refreshAt(m_lastNowMs);
}

bool SldRefresher::flashPhase() const
{
    return m_flashPhase;
}

bool SldRefresher::connected() const
{
    return m_connected;
}

DisplayState SldRefresher::stateOf(const QString &elementId) const
{
    return m_last.value(elementId);
}

int SldRefresher::bindingCount() const
{
    return m_bindings.size();
}

void SldRefresher::onCycle()
{
    refreshAt(QDateTime::currentMSecsSinceEpoch());
}

void SldRefresher::onFlash()
{
    m_flashPhase = !m_flashPhase;
    emit flashPhaseChanged(m_flashPhase);
}

void SldRefresher::onReattach()
{
    if (m_source != nullptr && !m_source->connected() && m_reattach) {
        if (m_reattach()) {
            refreshAt(QDateTime::currentMSecsSinceEpoch());
        }
    }
}

DisplayState SldRefresher::decideOne(const ElementBinding &binding, bool connected, qint64 nowMs)
{
    switch (binding.kind) {
    case RuntimeKind::Switch:
        return decideSwitchElement(binding, connected, nowMs);
    case RuntimeKind::Indicator:
        return decideIndicatorElement(binding, connected, nowMs);
    case RuntimeKind::Telemetry:
        return decideTelemetryElement(binding, connected, nowMs);
    case RuntimeKind::Unbound:
        break;
    }
    DisplayState state;
    state.elementId = binding.elementId;
    return state;
}

DisplayState SldRefresher::decideSwitchElement(const ElementBinding &binding, bool connected,
                                               qint64 nowMs)
{
    arp::realtime::LivePoint closed;
    const bool closedPresent = m_source->digital(binding.closedPointId, &closed);
    Credibility credibility = credibilityOf(connected, closedPresent, closed.status, closed.timeTag,
                                            nowMs, m_periodMs);
    SwitchReading reading;
    reading.doublePoint = binding.doublePoint;
    reading.closedBit = closedPresent && closed.value > 0.5;
    reading.openBit = !reading.closedBit;
    if (binding.doublePoint) {
        arp::realtime::LivePoint open;
        const bool openPresent = m_source->digital(binding.openPointId, &open);
        credibility = worse(credibility, credibilityOf(connected, openPresent, open.status,
                                                       open.timeTag, nowMs, m_periodMs));
        reading.openBit = openPresent && open.value > 0.5;
    }

    arp::realtime::LivePoint tag;
    const bool tagged = binding.tagPointId > 0 && m_source->digital(binding.tagPointId, &tag)
        && tag.value > 0.5;

    /* 变位：已知位置为合或分，新位置与之不同，则记为未确认，直到确认。 */
    if (credibility == Credibility::Normal) {
        SwitchPosition position = SwitchPosition::Indeterminate;
        if (reading.doublePoint && reading.closedBit == reading.openBit) {
            position = SwitchPosition::Indeterminate;
        } else {
            position = reading.closedBit ? SwitchPosition::Closed : SwitchPosition::Open;
        }
        const SwitchPosition known = m_knownPosition.value(binding.elementId, SwitchPosition::Unknown);
        if (known != SwitchPosition::Unknown && known != position
            && position != SwitchPosition::Indeterminate) {
            m_unconfirmed.insert(binding.elementId);
        }
        if (position != SwitchPosition::Indeterminate) {
            m_knownPosition.insert(binding.elementId, position);
        }
    }

    int stateIndex = 2;
    if (credibility == Credibility::Normal) {
        stateIndex = reading.closedBit ? 1 : 0;
        if (reading.doublePoint && reading.closedBit == reading.openBit) {
            stateIndex = 2;
        }
    }
    DecisionStateEffect effect;
    if (stateIndex < binding.states.size()) {
        effect = binding.states.at(stateIndex);
    }
    return decideSwitch(binding.elementId, credibility, reading,
                        m_unconfirmed.contains(binding.elementId), tagged, effect);
}

DisplayState SldRefresher::decideIndicatorElement(const ElementBinding &binding, bool connected,
                                                  qint64 nowMs)
{
    arp::realtime::LivePoint point;
    const bool present = m_source->digital(binding.closedPointId, &point);
    const Credibility credibility = credibilityOf(connected, present, point.status, point.timeTag,
                                                  nowMs, m_periodMs);
    const int value = present ? static_cast<int>(qRound(point.value)) : -1;
    return decideIndicator(binding.elementId, credibility, value, binding.states);
}

DisplayState SldRefresher::decideTelemetryElement(const ElementBinding &binding, bool connected,
                                                  qint64 nowMs)
{
    arp::realtime::LivePoint point;
    const bool present = m_source->analog(binding.analogPointId, &point);
    TelemetryReading reading;
    reading.hasValue = present;
    reading.value = point.value;
    reading.credibility = credibilityOf(connected, present, point.status, point.timeTag, nowMs,
                                        m_periodMs);
    reading.overTop = present && binding.limits.hasTop && point.value > binding.limits.top;
    reading.overBottom = present && binding.limits.hasBottom && point.value < binding.limits.bottom;
    /* ALARMFLASHFLAG 不在实时库断面结构里，待接入后再传入；现在越限不闪。 */
    reading.flashFlag = false;
    const TelemetryDisplay display = decideTelemetry(reading);

    DisplayState state;
    state.elementId = binding.elementId;
    state.credibility = reading.credibility;
    state.text = display.text;
    state.grey = display.grey;
    state.overLimit = display.overLimit;
    state.blink = display.flash;
    return state;
}

} // namespace canvas
} // namespace arp
