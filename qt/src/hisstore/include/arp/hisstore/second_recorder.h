#ifndef ARP_HISSTORE_SECOND_RECORDER_H
#define ARP_HISSTORE_SECOND_RECORDER_H

#include "arp/hisstore/clock.h"
#include "arp/hisstore/history_backend.h"
#include "arp/hisstore/recorder.h"

#include "arp/rtdb/rtdb_mng.h"

#include <QList>
#include <QMap>
#include <QString>

namespace arp {
namespace hisstore {

/*
 * 秒级采集与写库（STOREMODE = 2）。
 * 按登记的周期读实时库断面（不消费遥测队列，队列是 scada 的）。
 * 值或品质与上一个记录的点不同，就记一个变化点（毫秒时标、原值、品质）。
 * 缺省无损：deadband 为 0 时，只要值不同就记；大于 0 时，与上一个点相差不超过死区的值不记，
 * 这时查询结果是近似的，只用于有意的降采样。
 *
 * 每个整点一个段。段开头有一个承接点（时间为整点，值为整点前的最后一个值），
 * 所以查询只读当前段和前一段。段的统计 stats 在写库时按段内的点算出。
 * 当前小时每隔 flush 间隔写一次，成批写（每批 500 段，HistoryBackend::writeSegments），
 * 一批失败时重连一次再写，仍失败就保留这一批的待写状态；重启时读回当前小时继续记录。
 * 分摊写库与分钟级相同：startFlush()、flushNext()、flushPending()（见 Recorder、FlushPacer）。
 */
class SecondRecorder {
public:
    SecondRecorder(const Clock &clock, rtdb::RtdbMng *rtdb, HistoryBackend *backend,
                   double deadband);

    bool addPoint(const StorePoint &point, QString *error);

    void tick();

    bool flush(QString *error);

    void startFlush();
    bool flushPending() const;
    /* 写这一轮的下一批。返回假表示这一批没写成（仍待写，error 给出原因），这一轮照常往后走。 */
    bool flushNext(QString *error);

    /* 启动时读回当前小时的段和此前的最后一个点，继续从那里记录。 */
    bool restoreCurrentHour(QString *error);
    /* 清空全部内存小时段与上次采样状态（主备切换降备或重新升主读库前调用）。 */
    void clearCache();

    int pointCount() const;
    int pendingHourCount() const;

private:
    struct Hour {
        QList<HistoryPoint> points;
        bool dirty;

        Hour();
    };

    struct Channel {
        StorePoint point;
        bool hasSample;
        qint64 lastSampleMs;
        qint64 lastSampleMonoMs;
        bool hasLast;
        HistoryPoint last;
        QMap<qint64, Hour> hours;

        Channel();
    };

    Hour *hourOf(Channel *channel, qint64 hourStart);
    bool sameValue(double a, double b) const;
    bool writeBatch(const QList<Segment> &batch, const QList<Hour *> &owners, QString *error);
    void dropWrittenHours();

    Clock m_clock;
    rtdb::RtdbMng *m_rtdb;
    HistoryBackend *m_backend;
    double m_deadband;
    QList<Channel> m_channels;
    qint64 m_currentHour;
    /* 分摊写库：这一轮是否在写，下一批从第几个登记开始。 */
    bool m_flushing;
    int m_flushCursor;
};

} // namespace hisstore
} // namespace arp

#endif
