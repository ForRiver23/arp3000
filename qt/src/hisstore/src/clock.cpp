#include "arp/hisstore/clock.h"

#include <QDateTime>

namespace arp {
namespace hisstore {

Clock::Clock(bool accelerated, qint64 startMs, double scale)
    : m_source(nullptr)
    , m_accelerated(accelerated)
    , m_startMs(startMs)
    , m_scale(scale)
{
    m_timer.start();
}

Clock Clock::wall() {
    return Clock(false, 0, 1.0);
}

Clock Clock::accelerated(qint64 startMs, double scale) {
    return Clock(true, startMs, scale);
}

Clock Clock::external(const qint64 *source) {
    Clock clock(true, 0, 1.0);
    clock.m_source = source;
    return clock;
}

qint64 Clock::nowMs() const {
    if (m_source != nullptr) {
        return *m_source;
    }
    if (!m_accelerated) {
        return QDateTime::currentMSecsSinceEpoch();
    }
    const double elapsedVirtual = static_cast<double>(m_timer.elapsed()) * m_scale;
    return m_startMs + static_cast<qint64>(elapsedVirtual);
}

qint64 Clock::monotonicMs() const {
    if (m_source != nullptr) {
        return *m_source;
    }
    if (!m_accelerated) {
        return m_timer.elapsed();
    }
    const double elapsedVirtual = static_cast<double>(m_timer.elapsed()) * m_scale;
    return static_cast<qint64>(elapsedVirtual);
}

bool Clock::isAccelerated() const {
    return m_accelerated;
}

double Clock::scale() const {
    return m_scale;
}

} // namespace hisstore
} // namespace arp
