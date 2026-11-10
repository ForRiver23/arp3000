#include "arp/hisstore/store_units.h"

#include <QDate>
#include <QDateTime>
#include <QTime>

namespace arp {
namespace hisstore {

namespace {

const qint64 kMsPerSecond = 1000;
const qint64 kMsPerMinute = 60 * kMsPerSecond;
const qint64 kMsPerHour = 60 * kMsPerMinute;
const qint64 kMsPerDay = 24 * kMsPerHour;

} // namespace

qint64 storePeriodMs(int storeMode, qint64 storePeriod) {
    if (storePeriod <= 0) {
        return 0;
    }
    if (storeMode == kStoreMinute) {
        if ((24 * 60) % storePeriod != 0) {
            return 0;
        }
        return storePeriod * kMsPerMinute;
    }
    if (storeMode == kStoreSecond) {
        if (3600 % storePeriod != 0) {
            return 0;
        }
        return storePeriod * kMsPerSecond;
    }
    return 0;
}

qint64 segmentLengthMs(int storeMode) {
    return storeMode == kStoreSecond ? kMsPerHour : kMsPerDay;
}

qint64 segmentStartOf(int storeMode, qint64 timeMs) {
    const QDateTime when = QDateTime::fromMSecsSinceEpoch(timeMs);
    if (storeMode == kStoreSecond) {
        const QDateTime hour(when.date(), QTime(when.time().hour(), 0, 0));
        return hour.toMSecsSinceEpoch();
    }
    return QDateTime(when.date(), QTime(0, 0, 0)).toMSecsSinceEpoch();
}

} // namespace hisstore
} // namespace arp
