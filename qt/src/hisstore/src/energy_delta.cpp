#include "arp/hisstore/energy_delta.h"

namespace arp {
namespace hisstore {

EnergyDelta::EnergyDelta()
    : hasBase(false)
    , firstMs(0)
    , firstValue(0.0)
    , lastMs(0)
    , lastValue(0.0)
    , delta(0.0)
{
}

EnergyAccumulator::EnergyAccumulator(qint64 t1, qint64 t2)
    : m_t1(t1)
    , m_t2(t2)
    , m_runStart(0.0)
    , m_closedRuns(0.0)
{
}

void EnergyAccumulator::add(const HistoryPoint &point) {
    if (point.timeMs > m_t2 || !isGoodPoint(point)) {
        return;
    }
    /* t1（含）之前的读数只是起点候选，最后一个为准；之前没有读数时区间里第一个读数是起点。 */
    if (point.timeMs <= m_t1 || !m_result.hasBase) {
        m_result.hasBase = true;
        m_result.firstMs = point.timeMs;
        m_result.firstValue = point.value;
        m_result.lastMs = point.timeMs;
        m_result.lastValue = point.value;
        m_runStart = point.value;
        m_closedRuns = 0.0;
        m_result.resets.clear();
        return;
    }
    if (point.value < m_result.lastValue) {
        m_closedRuns += m_result.lastValue - m_runStart;
        m_result.resets.append(
            EnergyReset(m_result.lastMs, m_result.lastValue, point.timeMs, point.value));
        m_runStart = point.value;
    }
    m_result.lastMs = point.timeMs;
    m_result.lastValue = point.value;
}

void EnergyAccumulator::addAll(const QList<HistoryPoint> &points) {
    for (int i = 0; i < points.size() && points.at(i).timeMs <= m_t2; ++i) {
        add(points.at(i));
    }
}

EnergyDelta EnergyAccumulator::result() const {
    EnergyDelta out = m_result;
    if (out.hasBase) {
        out.delta = out.resets.isEmpty() ? out.lastValue - out.firstValue
                                         : m_closedRuns + (out.lastValue - m_runStart);
    }
    return out;
}

EnergyDelta energyDelta(const QList<HistoryPoint> &points, qint64 t1, qint64 t2) {
    EnergyAccumulator accumulator(t1, t2);
    accumulator.addAll(points);
    return accumulator.result();
}

} // namespace hisstore
} // namespace arp
