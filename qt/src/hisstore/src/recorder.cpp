#include "arp/hisstore/recorder.h"

#include "arp/hisstore/curve_codec.h"
#include "arp/hisstore/store_units.h"

#include "arp/scada/quality.h"

#include <QDateTime>
#include <QHash>
#include <QtGlobal>

#include <vector>

namespace arp {
namespace hisstore {

namespace {

const qint64 kMsPerMinute = 60000;
const qint64 kMsPerDay = 86400000;
/* 每批写库的段数。关系库后端一批一个事务：批太小提交次数多，太大则一次失败要重写的多。 */
const int kWriteBatch = 500;

/* 分钟级周期必须至少 1 分钟、为整分钟且能整除一天（1440 分钟），避免截断成 0 除零或错槽。 */
bool isValidMinutePeriodMs(qint64 periodMs) {
    return periodMs >= kMsPerMinute && periodMs <= kMsPerDay
           && periodMs % kMsPerMinute == 0
           && (DayRecord::kMinutesPerDay % (periodMs / kMsPerMinute) == 0);
}

/* 一天的时段转成段的点：每个时段都有一个点。缺数的时段是 NaN，品质无效。 */
Segment segmentOfDay(qint64 linkId, qint64 sigType, const DayRecord &day, qint64 periodMs) {
    Segment segment;
    segment.linkId = linkId;
    segment.storeMode = kStoreMinute;
    segment.startMs = day.dayStartMs();
    segment.periodMs = periodMs;
    segment.energy = sigType == 3;
    segment.points.reserve(day.slotCount());
    for (int i = 0; i < day.slotCount(); ++i) {
        const double value = day.slotValue(i);
        if (CurveCodec::isMissing(value)) {
            segment.points.append(HistoryPoint(day.slotStartMs(i), CurveCodec::missingValue(),
                                               scada::quality::Invalid));
        } else {
            segment.points.append(HistoryPoint(day.slotStartMs(i), value, 0));
        }
    }
    segment.stats = day.stats();
    return segment;
}

} // namespace

StorePoint::StorePoint()
    : linkId(0)
    , sigType(1)
    , sigId(0)
    , periodMs(0)
{
}

bool readStoreSample(rtdb::RtdbMng *rtdb, qint64 sigType, qint64 sigId, double *value,
                     qint64 *status) {
    if (sigType == 3) {
        rtdb::PowerValue power;
        if (!rtdb->readPower(sigId, &power)) {
            return false;
        }
        *value = power.REALVALUE;
        *status = power.STATUS;
        return true;
    }
    rtdb::AnalogValue analog;
    if (!rtdb->readYc(sigId, &analog)) {
        return false;
    }
    *value = analog.REALVALUE;
    *status = analog.STATUS;
    return true;
}

Recorder::Recorder(const Clock &clock, rtdb::RtdbMng *rtdb, HistoryBackend *backend)
    : m_clock(clock)
    , m_rtdb(rtdb)
    , m_backend(backend)
    , m_currentDayStart(0)
    , m_flushing(false)
    , m_flushCursor(0)
{
}

bool Recorder::addPoint(const StorePoint &point, QString *error) {
    if (!isValidMinutePeriodMs(point.periodMs)) {
        if (error != nullptr) {
            *error = QStringLiteral("分钟级存储周期 %1 毫秒必须为整分钟且能整除一天").arg(point.periodMs);
        }
        return false;
    }
    PointState state;
    state.point = point;
    const int idx = m_points.size();
    m_points.append(state);
    if (point.sigType == 3) {
        m_powerIds.push_back(point.sigId);
        m_powerIndices.append(idx);
    } else {
        m_analogIds.push_back(point.sigId);
        m_analogIndices.append(idx);
    }
    return true;
}

void Recorder::tick() {
    const qint64 now = m_clock.nowMs();
    m_currentDayStart = DayRecord::dayStartOf(now);
    // 前置停了、崩了（现场数据心跳停了）：断面上停住的值不按有效样本存，免得历史里是一段假的平线。
    // 心跳是墙上时间，按墙上时间比，不用记录器的时钟。
    const bool stale = m_rtdb->dataStale(QDateTime::currentMSecsSinceEpoch());
    if (!m_analogIds.empty()) {
        std::vector<rtdb::AnalogValue> values;
        std::vector<bool> found;
        m_rtdb->readYcBatch(m_analogIds, &values, &found);
        for (int i = 0; i < m_analogIndices.size() && static_cast<std::size_t>(i) < found.size();
             ++i) {
            if (!found[static_cast<std::size_t>(i)]) {
                continue;
            }
            const rtdb::AnalogValue &sample = values[static_cast<std::size_t>(i)];
            const bool valid = !stale && !scada::quality::blocksValue(sample.STATUS);
            DayRecord *day = dayOf(&m_points[m_analogIndices.at(i)], m_currentDayStart);
            day->addSample(now, sample.REALVALUE, valid);
        }
    }
    if (!m_powerIds.empty()) {
        std::vector<rtdb::PowerValue> values;
        std::vector<bool> found;
        m_rtdb->readPowerBatch(m_powerIds, &values, &found);
        for (int i = 0; i < m_powerIndices.size() && static_cast<std::size_t>(i) < found.size();
             ++i) {
            if (!found[static_cast<std::size_t>(i)]) {
                continue;
            }
            const rtdb::PowerValue &sample = values[static_cast<std::size_t>(i)];
            const bool valid = !stale && !scada::quality::blocksValue(sample.STATUS);
            DayRecord *day = dayOf(&m_points[m_powerIndices.at(i)], m_currentDayStart);
            day->addSample(now, sample.REALVALUE, valid);
        }
    }
}

bool Recorder::flush(QString *error) {
    m_flushing = true;
    m_flushCursor = 0;
    bool ok = true;
    while (m_flushing) {
        ok = flushNext(error) && ok;
    }
    return ok;
}

void Recorder::startFlush() {
    if (!m_flushing) {
        m_flushing = true;
        m_flushCursor = 0;
    }
}

bool Recorder::flushPending() const {
    return m_flushing;
}

bool Recorder::flushNext(QString *error) {
    if (!m_flushing) {
        return true;
    }
    /* 从游标处按点往后收集待写的日段，凑够一批（一个点的几天不拆开）或到末尾为止。 */
    QList<Segment> batch;
    QList<DayRecord *> owners;
    while (m_flushCursor < m_points.size() && batch.size() < kWriteBatch) {
        PointState &state = m_points[m_flushCursor];
        for (QMap<qint64, DayRecord>::iterator it = state.days.begin(); it != state.days.end(); ++it) {
            if (!it.value().dirty()) {
                continue;
            }
            batch.append(segmentOfDay(state.point.linkId, state.point.sigType, it.value(),
                                      state.point.periodMs));
            owners.append(&it.value());
        }
        ++m_flushCursor;
    }
    const bool ok = batch.isEmpty() || writeBatch(batch, owners, error);
    if (m_flushCursor >= m_points.size()) {
        m_flushing = false;
        dropWrittenDays();
    }
    return ok;
}

/* 已经结束、写过的旧日从内存移除。 */
void Recorder::dropWrittenDays() {
    for (int i = 0; i < m_points.size(); ++i) {
        QMap<qint64, DayRecord> &days = m_points[i].days;
        QMap<qint64, DayRecord>::iterator it = days.begin();
        while (it != days.end()) {
            if (!it.value().dirty() && it.key() != m_currentDayStart) {
                it = days.erase(it);
            } else {
                ++it;
            }
        }
    }
}

bool Recorder::writeBatch(const QList<Segment> &batch, const QList<DayRecord *> &owners,
                          QString *error) {
    QString writeError;
    bool written = m_backend->writeSegments(batch, &writeError);
    if (!written && m_backend->reconnect(&writeError)) {
        written = m_backend->writeSegments(batch, &writeError);
    }
    if (!written) {
        if (error != nullptr) {
            *error = writeError;
        }
        return false;
    }
    for (int i = 0; i < owners.size(); ++i) {
        owners.at(i)->markClean();
    }
    return true;
}

void Recorder::clearCache() {
    for (int i = 0; i < m_points.size(); ++i) {
        m_points[i].days.clear();
    }
    m_currentDayStart = 0;
    m_flushing = false;
    m_flushCursor = 0;
}

bool Recorder::restoreToday(QString *error) {
    clearCache();
    const qint64 now = m_clock.nowMs();
    m_currentDayStart = DayRecord::dayStartOf(now);
    if (m_points.isEmpty()) {
        return true;
    }
    QList<qint64> linkIds;
    linkIds.reserve(m_points.size());
    QHash<qint64, int> indexByLink;
    indexByLink.reserve(m_points.size());
    for (int i = 0; i < m_points.size(); ++i) {
        const qint64 linkId = m_points.at(i).point.linkId;
        linkIds.append(linkId);
        indexByLink.insert(linkId, i);
    }
    class RestoreDaySink : public SegmentSink {
    public:
        RestoreDaySink(Recorder *owner, const QHash<qint64, int> &indexByLink, qint64 dayStartMs)
            : m_owner(owner)
            , m_indexByLink(indexByLink)
            , m_dayStartMs(dayStartMs)
        {
        }

        bool onSegment(const Segment &segment) override {
            if (segment.startMs != m_dayStartMs) {
                return true;
            }
            const QHash<qint64, int>::const_iterator it = m_indexByLink.constFind(segment.linkId);
            if (it == m_indexByLink.constEnd()) {
                return true;
            }
            PointState &state = m_owner->m_points[it.value()];
            const qint64 periodMs = state.point.periodMs;
            DayRecord *day = m_owner->dayOf(&state, m_dayStartMs);
            QList<double> slotValues;
            slotValues.reserve(day->slotCount());
            for (int k = 0; k < day->slotCount(); ++k) {
                slotValues.append(CurveCodec::missingValue());
            }
            for (int p = 0; p < segment.points.size(); ++p) {
                const HistoryPoint &point = segment.points.at(p);
                const qint64 offset = point.timeMs - m_dayStartMs;
                if (periodMs <= 0 || offset < 0 || offset % periodMs != 0) {
                    continue;
                }
                const qint64 index = offset / periodMs;
                if (index < slotValues.size() && isGoodPoint(point)) {
                    slotValues[static_cast<int>(index)] = point.value;
                }
            }
            day->restoreSlots(slotValues);
            return true;
        }

    private:
        Recorder *m_owner;
        const QHash<qint64, int> &m_indexByLink;
        qint64 m_dayStartMs;
    };

    RestoreDaySink sink(this, indexByLink, m_currentDayStart);
    return m_backend->streamSegments(linkIds, kStoreMinute, m_currentDayStart,
                                     m_currentDayStart + kMsPerDay, &sink, error);
}

DayRecord *Recorder::dayOf(PointState *state, qint64 dayStartMs) {
    QMap<qint64, DayRecord>::iterator it = state->days.find(dayStartMs);
    if (it == state->days.end()) {
        const int periodMinutes = isValidMinutePeriodMs(state->point.periodMs)
            ? static_cast<int>(state->point.periodMs / kMsPerMinute)
            : 0;
        it = state->days.insert(dayStartMs, DayRecord(dayStartMs, periodMinutes));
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
