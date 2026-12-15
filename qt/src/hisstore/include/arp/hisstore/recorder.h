#ifndef ARP_HISSTORE_RECORDER_H
#define ARP_HISSTORE_RECORDER_H

#include "arp/hisstore/clock.h"
#include "arp/hisstore/day_record.h"
#include "arp/hisstore/history_backend.h"

#include "arp/rtdb/rtdb_mng.h"

#include <QList>
#include <QMap>
#include <QString>
#include <QVector>

#include <cstdint>
#include <vector>

namespace arp {
namespace hisstore {

/*
 * 一个历史存储登记：linkId 是 HTDAYSTORE.ID，sigId 是遥测的 SIGID（即 YCSIGNALID），
 * periodMs 由 storePeriodMs 换算得到，不在调用处换算。
 */
struct StorePoint {
    qint64 linkId;
    qint64 sigType;   /* 1 遥测（RTANALOG），3 遥脉（RTPOWER） */
    qint64 sigId;
    qint64 periodMs;

    StorePoint();
};

/* 按 SIGTYPE 读实时库断面：1 读遥测，3 读遥脉。读不到返回假。 */
bool readStoreSample(rtdb::RtdbMng *rtdb, qint64 sigType, qint64 sigId, double *value,
                     qint64 *status);

/*
 * 分钟级采样与写库。每个点每天一个段，段内每个时段一个点（缺数的时段是 NaN 且品质无效）。
 * tick() 按时钟的当前时间读实时库断面，有效的值进入当天的时段。
 * 品质不可用的断面不进入统计，时段保持缺数。
 * flush() 把有改动的日段成批（每批 kWriteBatch 段，HistoryBackend::writeSegments）写进后端，
 * 失败时重连一次再写，仍失败就保留这一批的待写状态，接着写下一批。
 * 已经结束、写过的旧日从内存移除。
 * 分摊写库（主循环用，见 FlushPacer）：startFlush() 开一轮，flushNext() 每次写一批，
 * flushPending() 为假表示这一轮写完。一轮里按点的顺序往后写；一轮开始后才改动、已经写过去的点
 * 留到下一轮。flush() 就是从头开一轮并一次写完。
 */
class Recorder {
public:
    Recorder(const Clock &clock, rtdb::RtdbMng *rtdb, HistoryBackend *backend);

    bool addPoint(const StorePoint &point, QString *error);

    void tick();

    bool flush(QString *error);

    void startFlush();
    bool flushPending() const;
    /* 写这一轮的下一批。返回假表示这一批没写成（仍待写，error 给出原因），这一轮照常往后走。 */
    bool flushNext(QString *error);

    /* 启动时读回当天已有的段，恢复时段值，重启不会把当天已写的部分覆盖掉。 */
    bool restoreToday(QString *error);
    /* 清空全部内存日段缓存（主备切换降备或重新升主读库前调用）。 */
    void clearCache();

    int pointCount() const;
    int pendingDayCount() const;
    qint64 nowMs() const;

private:
    struct PointState {
        StorePoint point;
        QMap<qint64, DayRecord> days;
    };

    DayRecord *dayOf(PointState *state, qint64 dayStartMs);
    void dropWrittenDays();
    bool writeBatch(const QList<Segment> &batch, const QList<DayRecord *> &owners,
                    QString *error);

    Clock m_clock;
    rtdb::RtdbMng *m_rtdb;
    HistoryBackend *m_backend;
    QList<PointState> m_points;
    // 预分组的遥测/遥脉点号与在 m_points 中的下标，供 tick() 一次无锁批量读断面。
    std::vector<std::int64_t> m_analogIds;
    QVector<int> m_analogIndices;
    std::vector<std::int64_t> m_powerIds;
    QVector<int> m_powerIndices;
    qint64 m_currentDayStart;
    /* 分摊写库：这一轮是否在写，下一批从第几个点开始。 */
    bool m_flushing;
    int m_flushCursor;
};

} // namespace hisstore
} // namespace arp

#endif
