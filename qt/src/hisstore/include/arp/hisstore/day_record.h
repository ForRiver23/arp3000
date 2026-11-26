#ifndef ARP_HISSTORE_DAY_RECORD_H
#define ARP_HISSTORE_DAY_RECORD_H

#include "arp/hisstore/export.h"

#include <QByteArray>
#include <QList>
#include <QtGlobal>

namespace arp {
namespace hisstore {

/*
 * 一天一个点的统计。
 * 一天按存储周期切成时段：周期（分钟）必须能整除 1440，每个时段存一个值。
 * 时段内第一次有效采样定为该时段的值，无效采样不进入时段，没有有效值的时段是缺数（NaN）。
 * 统计全部来自时段值，所以重启后用库里的曲线就能重算：
 *   MAXVALUE/MINVALUE 是时段值的最大、最小，MAXTIME/MINTIME 是第一次出现的时段起始时间；
 *   AVGVALUE 是时段值的平均，SUMVALUE 是时段值之和。
 *   PEAKVALUE、VALLEYVALUE 暂与最大、最小相同，分时峰谷规则以后按报表需要补。
 * 整点值（CLOCKVALUE）第 h 项是第 h 个整点内最后一个有效时段的值，没有则缺数。
 * 时段按 1440 分钟计算，夏令时切换日的时段会错开一小时。本部署不跨夏令时。
 */
struct ARP_HISSTORE_QUERY_EXPORT DayStats {
    bool hasValue;
    double maxValue;
    double minValue;
    qint64 maxTimeMs;
    qint64 minTimeMs;
    double avgValue;
    double sumValue;

    DayStats();
};

class ARP_HISSTORE_QUERY_EXPORT DayRecord {
public:
    enum {
        kMinutesPerDay = 1440
    };

    DayRecord(qint64 dayStartMs, int periodMinutes);

    /* 包含 nowMs 的那一天的本地零点，单位毫秒。 */
    static qint64 dayStartOf(qint64 nowMs);

    qint64 dayStartMs() const;
    int periodMinutes() const;
    int slotCount() const;
    qint64 slotStartMs(int index) const;
    double slotValue(int index) const;
    bool contains(qint64 nowMs) const;

    /*
     * 记一次采样。nowMs 不在本日返回 false。
     * 有效且不是 NaN 的采样定第一次出现时的时段值。
     * 只在两种情况下把日记录标记为待写：本日第一次采样（这一天要有一行，即使全是缺数），
     * 或者某个时段的值刚定下来。时段值定下后同一时段的采样不改变内容，不再重写这一行，
     * 所以写库的行数是「每个周期每点一行」，而不是「每次写库每点一行」。
     */
    bool addSample(qint64 nowMs, double value, bool valid);

    /* 从库里恢复曲线，点数必须等于 slotCount()。恢复后的记录是已写入的，不待写，库里已有这一行。 */
    bool restoreSlots(const QList<double> &slots);

    DayStats stats() const;
    QByteArray curveBlob() const;
    QByteArray clockBlob() const;

    bool dirty() const;
    void markClean();

private:
    qint64 m_dayStartMs;
    int m_periodMinutes;
    QList<double> m_slots;
    bool m_dirty;
    /* 本日已经采样过（或已从库里恢复），库里应当有这一行。 */
    bool m_sampled;
};

} // namespace hisstore
} // namespace arp

#endif
