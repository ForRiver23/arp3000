#include "arp/hisstore/day_record.h"

#include "arp/hisstore/curve_codec.h"

#include <QDateTime>
#include <QtGlobal>

namespace arp {
namespace hisstore {

namespace {

const qint64 kMsPerMinute = 60000;

} // namespace

DayStats::DayStats()
    : hasValue(false)
    , maxValue(0.0)
    , minValue(0.0)
    , maxTimeMs(0)
    , minTimeMs(0)
    , avgValue(0.0)
    , sumValue(0.0)
{
}

DayRecord::DayRecord(qint64 dayStartMs, int periodMinutes)
    : m_dayStartMs(dayStartMs)
    , m_periodMinutes(periodMinutes)
    , m_slots(QList<double>())
    , m_dirty(false)
    , m_sampled(false)
{
    if (periodMinutes <= 0 || kMinutesPerDay % periodMinutes != 0) {
        m_periodMinutes = 0;
        return;
    }
    const int count = kMinutesPerDay / periodMinutes;
    m_slots.reserve(count);
    for (int i = 0; i < count; ++i) {
        m_slots.append(CurveCodec::missingValue());
    }
}

qint64 DayRecord::dayStartOf(qint64 nowMs) {
    const QDate day = QDateTime::fromMSecsSinceEpoch(nowMs).date();
    return QDateTime(day, QTime(0, 0, 0)).toMSecsSinceEpoch();
}

qint64 DayRecord::dayStartMs() const {
    return m_dayStartMs;
}

int DayRecord::periodMinutes() const {
    return m_periodMinutes;
}

int DayRecord::slotCount() const {
    return m_slots.size();
}

qint64 DayRecord::slotStartMs(int index) const {
    return m_dayStartMs + static_cast<qint64>(index) * m_periodMinutes * kMsPerMinute;
}

double DayRecord::slotValue(int index) const {
    if (index < 0 || index >= m_slots.size()) {
        return CurveCodec::missingValue();
    }
    return m_slots.at(index);
}

bool DayRecord::contains(qint64 nowMs) const {
    return nowMs >= m_dayStartMs && nowMs < m_dayStartMs + kMinutesPerDay * kMsPerMinute;
}

bool DayRecord::addSample(qint64 nowMs, double value, bool valid) {
    if (m_periodMinutes <= 0 || m_slots.isEmpty() || !contains(nowMs)) {
        return false;
    }
    const qint64 slotMs = static_cast<qint64>(m_periodMinutes) * kMsPerMinute;
    const int index = static_cast<int>((nowMs - m_dayStartMs) / slotMs);
    if (index < 0 || index >= m_slots.size()) {
        return false;
    }
    if (!m_sampled) {
        m_sampled = true;
        m_dirty = true;
    }
    if (valid && !CurveCodec::isMissing(value) && CurveCodec::isMissing(m_slots.at(index))) {
        m_slots[index] = value;
        m_dirty = true;
    }
    return true;
}

bool DayRecord::restoreSlots(const QList<double> &slots) {
    if (m_periodMinutes <= 0 || m_slots.isEmpty() || slots.size() != m_slots.size()) {
        return false;
    }
    m_slots = slots;
    m_dirty = false;
    m_sampled = true;
    return true;
}

DayStats DayRecord::stats() const {
    DayStats out;
    double sum = 0.0;
    int count = 0;
    for (int i = 0; i < m_slots.size(); ++i) {
        const double value = m_slots.at(i);
        if (CurveCodec::isMissing(value)) {
            continue;
        }
        const qint64 at = slotStartMs(i);
        if (count == 0) {
            out.maxValue = value;
            out.minValue = value;
            out.maxTimeMs = at;
            out.minTimeMs = at;
        } else {
            if (value > out.maxValue) {
                out.maxValue = value;
                out.maxTimeMs = at;
            }
            if (value < out.minValue) {
                out.minValue = value;
                out.minTimeMs = at;
            }
        }
        sum += value;
        ++count;
    }
    if (count > 0) {
        out.hasValue = true;
        out.sumValue = sum;
        out.avgValue = sum / count;
    }
    return out;
}

QByteArray DayRecord::curveBlob() const {
    return CurveCodec::encode(m_slots);
}

QByteArray DayRecord::clockBlob() const {
    QList<double> hourly;
    hourly.reserve(24);
    for (int h = 0; h < 24; ++h) {
        hourly.append(CurveCodec::missingValue());
    }
    for (int i = 0; i < m_slots.size(); ++i) {
        const double value = m_slots.at(i);
        if (CurveCodec::isMissing(value)) {
            continue;
        }
        const int hour = (i * m_periodMinutes) / 60;
        if (hour >= 0 && hour < hourly.size()) {
            hourly[hour] = value;
        }
    }
    return CurveCodec::encode(hourly);
}

bool DayRecord::dirty() const {
    return m_dirty;
}

void DayRecord::markClean() {
    m_dirty = false;
}

} // namespace hisstore
} // namespace arp
