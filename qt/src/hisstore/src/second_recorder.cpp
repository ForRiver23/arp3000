#include "arp/hisstore/second_recorder.h"

#include "arp/hisstore/curve_codec.h"
#include "arp/hisstore/history_aggregate.h"
#include "arp/hisstore/store_units.h"
#include "arp/scada/quality.h"

#include <QDateTime>
#include <QHash>
#include <QVector>
#include <QtGlobal>

#include <algorithm>
#include <cstdint>
#include <vector>

namespace arp {
namespace hisstore {

namespace {

const qint64 kMsPerHour = 3600000;
/* 每批写库的段数，与分钟级相同。 */
const int kWriteBatch = 500;

/* 段内的聚合转成段的统计。SUMVALUE 是时间加权的积分，单位为值·小时。 */
DayStats statsOf(const HistoryAggregate &aggregate) {
    DayStats stats;
    stats.hasValue = aggregate.hasValue;
    stats.maxValue = aggregate.maxValue;
    stats.minValue = aggregate.minValue;
    stats.maxTimeMs = aggregate.maxTimeMs;
    stats.minTimeMs = aggregate.minTimeMs;
    stats.avgValue = aggregate.avgValue;
    if (aggregate.hasValue) {
        stats.sumValue = aggregate.avgValue * static_cast<double>(aggregate.validMs)
                         / static_cast<double>(kMsPerHour);
    }
    return stats;
}

} // namespace

SecondRecorder::Hour::Hour()
    : dirty(false)
{
}

SecondRecorder::Channel::Channel()
    : hasSample(false)
    , lastSampleMs(0)
    , lastSampleMonoMs(0)
    , hasLast(false)
{
}

SecondRecorder::SecondRecorder(const Clock &clock, rtdb::RtdbMng *rtdb, HistoryBackend *backend,
                               double deadband)
    : m_clock(clock)
    , m_rtdb(rtdb)
    , m_backend(backend)
    , m_deadband(deadband)
    , m_currentHour(0)
    , m_flushing(false)
    , m_flushCursor(0)
{
}

bool SecondRecorder::addPoint(const StorePoint &point, QString *error) {
    if (point.periodMs <= 0 || point.periodMs % 1000 != 0
        || 3600 % (point.periodMs / 1000) != 0) {
        if (error != nullptr) {
            *error = QStringLiteral("秒级存储周期 %1 毫秒不能整除一小时").arg(point.periodMs);
        }
        return false;
    }
    Channel channel;
    channel.point = point;
    m_channels.append(channel);
    return true;
}

SecondRecorder::Hour *SecondRecorder::hourOf(Channel *channel, qint64 hourStart) {
    QMap<qint64, Hour>::iterator it = channel->hours.find(hourStart);
    if (it == channel->hours.end()) {
        Hour hour;
        if (channel->hasLast) {
            hour.points.append(HistoryPoint(hourStart, channel->last.value, channel->last.quality));
        }
        hour.dirty = true;
        it = channel->hours.insert(hourStart, hour);
    }
    return &it.value();
}

bool SecondRecorder::sameValue(double a, double b) const {
    if (CurveCodec::isMissing(a) && CurveCodec::isMissing(b)) {
        return true;
    }
    if (CurveCodec::isMissing(a) || CurveCodec::isMissing(b)) {
        return false;
    }
    if (a == b) {
        return true;
    }
    return m_deadband > 0.0 && qAbs(a - b) <= m_deadband;
}

void SecondRecorder::tick() {
    const qint64 now = m_clock.nowMs();
    const qint64 monoNow = m_clock.monotonicMs();
    m_currentHour = segmentStartOf(kStoreSecond, now);
    // 前置停了、崩了（现场数据心跳停了）：断面上停住的值按品质无效记，与分钟级记录器一致。
    const bool stale = m_rtdb->dataStale(QDateTime::currentMSecsSinceEpoch());
    std::vector<std::int64_t> analogIds;
    QVector<int> analogIndices;
    std::vector<std::int64_t> powerIds;
    QVector<int> powerIndices;
    for (int i = 0; i < m_channels.size(); ++i) {
        const Channel &channel = m_channels.at(i);
        // 用单调时钟控制采样间隔（外部测试时钟发生回拨时 monoNow < lastSampleMonoMs 也立即重新锚定），
        // 避免系统墙钟 NTP 回拨导致采样永久停摆。
        if (channel.hasSample && monoNow >= channel.lastSampleMonoMs
            && monoNow - channel.lastSampleMonoMs < channel.point.periodMs) {
            continue;
        }
        if (channel.point.sigType == 3) {
            powerIds.push_back(channel.point.sigId);
            powerIndices.append(i);
        } else {
            analogIds.push_back(channel.point.sigId);
            analogIndices.append(i);
        }
    }
    const auto recordSample = [this, now, monoNow, stale](Channel &channel, double value,
                                                          qint64 quality) {
        if (stale) {
            quality |= scada::quality::Invalid;
        }
        channel.hasSample = true;
        channel.lastSampleMs = now;
        channel.lastSampleMonoMs = monoNow;
        /* 每个采样到的整点都有段，即使这一小时没有变化。 */
        Hour *hour = hourOf(&channel, m_currentHour);
        const bool changed = !channel.hasLast || quality != channel.last.quality
                             || !sameValue(value, channel.last.value);
        if (!changed) {
            return;
        }
        const HistoryPoint point(now, value, quality);
        if (hour->points.isEmpty() || hour->points.last().timeMs < now) {
            hour->points.append(point);
        } else if (hour->points.last().timeMs == now) {
            hour->points[hour->points.size() - 1] = point;
        } else {
            // 墙钟在同一小时内发生回拨时保持点序列按 timeMs 单调有序，避免聚合区间出现负时长。
            QList<HistoryPoint>::iterator pos = std::lower_bound(
                hour->points.begin(), hour->points.end(), now,
                [](const HistoryPoint &existing, qint64 targetMs) {
                    return existing.timeMs < targetMs;
                });
            if (pos != hour->points.end() && pos->timeMs == now) {
                *pos = point;
            } else {
                hour->points.insert(pos, point);
            }
        }
        hour->dirty = true;
        channel.last = point;
        channel.hasLast = true;
    };
    if (!analogIds.empty()) {
        std::vector<rtdb::AnalogValue> values;
        std::vector<bool> found;
        m_rtdb->readYcBatch(analogIds, &values, &found);
        for (int i = 0; i < analogIndices.size() && static_cast<std::size_t>(i) < found.size();
             ++i) {
            if (!found[static_cast<std::size_t>(i)]) {
                continue;
            }
            const rtdb::AnalogValue &sample = values[static_cast<std::size_t>(i)];
            recordSample(m_channels[analogIndices.at(i)], sample.REALVALUE, sample.STATUS);
        }
    }
    if (!powerIds.empty()) {
        std::vector<rtdb::PowerValue> values;
        std::vector<bool> found;
        m_rtdb->readPowerBatch(powerIds, &values, &found);
        for (int i = 0; i < powerIndices.size() && static_cast<std::size_t>(i) < found.size();
             ++i) {
            if (!found[static_cast<std::size_t>(i)]) {
                continue;
            }
            const rtdb::PowerValue &sample = values[static_cast<std::size_t>(i)];
            recordSample(m_channels[powerIndices.at(i)], sample.REALVALUE, sample.STATUS);
        }
    }
}

bool SecondRecorder::writeBatch(const QList<Segment> &batch, const QList<Hour *> &owners,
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
        owners.at(i)->dirty = false;
    }
    return true;
}

bool SecondRecorder::flush(QString *error) {
    m_flushing = true;
    m_flushCursor = 0;
    bool ok = true;
    while (m_flushing) {
        ok = flushNext(error) && ok;
    }
    return ok;
}

void SecondRecorder::startFlush() {
    if (!m_flushing) {
        m_flushing = true;
        m_flushCursor = 0;
    }
}

bool SecondRecorder::flushPending() const {
    return m_flushing;
}

bool SecondRecorder::flushNext(QString *error) {
    if (!m_flushing) {
        return true;
    }
    /* 从游标处按登记往后收集待写的小时段，凑够一批（一个登记的几小时不拆开）或到末尾为止。 */
    QList<Segment> batch;
    QList<Hour *> owners;
    while (m_flushCursor < m_channels.size() && batch.size() < kWriteBatch) {
        Channel &channel = m_channels[m_flushCursor];
        for (QMap<qint64, Hour>::iterator it = channel.hours.begin(); it != channel.hours.end();
             ++it) {
            Hour &hour = it.value();
            if (!hour.dirty) {
                continue;
            }
            const qint64 hourStart = it.key();
            Segment segment;
            segment.linkId = channel.point.linkId;
            segment.storeMode = kStoreSecond;
            segment.startMs = hourStart;
            segment.periodMs = 0;
            segment.points = hour.points;
            QList<TimeInterval> invalid;
            const HistoryAggregate aggregate =
                aggregatePoints(hour.points, hourStart, hourStart + kMsPerHour, &invalid);
            segment.stats = statsOf(aggregate);
            batch.append(segment);
            owners.append(&hour);
        }
        ++m_flushCursor;
    }
    const bool ok = batch.isEmpty() || writeBatch(batch, owners, error);
    if (m_flushCursor >= m_channels.size()) {
        m_flushing = false;
        dropWrittenHours();
    }
    return ok;
}

/* 已经结束、写过的旧小时从内存移除。 */
void SecondRecorder::dropWrittenHours() {
    for (int i = 0; i < m_channels.size(); ++i) {
        QMap<qint64, Hour> &hours = m_channels[i].hours;
        QMap<qint64, Hour>::iterator it = hours.begin();
        while (it != hours.end()) {
            if (!it.value().dirty && it.key() != m_currentHour) {
                it = hours.erase(it);
            } else {
                ++it;
            }
        }
    }
}

void SecondRecorder::clearCache() {
    for (int i = 0; i < m_channels.size(); ++i) {
        m_channels[i].hasSample = false;
        m_channels[i].lastSampleMs = 0;
        m_channels[i].lastSampleMonoMs = 0;
        m_channels[i].hasLast = false;
        m_channels[i].last = HistoryPoint();
        m_channels[i].hours.clear();
    }
    m_currentHour = 0;
    m_flushing = false;
    m_flushCursor = 0;
}

bool SecondRecorder::restoreCurrentHour(QString *error) {
    clearCache();
    const qint64 now = m_clock.nowMs();
    m_currentHour = segmentStartOf(kStoreSecond, now);
    if (m_channels.isEmpty()) {
        return true;
    }
    QList<qint64> linkIds;
    linkIds.reserve(m_channels.size());
    QHash<qint64, int> indexByLink;
    indexByLink.reserve(m_channels.size());
    for (int i = 0; i < m_channels.size(); ++i) {
        m_channels[i].hasLast = false;
        const qint64 linkId = m_channels.at(i).point.linkId;
        linkIds.append(linkId);
        indexByLink.insert(linkId, i);
    }
    class RestoreHourSink : public SegmentSink {
    public:
        RestoreHourSink(SecondRecorder *owner, const QHash<qint64, int> &indexByLink,
                        qint64 currentHour, qint64 nowMs)
            : m_owner(owner)
            , m_indexByLink(indexByLink)
            , m_currentHour(currentHour)
            , m_nowMs(nowMs)
        {
        }

        bool onSegment(const Segment &segment) override {
            const QHash<qint64, int>::const_iterator it = m_indexByLink.constFind(segment.linkId);
            if (it == m_indexByLink.constEnd()) {
                return true;
            }
            Channel &channel = m_owner->m_channels[it.value()];
            const QList<HistoryPoint> &points = segment.points;
            for (int p = 0; p < points.size(); ++p) {
                if (points.at(p).timeMs <= m_nowMs) {
                    channel.last = points.at(p);
                    channel.hasLast = true;
                }
            }
            if (segment.startMs == m_currentHour) {
                Hour hour;
                hour.points = points;
                hour.dirty = false;
                channel.hours.insert(m_currentHour, hour);
            }
            return true;
        }

    private:
        SecondRecorder *m_owner;
        const QHash<qint64, int> &m_indexByLink;
        qint64 m_currentHour;
        qint64 m_nowMs;
    };

    RestoreHourSink sink(this, indexByLink, m_currentHour, now);
    return m_backend->streamSegments(linkIds, kStoreSecond, m_currentHour - kMsPerHour, now + 1,
                                     &sink, error);
}

int SecondRecorder::pointCount() const {
    return m_channels.size();
}

int SecondRecorder::pendingHourCount() const {
    int pending = 0;
    for (int i = 0; i < m_channels.size(); ++i) {
        const QMap<qint64, Hour> &hours = m_channels.at(i).hours;
        for (QMap<qint64, Hour>::const_iterator it = hours.begin(); it != hours.end(); ++it) {
            if (it.value().dirty) {
                ++pending;
            }
        }
    }
    return pending;
}

} // namespace hisstore
} // namespace arp
