#ifndef ARP_HISSTORE_STORE_UNITS_H
#define ARP_HISSTORE_STORE_UNITS_H

#include "arp/hisstore/export.h"

#include <QtGlobal>

namespace arp {
namespace hisstore {

/* HTDAYSTORE.STOREMODE：1 分钟级，2 秒级。其他取值不存储。 */
enum StoreMode {
    kStoreMinute = 1,
    kStoreSecond = 2
};

/*
 * 登记的 STOREPERIOD 换算成毫秒。所有单位换算只在这里做：
 * 分钟级的 STOREPERIOD 单位是分钟（待确认，见 README），秒级是秒。
 * 其他 STOREMODE，或周期不大于零、不能整除一天（分钟级）时返回 0。
 */
ARP_HISSTORE_QUERY_EXPORT qint64 storePeriodMs(int storeMode, qint64 storePeriod);

/* 一个存储段的长度：分钟级是一天，秒级是一小时。 */
ARP_HISSTORE_QUERY_EXPORT qint64 segmentLengthMs(int storeMode);

/* 包含 timeMs 的段的起点：分钟级是本地零点，秒级是整点。 */
ARP_HISSTORE_QUERY_EXPORT qint64 segmentStartOf(int storeMode, qint64 timeMs);

} // namespace hisstore
} // namespace arp

#endif
