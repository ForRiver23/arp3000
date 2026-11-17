#include "arp/hisstore/second_recorder.h"

#include "arp/hisstore/curve_codec.h"
#include "arp/hisstore/history_aggregate.h"
#include "arp/hisstore/store_units.h"
#include "arp/scada/quality.h"

#include <QDateTime>
#include <QtGlobal>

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
    m_currentHour = segmentStartOf(kStoreSecond, now);
    // 前置停了、崩了（现场数据心跳停了）：断面上停住的值按品质无效记，与分钟级记录器一致。
    const bool stale = m_rtdb->dataStale(QDateTime::currentMSecsSinceEpoch());
    for (int i = 0; i < m_channels.size(); ++i) {
        Channel &channel = m_channels[i];
        if (channel.hasSample && now - channel.lastSampleMs < channel.point.periodMs) {
            continue;
        }
        double value = 0.0;
        qint64 quality = 0;
        if (!readStoreSample(m_rtdb, channel.point.sigType, channel.point.sigId, &value, &quality)) {
            continue;
        }
        if (stale) {
            quality |= scada::quality::Invalid;
        }
        channel.hasSample = true;
        channel.lastSampleMs = now;
        /* 每个采样到的整点都有段，即使这一小时没有变化。 */
        Hour *hour = hourOf(&channel, m_currentHour);
        const bool changed = !channel.hasLast || quality != channel.last.quality
                             || !sameValue(value, channel.last.value);
        if (!changed) {
            continue;
        }
        const HistoryPoint point(now, value, quality);
        if (!hour->points.isEmpty() && hour->points.last().timeMs == now) {
            hour->points[hour->points.size() - 1] = point;
        } else {
            hour->points.append(point);
        }
        hour->dirty = true;
        channel.last = point;
        channel.hasLast = true;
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

bool SecondRecorder::restoreCurrentHour(QString *error) {
    const qint64 now = m_clock.nowMs();
    m_currentHour = segmentStartOf(kStoreSecond, now);
    bool ok = true;
    for (int i = 0; i < m_channels.size(); ++i) {
        Channel &channel = m_channels[i];
        QList<Segment> segments;
        if (!m_backend->readSegments(channel.point.linkId, kStoreSecond, m_currentHour - kMsPerHour,
                                     now + 1, &segments, error)) {
            ok = false;
            continue;
        }
        channel.hasLast = false;
        for (int s = 0; s < segments.size(); ++s) {
            const QList<HistoryPoint> &points = segments.at(s).points;
            for (int p = 0; p < points.size(); ++p) {
                if (points.at(p).timeMs <= now) {
                    channel.last = points.at(p);
                    channel.hasLast = true;
                }
            }
            if (segments.at(s).startMs == m_currentHour) {
                Hour hour;
                hour.points = points;
                hour.dirty = false;
                channel.hours.insert(m_currentHour, hour);
            }
        }
    }
    return ok;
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
