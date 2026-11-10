#include "arp/hisstore/recorder.h"

#include "arp/scada/quality.h"

#include <QtGlobal>

namespace arp {
namespace hisstore {

StorePoint::StorePoint()
    : linkId(0)
    , sigId(0)
    , periodMinutes(0)
{
}

Recorder::Recorder(const Clock &clock, rtdb::RtdbMng *rtdb, HistoryWriter *writer)
    : m_clock(clock)
    , m_rtdb(rtdb)
    , m_writer(writer)
    , m_currentDayStart(0)
{
}

bool Recorder::addPoint(const StorePoint &point, QString *error) {
    if (point.periodMinutes <= 0 || DayRecord::kMinutesPerDay % point.periodMinutes != 0) {
        if (error != nullptr) {
            *error = QStringLiteral("存储周期 %1 分钟不能整除一天").arg(point.periodMinutes);
        }
        return false;
    }
    PointState state;
    state.point = point;
    m_points.append(state);
    return true;
}

void Recorder::tick() {
    const qint64 now = m_clock.nowMs();
    m_currentDayStart = DayRecord::dayStartOf(now);
    for (int i = 0; i < m_points.size(); ++i) {
        PointState &state = m_points[i];
        rtdb::AnalogValue sample;
        if (!m_rtdb->readYc(state.point.sigId, &sample)) {
            continue;
        }
        const bool valid = !scada::quality::blocksValue(sample.STATUS);
        DayRecord *day = dayOf(&state, m_currentDayStart);
        day->addSample(now, sample.REALVALUE, valid);
    }
}

bool Recorder::flush(QString *error) {
    bool ok = true;
    for (int i = 0; i < m_points.size(); ++i) {
        if (!writeDirty(&m_points[i], error)) {
            ok = false;
        }
    }
    return ok;
}

bool Recorder::writeDirty(PointState *state, QString *error) {
    bool ok = true;
    QMap<qint64, DayRecord>::iterator it = state->days.begin();
    while (it != state->days.end()) {
        DayRecord &day = it.value();
        if (day.dirty()) {
            QString writeError;
            bool written = m_writer->writeDay(state->point.linkId, day, &writeError);
            if (!written) {
                QString reconnectError;
                if (m_writer->reconnect(&reconnectError)) {
                    written = m_writer->writeDay(state->point.linkId, day, &writeError);
                }
            }
            if (written) {
                day.markClean();
            } else {
                ok = false;
                if (error != nullptr) {
                    *error = writeError;
                }
            }
        }
        if (!day.dirty() && it.key() != m_currentDayStart) {
            it = state->days.erase(it);
        } else {
            ++it;
        }
    }
    return ok;
}

bool Recorder::restoreToday(QString *error) {
    const qint64 now = m_clock.nowMs();
    m_currentDayStart = DayRecord::dayStartOf(now);
    bool ok = true;
    for (int i = 0; i < m_points.size(); ++i) {
        PointState &state = m_points[i];
        QList<double> values;
        bool found = false;
        QString readError;
        if (!m_writer->readCurve(state.point.linkId, m_currentDayStart, &values, &found,
                                 &readError)) {
            ok = false;
            if (error != nullptr) {
                *error = readError;
            }
            continue;
        }
        const int slots = DayRecord::kMinutesPerDay / state.point.periodMinutes;
        if (found && values.size() == slots) {
            DayRecord *day = dayOf(&state, m_currentDayStart);
            day->restoreSlots(values);
        }
    }
    return ok;
}

DayRecord *Recorder::dayOf(PointState *state, qint64 dayStartMs) {
    QMap<qint64, DayRecord>::iterator it = state->days.find(dayStartMs);
    if (it == state->days.end()) {
        it = state->days.insert(dayStartMs, DayRecord(dayStartMs, state->point.periodMinutes));
    }
    return &it.value();
}

int Recorder::pointCount() const {
    return m_points.size();
}

int Recorder::pendingDayCount() const {
    int pending = 0;
    for (int i = 0; i < m_points.size(); ++i) {
        const QMap<qint64, DayRecord> &days = m_points.at(i).days;
        for (QMap<qint64, DayRecord>::const_iterator it = days.begin(); it != days.end(); ++it) {
            if (it.value().dirty()) {
                ++pending;
            }
        }
    }
    return pending;
}

qint64 Recorder::nowMs() const {
    return m_clock.nowMs();
}

} // namespace hisstore
} // namespace arp
