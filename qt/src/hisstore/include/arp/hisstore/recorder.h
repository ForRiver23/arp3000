#ifndef ARP_HISSTORE_RECORDER_H
#define ARP_HISSTORE_RECORDER_H

#include "arp/hisstore/clock.h"
#include "arp/hisstore/day_record.h"
#include "arp/hisstore/history_writer.h"

#include "arp/rtdb/rtdb_mng.h"

#include <QList>
#include <QMap>
#include <QString>

namespace arp {
namespace hisstore {

/* 一个历史存储点：HTDAYSTORE.ID 作为 linkId，遥测的 SIGID 是 YCSIGNALID。 */
struct StorePoint {
    qint64 linkId;
    qint64 sigId;
    int periodMinutes;

    StorePoint();
};

/*
 * 采样与写库。
 * tick() 按时钟的当前时间，对每个点读一次实时库断面，有效的值进入当天的时段。
 * 品质无效（阻塞、非当前值或无效）的断面不进入统计，时段保持缺数。
 * flush() 把有改动的日记录写进 HTDAYSTORE_DATA，失败时重连一次再写，仍失败就保留待写状态，
 * 内存里的当天数据不丢，下次 flush 再写。
 * 已经结束、写过库的旧日从内存里移除。
 */
class Recorder {
public:
    Recorder(const Clock &clock, rtdb::RtdbMng *rtdb, HistoryWriter *writer);

    bool addPoint(const StorePoint &point, QString *error);

    void tick();

    bool flush(QString *error);

    /* 启动时读回当天已有的曲线，让重启不会把当天已写的部分覆盖掉。 */
    bool restoreToday(QString *error);

    int pointCount() const;
    int pendingDayCount() const;
    qint64 nowMs() const;

private:
    struct PointState {
        StorePoint point;
        QMap<qint64, DayRecord> days;
    };

    DayRecord *dayOf(PointState *state, qint64 dayStartMs);
    bool writeDirty(PointState *state, QString *error);

    Clock m_clock;
    rtdb::RtdbMng *m_rtdb;
    HistoryWriter *m_writer;
    QList<PointState> m_points;
    qint64 m_currentDayStart;
};

} // namespace hisstore
} // namespace arp

#endif
