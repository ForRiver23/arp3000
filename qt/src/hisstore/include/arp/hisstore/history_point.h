#ifndef ARP_HISSTORE_HISTORY_POINT_H
#define ARP_HISSTORE_HISTORY_POINT_H

#include "arp/scada/quality.h"

#include <QtGlobal>

#include <cmath>

namespace arp {
namespace hisstore {

/*
 * 历史数据的一个变化点：从 timeMs 起，值为 value、品质为 quality，一直保持到下一个点。
 * quality 与实时库 STATUS 同一套位（arp/scada/quality.h），0 表示正常。
 * value 是 double，按原样存取，不做舍入。
 */
struct HistoryPoint {
    qint64 timeMs;
    double value;
    qint64 quality;

    HistoryPoint(qint64 time = 0, double initialValue = 0.0, qint64 initialQuality = 0)
        : timeMs(time)
        , value(initialValue)
        , quality(initialQuality)
    {
    }
};

/* 点是否可用于统计：品质不是阻塞、非当前值、无效，且值为有限数（排除 NaN 与 ±Inf）。 */
inline bool isGoodPoint(const HistoryPoint &point) {
    return !scada::quality::blocksValue(point.quality) && std::isfinite(point.value);
}

} // namespace hisstore
} // namespace arp

#endif
