#include "arp/canvas/sld_refresher.h"

#include <QDateTime>
#include <QSet>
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
      m_interruptedPoints(0),
      m_periodMs(kDefaultPeriodMs),
      m_flashPhase(false),
      m_connected(true),
      m_lastNowMs(0) {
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
    collectIds();
}

void SldRefresher::collectIds()
{
    /* 每个周期按点去重后整批读，一次加锁，不逐图元读。 */
    QSet<qint64> digital;
    QSet<qint64> analog;
    for (int i = 0; i < m_bindings.size(); ++i) {
        const ElementBinding &b = m_bindings.at(i);
        if (b.kind == RuntimeKind::Switch || b.kind == RuntimeKind::Indicator) {
            if (b.closedPointId > 0) digital.insert(b.closedPointId);
            if (b.doublePoint && b.openPointId > 0) digital.insert(b.openPointId);
            if (b.tagPointId > 0) digital.insert(b.tagPointId);
        } else if (b.kind == RuntimeKind::Telemetry && b.analogPointId > 0) {
            analog.insert(b.analogPointId);
        }
        if (b.hidePointId > 0) {
            digital.insert(b.hidePointId);
        }
    }
    m_digitalIds = digital.values();
    m_analogIds = analog.values();
}

void SldRefresher::readPoints(bool connected)
{
    m_digital.clear();
    m_digitalFound.clear();
    m_analog.clear();
    m_analogFound.clear();
    if (m_source == nullptr || !connected) {
        return;
    }
    QList<arp::realtime::LivePoint> points;
    QList<bool> found;
    m_source->digitalBatch(m_digitalIds, &points, &found);
    for (int i = 0; i < m_digitalIds.size() && i < points.size(); ++i) {
        m_digital.insert(m_digitalIds.at(i), points.at(i));
        m_digitalFound.insert(m_digitalIds.at(i), found.at(i));
    }
    m_source->analogBatch(m_analogIds, &points, &found);
    for (int i = 0; i < m_analogIds.size() && i < points.size(); ++i) {
        m_analog.insert(m_analogIds.at(i), points.at(i));
        m_analogFound.insert(m_analogIds.at(i), found.at(i));
    }
}

bool SldRefresher::digitalPoint(qint64 id, arp::realtime::LivePoint *point, bool *present) const
{
    *present = m_digitalFound.value(id, false);
    *point = m_digital.value(id);
    return *present;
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
    readPoints(connected);
    QStringList interrupted;
    for (int i = 0; i < m_bindings.size(); ++i) {
        const ElementBinding &binding = m_bindings.at(i);
        if (binding.kind == RuntimeKind::Unbound) {
            continue;
        }
        const DisplayState state = decideOne(binding, connected, nowMs);
        const QString key = binding.elementId;
        if (state.interrupted && !interrupted.contains(key)) {
            interrupted.append(key);
        }
        if (!m_last.contains(key) || m_last.value(key) != state) {
            m_last.insert(key, state);
            emit stateChanged(state);
        }
    }
    const int points = countInterruptedPoints(connected, nowMs);
    if (points != m_interruptedPoints || interrupted != m_interruptedElements) {
        m_interruptedPoints = points;
        m_interruptedElements = interrupted;
        emit interruptionChanged(points, interrupted);
    }
}

/* 绑定表里的点（遥信按点号、遥测按点号去重）有几个可信度不正常。 */
int SldRefresher::countInterruptedPoints(bool connected, qint64 nowMs) const {
    int count = 0;
    for (int i = 0; i < m_digitalIds.size(); ++i) {
        arp::realtime::LivePoint point;
        bool present = false;
        digitalPoint(m_digitalIds.at(i), &point, &present);
        if (credibilityOf(connected, present, point.status, point.timeTag, nowMs, m_periodMs) !=
            Credibility::Normal) {
            ++count;
        }
    }
    for (int i = 0; i < m_analogIds.size(); ++i) {
        const bool present = m_analogFound.value(m_analogIds.at(i), false);
        const arp::realtime::LivePoint point = m_analog.value(m_analogIds.at(i));
        if (credibilityOf(connected, present, point.status, point.timeTag, nowMs, m_periodMs) !=
            Credibility::Normal) {
            ++count;
        }
    }
    return count;
}

