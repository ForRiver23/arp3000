#include "arp/canvas/sld_refresher.h"

#include "arp/canvas/analog_text.h"
#include "arp/canvas/table_painter.h"

#include <QDateTime>
#include <QSet>
#include <QtGlobal>

#include <limits>

namespace arp {
namespace canvas {

namespace {

const int kDefaultPeriodMs = 1000;
const int kMinPeriodMs = 250;
const int kMaxPeriodMs = 5000;
const int kFlashPeriodMs = 500;
const int kReattachPeriodMs = 2000;
// 实时曲线一屏最多的样点数：一小时的横轴约 5 秒一个样，画起来不费劲。
const int kChartPoints = 720;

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
    m_chartSamples.clear();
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
        } else if (b.kind == RuntimeKind::Telemetry && b.analogPointId > 0) {
            analog.insert(b.analogPointId);
        } else if (b.kind == RuntimeKind::Gauge) {
            if (b.analogPointId > 0) analog.insert(b.analogPointId);
            if (b.auxPointId > 0) analog.insert(b.auxPointId);
        } else if (b.kind == RuntimeKind::DualNet) {
            if (b.closedPointId > 0) digital.insert(b.closedPointId);
            if (b.openPointId > 0) digital.insert(b.openPointId);
        } else if (b.kind == RuntimeKind::Table) {
            for (int r = 0; r < b.tablePointIds.size(); ++r) {
                if (b.tablePointIds.at(r) > 0) {
                    (b.tableDigital ? digital : analog).insert(b.tablePointIds.at(r));
                }
            }
        } else if (b.kind == RuntimeKind::Chart && b.chartWindowMs > 0) {
            for (int c = 0; c < b.chartPointIds.size(); ++c) {
                if (b.chartPointIds.at(c) > 0) {
                    analog.insert(b.chartPointIds.at(c));
                }
            }
        }
        if (b.tagPointId > 0) {
            digital.insert(b.tagPointId);
        }
        if (b.hidePointId > 0) {
            digital.insert(b.hidePointId);
        }
    }
    m_digitalIds.clear();
    m_digitalIds.reserve(digital.size());
    for (QSet<qint64>::const_iterator it = digital.constBegin(); it != digital.constEnd(); ++it) {
        m_digitalIds.append(*it);
    }
    m_analogIds.clear();
    m_analogIds.reserve(analog.size());
    for (QSet<qint64>::const_iterator it = analog.constBegin(); it != analog.constEnd(); ++it) {
        m_analogIds.append(*it);
    }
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
    QVector<arp::realtime::LivePoint> points;
    QVector<bool> found;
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
        if (binding.kind == RuntimeKind::Unbound && binding.hidePointId <= 0) {
            continue;
        }
        if (binding.kind == RuntimeKind::Chart) {
            sampleChart(binding, nowMs, connected);
            continue;
        }
        const DisplayState state = decideOne(binding, connected);
        const QString key = binding.elementId;
        if (state.interrupted && !interrupted.contains(key)) {
            interrupted.append(key);
        }
        if (!m_last.contains(key) || m_last.value(key) != state) {
            m_last.insert(key, state);
            emit stateChanged(state);
        }
    }
    const int points = countInterruptedPoints(connected);
    if (points != m_interruptedPoints || interrupted != m_interruptedElements) {
        m_interruptedPoints = points;
        m_interruptedElements = interrupted;
        emit interruptionChanged(points, interrupted);
    }
}

