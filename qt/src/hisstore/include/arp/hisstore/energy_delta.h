#ifndef ARP_HISSTORE_ENERGY_DELTA_H
#define ARP_HISSTORE_ENERGY_DELTA_H

#include "arp/hisstore/export.h"

#include "arp/hisstore/history_point.h"

#include <QList>
#include <QtGlobal>

namespace arp {
namespace hisstore {

/* 表底变小的一段（回零或换表）：前一个可用读数到后一个可用读数。这一段不计入增量。 */
struct EnergyReset {
    qint64 beforeMs;
    double beforeValue;
    qint64 afterMs;
    double afterValue;

    EnergyReset(qint64 before = 0, double valueBefore = 0.0, qint64 after = 0,
                double valueAfter = 0.0)
        : beforeMs(before)
        , beforeValue(valueBefore)
        , afterMs(after)
        , afterValue(valueAfter)
    {
    }
};

/*
 * 遥脉表底在 (t1, t2] 上的增量。规则（用户定）：表底回零或换表那段不计入并标出，不猜量程。
 *  - 起点读数是 t1 时刻（含）之前最后一个可用读数；没有时以 (t1, t2] 里第一个可用读数为起点。
 *  - 相邻两个可用读数，后者小于前者（回零或换表）时这一段不计入，记进 resets；不按量程猜翻转。
 *  - 品质不可用的读数跳过，它两边的可用读数直接相连。
 *  - delta 按不回零的各段分别相减再相加：没有回零时就是 last - first，与两次读表底相减按位相同。
 * hasBase 为假表示 t2 之前没有可用读数，delta 为 0。
 * 终点含 t2：日电量是次日 0 时与当日 0 时的表底之差，读的范围要到 t2（含）。
 */
struct ARP_HISSTORE_QUERY_EXPORT EnergyDelta {
    bool hasBase;
    qint64 firstMs;
    double firstValue;
    qint64 lastMs;
    double lastValue;
    double delta;
    QList<EnergyReset> resets;

    EnergyDelta();
};

/* 逐点累计 EnergyDelta：点按时间升序加入，晚于 t2 的点不起作用。 */
class ARP_HISSTORE_QUERY_EXPORT EnergyAccumulator {
public:
    EnergyAccumulator(qint64 t1, qint64 t2);

    void add(const HistoryPoint &point);
    void addAll(const QList<HistoryPoint> &points);
    EnergyDelta result() const;

private:
    qint64 m_t1;
    qint64 m_t2;
    /* 当前这一段（上次回零以来）起点的读数，和此前各段的增量之和。 */
    double m_runStart;
    double m_closedRuns;
    EnergyDelta m_result;
};

/* 在按时间升序的 points 上算 (t1, t2] 的增量。 */
ARP_HISSTORE_QUERY_EXPORT EnergyDelta energyDelta(const QList<HistoryPoint> &points, qint64 t1, qint64 t2);

} // namespace hisstore
} // namespace arp

#endif