int SldRefresher::interruptedPointCount() const { return m_interruptedPoints; }

QStringList SldRefresher::interruptedElements() const { return m_interruptedElements; }

bool SldRefresher::confirmChange(const QString &elementId, const QString &person)
{
    if (m_source == nullptr) {
        return false;
    }
    for (int i = 0; i < m_bindings.size(); ++i) {
        const ElementBinding &b = m_bindings.at(i);
        if (b.elementId != elementId) {
            continue;
        }
        if (b.kind != RuntimeKind::Switch && b.kind != RuntimeKind::Indicator) {
            return false;
        }
        QList<qint64> points;
        points.append(b.closedPointId);
        if (b.doublePoint && b.openPointId > 0) {
            points.append(b.openPointId);
        }
        bool queued = true;
        for (int k = 0; k < points.size(); ++k) {
            arp::realtime::LivePoint point;
            bool present = false;
            if (!digitalPoint(points.at(k), &point, &present) || !present) {
                queued = false;
                continue;
            }
            /* 只确认断面里仍未确认的点；已确认的点不再排队。 */
            if (point.unacked && !m_source->acknowledge(points.at(k), point.timeTag, person)) {
                queued = false;
            }
        }
        refreshAt(m_lastNowMs);
        return queued;
    }
    return false;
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

bool SldRefresher::bindingOf(const QString &elementId, ElementBinding *binding) const {
    for (int i = 0; i < m_bindings.size(); ++i) {
        if (m_bindings.at(i).elementId == elementId) {
            if (binding != nullptr) {
                *binding = m_bindings.at(i);
            }
            return true;
        }
    }
    return false;
}

QStringList SldRefresher::elementsOfPoint(bool digital, qint64 pointId) const {
    QStringList elements;
    for (int i = 0; i < m_bindings.size(); ++i) {
        const ElementBinding &binding = m_bindings.at(i);
        const bool hit =
            digital ? (binding.closedPointId == pointId || binding.openPointId == pointId ||
                       binding.tagPointId == pointId || binding.hidePointId == pointId)
                    : binding.analogPointId == pointId;
        if (pointId > 0 && hit) {
            elements << binding.elementId;
        }
    }
    return elements;
}

bool SldRefresher::lastDigital(qint64 signalId, arp::realtime::LivePoint *point) const {
    if (point != nullptr) {
        *point = m_digital.value(signalId);
    }
    return m_digitalFound.value(signalId, false);
}

bool SldRefresher::lastAnalog(qint64 signalId, arp::realtime::LivePoint *point) const {
    if (point != nullptr) {
        *point = m_analog.value(signalId);
    }
    return m_analogFound.value(signalId, false);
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

/* 隐藏关联的遥信为 1（合）时图元不显示，其余照决策结果；读不到这个点时照常显示。 */
DisplayState SldRefresher::decideOne(const ElementBinding &binding, bool connected,
                                     qint64 nowMs) const {
    DisplayState state = decideBound(binding, connected, nowMs);
    if (binding.hidePointId > 0) {
        arp::realtime::LivePoint hide;
        bool present = false;
        if (digitalPoint(binding.hidePointId, &hide, &present) && present && hide.value > 0.5) {
            state.elementId = binding.elementId;
            state.visible = false;
        }
    }
    state.manual = manualOf(binding);
    return state;
}

int SldRefresher::manualOf(const ElementBinding &binding) const {
    QList<qint64> statuses;
    if (binding.kind == RuntimeKind::Switch || binding.kind == RuntimeKind::Indicator) {
        statuses << m_digital.value(binding.closedPointId).status;
        if (binding.doublePoint && binding.openPointId > 0) {
            statuses << m_digital.value(binding.openPointId).status;
        }
    } else if (binding.kind == RuntimeKind::Telemetry) {
        statuses << m_analog.value(binding.analogPointId).status;
    }
    int manual = 0;
    for (int i = 0; i < statuses.size(); ++i) {
        if (statuses.at(i) & arp::realtime::kLiveQualityBlocked) {
            return 2;
        }
        if (statuses.at(i) & arp::realtime::kLiveQualitySubstituted) {
            manual = 1;
        }
    }
    return manual;
}

DisplayState SldRefresher::decideBound(const ElementBinding &binding, bool connected,
                                       qint64 nowMs) const {
    DisplayState state;
    state.elementId = binding.elementId;
    if (binding.kind == RuntimeKind::Switch) {
        arp::realtime::LivePoint closed;
        bool closedPresent = false;
        digitalPoint(binding.closedPointId, &closed, &closedPresent);
        Credibility credibility = credibilityOf(connected, closedPresent, closed.status,
                                                closed.timeTag, nowMs, m_periodMs);
        bool unacked = closed.unacked;
        SwitchReading reading;
        reading.doublePoint = binding.doublePoint;
        reading.present = closedPresent;
        reading.closedBit = closedPresent && closed.value > 0.5;
        reading.openBit = !reading.closedBit;
        if (binding.doublePoint) {
            arp::realtime::LivePoint open;
            bool openPresent = false;
            digitalPoint(binding.openPointId, &open, &openPresent);
            credibility = worse(credibility, credibilityOf(connected, openPresent, open.status,
                                                           open.timeTag, nowMs, m_periodMs));
            reading.openBit = openPresent && open.value > 0.5;
            reading.present = closedPresent && openPresent;
            unacked = unacked || open.unacked;
        }
        arp::realtime::LivePoint tag;
        bool tagPresent = false;
        const bool tagByPoint = binding.tagPointId > 0
            && digitalPoint(binding.tagPointId, &tag, &tagPresent) && tag.value > 0.5;
        const bool tagged = binding.staticTagged || tagByPoint;
        int stateIndex = 2;
        if (reading.closedBit) {
            stateIndex = 1;
        } else if (!(binding.doublePoint && reading.closedBit == reading.openBit)) {
            stateIndex = 0;
        }
        DecisionStateEffect effect;
        if (stateIndex < binding.states.size()) {
            effect = binding.states.at(stateIndex);
        }
        return decideSwitch(binding.elementId, credibility, reading, unacked, tagged, effect);
    }
    if (binding.kind == RuntimeKind::Indicator) {
        arp::realtime::LivePoint point;
        bool present = false;
        digitalPoint(binding.closedPointId, &point, &present);
        const Credibility credibility = credibilityOf(connected, present, point.status,
                                                      point.timeTag, nowMs, m_periodMs);
        const int value = present ? static_cast<int>(qRound(point.value)) : -1;
        return decideIndicator(binding.elementId, credibility, value, binding.states);
    }
    if (binding.kind == RuntimeKind::Telemetry) {
        arp::realtime::LivePoint point;
        const bool present = m_analogFound.value(binding.analogPointId, false);
        point = m_analog.value(binding.analogPointId);
        TelemetryReading reading;
        reading.hasValue = present;
        reading.value = point.value;
        reading.credibility = credibilityOf(connected, present, point.status, point.timeTag,
                                            nowMs, m_periodMs);
        /* 越限：断面的 BREAKLIMIT 优先；没有时用告警限值比较作后备。 */
        reading.breakLimitKnown = present && point.hasBreakLimit;
        reading.breakLimit = point.breakLimit;
        reading.overTop = present && binding.limits.hasTop && point.value > binding.limits.top;
        reading.overBottom = present && binding.limits.hasBottom
            && point.value < binding.limits.bottom;
        /* 越限闪不闪看 RTANALOG.ALARMFLASHFLAG（运行目录装入）。 */
        reading.flashFlag = binding.limits.flash;
        reading.textFormat = binding.textFormat;
        const TelemetryDisplay display = decideTelemetry(reading);
        state.credibility = reading.credibility;
        state.text = display.text;
        state.interrupted = display.interrupted;
        state.overLimit = display.overLimit;
        state.blink = display.flash;
    }
    return state;
}

} // namespace canvas
} // namespace arp