/* 绑定表里的点（遥信按点号、遥测按点号去重）有几个可信度不正常。 */
int SldRefresher::countInterruptedPoints(bool connected) const {
    int count = 0;
    for (int i = 0; i < m_digitalIds.size(); ++i) {
        arp::realtime::LivePoint point;
        bool present = false;
        digitalPoint(m_digitalIds.at(i), &point, &present);
        if (credibilityOf(connected, present, point.status) != Credibility::Normal) {
            ++count;
        }
    }
    for (int i = 0; i < m_analogIds.size(); ++i) {
        const bool present = m_analogFound.value(m_analogIds.at(i), false);
        const arp::realtime::LivePoint point = m_analog.value(m_analogIds.at(i));
        if (credibilityOf(connected, present, point.status) != Credibility::Normal) {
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
        const bool tableHit =
            binding.kind == RuntimeKind::Table && binding.tableDigital == digital &&
            binding.tablePointIds.contains(pointId);
        const bool hit =
            tableHit ||
            (digital ? (binding.closedPointId == pointId || binding.openPointId == pointId ||
                        binding.tagPointId == pointId || binding.hidePointId == pointId)
                     : binding.analogPointId == pointId);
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
/* 实时曲线取一次样：可信的点记值，不可信（断链、无效、过期）记缺数，曲线在那里断开；
 * 超出横轴范围的旧样丢掉。 */
void SldRefresher::sampleChart(const ElementBinding &binding, qint64 nowMs, bool connected) {
    if (binding.chartWindowMs <= 0) {
        return;
    }
    QList<ChartSeries> &samples = m_chartSamples[binding.elementId];
    while (samples.size() < binding.chartPointIds.size()) {
        samples.append(ChartSeries());
    }
    const double missing = std::numeric_limits<double>::quiet_NaN();
    QList<ChartSeries> shown;
    for (int c = 0; c < binding.chartPointIds.size(); ++c) {
        ChartSeries &series = samples[c];
        const qint64 id = binding.chartPointIds.at(c);
        if (id > 0) {
            const bool present = m_analogFound.value(id, false);
            const arp::realtime::LivePoint point = m_analog.value(id);
            const bool credible =
                credibilityOf(connected, present, point.status) == Credibility::Normal;
            // 一屏最多留 kChartPoints 个样：最后两个样挨得比间隔近时只挪最后一个，
            // 曲线右端仍是最新值。
            const QPointF sample(static_cast<double>(nowMs), credible ? point.value : missing);
            const double gap = static_cast<double>(binding.chartWindowMs) / kChartPoints;
            if (series.size() >= 2 && series.at(series.size() - 2).x() > sample.x() - gap) {
                series.last() = sample;
            } else {
                series.append(sample);
            }
        }
        while (!series.isEmpty() &&
               series.first().x() < static_cast<double>(nowMs - binding.chartWindowMs)) {
            series.removeFirst();
        }
        ChartSeries axis;
        axis.reserve(series.size());
        for (int k = 0; k < series.size(); ++k) {
            const double minutesAgo = (static_cast<double>(nowMs) - series.at(k).x()) / 60000.0;
            axis.append(QPointF(binding.chartXMax - minutesAgo, series.at(k).y()));
        }
        shown.append(axis);
    }
    emit chartSampled(binding.elementId, shown, nowMs);
}

DisplayState SldRefresher::decideOne(const ElementBinding &binding, bool connected) const {
    DisplayState state = decideBound(binding, connected);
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
    } else if (binding.kind == RuntimeKind::Gauge) {
        if (binding.analogPointId > 0) {
            statuses << m_analog.value(binding.analogPointId).status;
        }
        if (binding.auxPointId > 0) {
            statuses << m_analog.value(binding.auxPointId).status;
        }
    } else if (binding.kind == RuntimeKind::DualNet) {
        if (binding.closedPointId > 0) {
            statuses << m_digital.value(binding.closedPointId).status;
        }
        if (binding.openPointId > 0) {
            statuses << m_digital.value(binding.openPointId).status;
        }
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

/* 新能源动态元件的一路遥测：没关联时空字；可信时按图元的显示格式写值，后面空一格跟单位；
 * 不可信（断链、无效、过期、没有这个点）时写 ***。 */
QString SldRefresher::gaugeText(qint64 pointId, const QString &unit, const ElementBinding &binding,
                                bool connected, bool *hasValue, double *value,
                                bool *trusted) const {
    *hasValue = false;
    *value = 0.0;
    *trusted = false;
    if (pointId <= 0) {
        return QString();
    }
    const bool present = m_analogFound.value(pointId, false);
    const arp::realtime::LivePoint point = m_analog.value(pointId);
    if (credibilityOf(connected, present, point.status) != Credibility::Normal) {
        return QStringLiteral("***");
    }
    *hasValue = true;
    *value = point.value;
    *trusted = true;
    // 显示格式 BCD：值按 8421 码解出来再比限值、画档位；解不出（码错）给 -1，档位按异常画红。
    if (analogFormatIsBcd(binding.textFormat.format)) {
        qint64 decoded = 0;
        *value = decodeBcd8421(point.value, &decoded) ? double(decoded) : -1.0;
    }
    const QString text = formatAnalogText(point.value, binding.textFormat);
    return unit.isEmpty() ? text : text + QLatin1Char(' ') + unit;
}

/* 双网元件一路网络：没关联 0、遥信值为 1 正常 1、为 0 中断 2、不可信（断链、无效、过期）3。
 * 遥信值 1 为正常按 RTNODEINFO.CARD1STATUS 的样例取，待现场确认。 */
int SldRefresher::netStateOf(qint64 pointId, bool connected) const {
    if (pointId <= 0) {
        return 0;
    }
    arp::realtime::LivePoint point;
    bool present = false;
    digitalPoint(pointId, &point, &present);
    if (credibilityOf(connected, present, point.status) != Credibility::Normal) {
        return 3;
    }
    return point.value > 0.5 ? 1 : 2;
}

/* 信号表格每行的值（用户 2026-11-23）：遥测按图元的显示格式写值，遥信写合、分并给灯；
 * 没关联的行空着，实时库里没有这个点写 --，数据不可信（断链、品质无效、过期）写 ***、灯画白。有一行不可信就算这个
 * 图元通讯中断，「定位」能找到它；表格不铺白底块，只在那一行上提示。 */
void SldRefresher::decideTable(const ElementBinding &binding, bool connected,
                               DisplayState *state) const {
    bool interrupted = false;
    for (int r = 0; r < binding.tablePointIds.size(); ++r) {
        const qint64 id = binding.tablePointIds.at(r);
        QString text;
        int lamp = TableLampNone;
        if (id > 0) {
            const bool present = binding.tableDigital ? m_digitalFound.value(id, false)
                                                      : m_analogFound.value(id, false);
            const arp::realtime::LivePoint point =
                binding.tableDigital ? m_digital.value(id) : m_analog.value(id);
            const Credibility credibility = credibilityOf(connected, present, point.status);
            if (!present && connected) {
                text = QStringLiteral("--");
            } else if (credibility != Credibility::Normal) {
                text = QStringLiteral("***");
                lamp = TableLampInterrupted;
                interrupted = true;
            } else if (binding.tableDigital) {
                lamp = tableLampOf(point.value);
                text = tableLampText(lamp);
            } else {
                text = formatAnalogText(point.value, binding.textFormat);
            }
        }
        state->rowTexts << text;
        state->rowLamps << lamp;
    }
    state->interrupted = interrupted;
    if (interrupted) {
        state->credibility = Credibility::Invalid;
    }
}

DisplayState SldRefresher::decideBound(const ElementBinding &binding, bool connected) const {
    DisplayState state;
    state.elementId = binding.elementId;
    if (binding.kind == RuntimeKind::Table) {
        decideTable(binding, connected, &state);
        return state;
    }
    if (binding.kind == RuntimeKind::Gauge) {
        // 主遥测不可信就算通讯中断，字写 ***；辅助遥测不可信只把它的字写 ***。
        bool trusted = false;
        state.text = gaugeText(binding.analogPointId, binding.unit, binding, connected,
                               &state.hasValue, &state.value, &trusted);
        state.interrupted = binding.analogPointId > 0 && !trusted;
        if (state.interrupted) {
            state.credibility = Credibility::Invalid;
        }
        state.auxText = gaugeText(binding.auxPointId, binding.auxUnit, binding, connected,
                                  &state.hasAux, &state.auxValue, &trusted);
        // 检修（挂牌标志、检修遥信）同开关：动态元件画检修黄边框（sld-style 第 4 节）。
        arp::realtime::LivePoint tag;
        bool tagPresent = false;
        state.tagged = binding.staticTagged ||
                       (binding.tagPointId > 0 &&
                        digitalPoint(binding.tagPointId, &tag, &tagPresent) && tag.value > 0.5);
        state.bidirectional = binding.limits.hasBottom && binding.limits.bottom < 0.0;
        // 越限同遥测显示（sld-runtime 第 5 节）：断面的 BREAKLIMIT 优先，没有时用告警限值比较。
        if (state.hasValue) {
            const arp::realtime::LivePoint point = m_analog.value(binding.analogPointId);
            TelemetryReading reading;
            reading.hasValue = true;
            reading.value = state.value;
            reading.credibility = Credibility::Normal;
            reading.breakLimitKnown = point.hasBreakLimit;
            reading.breakLimit = point.breakLimit;
            // 比限值用画出来的值（BCD 档位是解码后的档位）。
            reading.overTop = binding.limits.hasTop && state.value > binding.limits.top;
            reading.overBottom = binding.limits.hasBottom && state.value < binding.limits.bottom;
            reading.textFormat = binding.textFormat;
            state.overLimit = decideTelemetry(reading).overLimit;
        }
        return state;
    }
    if (binding.kind == RuntimeKind::DualNet) {
        state.netA = netStateOf(binding.closedPointId, connected);
        state.netB = netStateOf(binding.openPointId, connected);
        // 有一路数据不可信就算通讯中断（「定位」能找到它），面板上那一路网口画白。
        state.interrupted = state.netA == 3 || state.netB == 3;
        if (state.interrupted) {
            state.credibility = Credibility::Invalid;
        }
        return state;
    }
    if (binding.kind == RuntimeKind::Switch) {
        arp::realtime::LivePoint closed;
        bool closedPresent = false;
        digitalPoint(binding.closedPointId, &closed, &closedPresent);
        Credibility credibility = credibilityOf(connected, closedPresent, closed.status);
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
            credibility = worse(credibility, credibilityOf(connected, openPresent, open.status));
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
        if (!binding.doublePoint || reading.closedBit != reading.openBit) {
            stateIndex = reading.closedBit ? 1 : 0;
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
        const Credibility credibility = credibilityOf(connected, present, point.status);
        const int value = present ? static_cast<int>(qRound(point.value)) : -1;
        return decideIndicator(binding.elementId, credibility, value, binding.states,
                               present && point.unacked);
    }
    if (binding.kind == RuntimeKind::Telemetry) {
        arp::realtime::LivePoint point;
        const bool present = m_analogFound.value(binding.analogPointId, false);
        point = m_analog.value(binding.analogPointId);
        TelemetryReading reading;
        reading.hasValue = present;
        reading.value = point.value;
        reading.credibility = credibilityOf(connected, present, point.status);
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
