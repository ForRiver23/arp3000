#ifndef ARP_REPORT_STAT_ENGINE_H
#define ARP_REPORT_STAT_ENGINE_H

/*
 * NS3000-S 47 种位域统计码（CELLINFOU.CELLTYPE = 4352～8966）二级统计引擎（内部使用）。
 * 在一次报表运行内按 (linkId, storeMode) 缓存日/月/年统计结果，支持：
 *  - Mode 0：时段内全量有效采样点聚合（hisstore::HistoryQuery::aggregate，含极值精确发生时刻）；
 *  - Mode 1：仅按 24 整点值统计；
 *  - 遥测合格率 / 越上限率 / 越下限率（按单元格 UP / LOW 限值）；
 *  - 电度表计数、整点时段电量、日/月/年累计与极值日期（含表底回零检测）。
 */

#include "arp/hisstore/energy_delta.h"

#include <QHash>
#include <QList>
#include <QPair>
#include <QString>
#include <QVector>
#include <QtGlobal>

namespace arp {
namespace report {

class HistoryReader;
class Period;
struct Cell;

class StatEngine {
public:
    StatEngine(HistoryReader *history, const Period &period, qint64 nowMs,
                     int maxMinMode);

    /* 计算某单元格所需预读的 [fromMs, toMs) 范围；若无需预读（未来或越界）返回 false。 */
    bool prefetchRange(int statType, qint64 offset, qint64 *fromMs, qint64 *toMs) const;

    /* 按 NS3000-S 统计码求值并填入 cell（数值或时刻串，缺数写原因，未来/越界留空）。 */
    void evaluate(qint64 linkId, int storeMode, int statType, qint64 offset, Cell *cell,
                  QString *firstError);

private:
    struct DayAnalogStat {
        qint64 dayStartMs = 0;
        bool hasValue = false;
        double maxVal = 0.0;
        double minVal = 0.0;
        qint64 maxTimeMs = 0;
        qint64 minTimeMs = 0;
        double avgVal = 0.0;
        double weight = 0.0;
    };

    struct PeriodAnalogStat {
        bool hasValue = false;
        double maxVal = 0.0;
        double minVal = 0.0;
        qint64 maxTimeMs = 0;
        qint64 minTimeMs = 0;
        double avgVal = 0.0;
        double totalWeight = 0.0;
    };

    struct DayPowerStat {
        qint64 dayStartMs = 0;
        bool hasHourStat = false;
        double maxHourEnergy = 0.0;
        double minHourEnergy = 0.0;
        qint64 maxHourMs = 0;
        qint64 minHourMs = 0;
        double avgHourEnergy = 0.0;
        bool hasSum = false;
        double sumEnergy = 0.0;
        bool hasValley = false;
        double valleyEnergy = 0.0;
        bool hasFlat = false;
        double flatEnergy = 0.0;
        QList<hisstore::EnergyReset> resets;
    };

    struct PeriodPowerStat {
        bool hasValue = false;
        double maxVal = 0.0;
        double minVal = 0.0;
        qint64 maxTimeMs = 0;
        qint64 minTimeMs = 0;
        double avgVal = 0.0;
        double sumVal = 0.0;
        QList<hisstore::EnergyReset> resets;
    };

    typedef QPair<qint64, int> Key;

    DayAnalogStat computeDayAnalog(qint64 linkId, int storeMode, qint64 startMs, qint64 endMs,
                                   QString *firstError);
    const QVector<DayAnalogStat> &monthDaysAnalog(qint64 linkId, int storeMode, QString *firstError);
    const QVector<PeriodAnalogStat> &yearMonthsAnalog(qint64 linkId, int storeMode, QString *firstError);
    PeriodAnalogStat aggregateAnalogList(const QVector<DayAnalogStat> &days) const;
    PeriodAnalogStat aggregateAnalogMonths(const QVector<PeriodAnalogStat> &months) const;
    const QVector<double> &clockSamples(qint64 linkId, int storeMode, QString *firstError);

    DayPowerStat computeDayPower(qint64 linkId, int storeMode, qint64 startMs, qint64 endMs,
                                 QString *firstError);
    const QVector<DayPowerStat> &monthDaysPower(qint64 linkId, int storeMode, QString *firstError);
    const QVector<PeriodPowerStat> &yearMonthsPower(qint64 linkId, int storeMode, QString *firstError);
    PeriodPowerStat aggregatePowerDays(const QVector<DayPowerStat> &days) const;
    PeriodPowerStat aggregatePowerMonths(const QVector<PeriodPowerStat> &months) const;

    void evaluateDayAnalog(qint64 linkId, int storeMode, int statType, qint64 offset, Cell *cell,
                           QString *firstError);
    void evaluateMonthAnalog(qint64 linkId, int storeMode, int statType, qint64 offset, Cell *cell,
                             QString *firstError);
    void evaluateYearAnalog(qint64 linkId, int storeMode, int statType, qint64 offset, Cell *cell,
                            QString *firstError);
    void evaluateDayPower(qint64 linkId, int storeMode, int statType, qint64 offset, Cell *cell,
                          QString *firstError);
    void evaluateMonthPower(qint64 linkId, int storeMode, int statType, qint64 offset, Cell *cell,
                            QString *firstError);
    void evaluateYearPower(qint64 linkId, int storeMode, int statType, qint64 offset, Cell *cell,
                           QString *firstError);
    void evaluateRatio(qint64 linkId, int storeMode, int mode, Cell *cell, QString *firstError);
    void readInstantPoint(qint64 linkId, int storeMode, qint64 atMs, Cell *cell, QString *firstError);

    HistoryReader *m_history;
    const Period &m_period;
    qint64 m_nowMs;
    int m_maxMinMode;

    QHash<Key, DayAnalogStat> m_dayAnalogCache;
    QHash<Key, QVector<DayAnalogStat> > m_monthAnalogDaysCache;
    QHash<Key, QVector<PeriodAnalogStat> > m_yearAnalogMonthsCache;
    QHash<Key, QVector<double> > m_clockSamplesCache;
    QHash<Key, DayPowerStat> m_dayPowerCache;
    QHash<Key, QVector<DayPowerStat> > m_monthPowerDaysCache;
    QHash<Key, QVector<PeriodPowerStat> > m_yearPowerMonthsCache;
};

} // namespace report
} // namespace arp

#endif
