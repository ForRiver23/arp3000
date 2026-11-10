#include "arp/hisstore/history_aggregate.h"

namespace arp {
namespace hisstore {

HistoryAggregate::HistoryAggregate()
    : hasValue(false)
    , maxValue(0.0)
    , minValue(0.0)
    , maxTimeMs(0)
    , minTimeMs(0)
    , avgValue(0.0)
    , hasFirst(false)
    , firstValue(0.0)
    , hasLast(false)
    , lastValue(0.0)
    , validMs(0)
    , invalidMs(0)
{
}

namespace {

/* 聚合的累加状态，按区间顺序逐段加入。 */
class Accumulator {
public:
    Accumulator(qint64 t1, QList<TimeInterval> *invalid)
        : m_t1(t1)
        , m_invalid(invalid)
        , m_weighted(0.0)
    {
    }

    void add(const HistoryPoint &state, bool hasState, qint64 start, qint64 end) {
        const qint64 duration = end - start;
        const bool good = hasState && isGoodPoint(state);
        if (start == m_t1) {
            m_result.hasFirst = good;
            m_result.firstValue = state.value;
        }
        m_result.hasLast = good;
        m_result.lastValue = state.value;
        if (!good) {
            m_result.invalidMs += duration;
            addInvalid(start, end);
            return;
        }
        m_result.validMs += duration;
        m_weighted += state.value * static_cast<double>(duration);
        if (!m_result.hasValue || state.value > m_result.maxValue) {
            m_result.maxValue = state.value;
            m_result.maxTimeMs = start;
        }
        if (!m_result.hasValue || state.value < m_result.minValue) {
            m_result.minValue = state.value;
            m_result.minTimeMs = start;
        }
        m_result.hasValue = true;
    }

    HistoryAggregate finish() {
        if (m_result.validMs > 0) {
            m_result.avgValue = m_weighted / static_cast<double>(m_result.validMs);
        }
        return m_result;
    }

private:
    void addInvalid(qint64 start, qint64 end) {
        if (m_invalid == nullptr) {
            return;
        }
        if (!m_invalid->isEmpty() && m_invalid->last().endMs == start) {
            (*m_invalid)[m_invalid->size() - 1].endMs = end;
        } else {
            m_invalid->append(TimeInterval(start, end));
        }
    }

    qint64 m_t1;
    QList<TimeInterval> *m_invalid;
    double m_weighted;
    HistoryAggregate m_result;
};

} // namespace

HistoryAggregate aggregatePoints(const QList<HistoryPoint> &points, qint64 t1, qint64 t2,
                                 QList<TimeInterval> *invalid) {
    if (invalid != nullptr) {
        invalid->clear();
    }
    Accumulator acc(t1, invalid);
    int index = 0;
    HistoryPoint state;
    bool hasState = false;
    while (index < points.size() && points.at(index).timeMs <= t1) {
        state = points.at(index);
        hasState = true;
        ++index;
    }
    qint64 start = t1;
    while (start < t2) {
        qint64 end = t2;
        if (index < points.size() && points.at(index).timeMs < t2) {
            end = points.at(index).timeMs;
        }
        acc.add(state, hasState, start, end);
        start = end;
        while (index < points.size() && points.at(index).timeMs == start) {
            state = points.at(index);
            hasState = true;
            ++index;
        }
    }
    return acc.finish();
}

} // namespace hisstore
} // namespace arp
