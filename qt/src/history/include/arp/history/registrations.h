#ifndef ARP_HISTORY_REGISTRATIONS_H
#define ARP_HISTORY_REGISTRATIONS_H

#include "arp/acquire/history_tables.h"

#include <QString>
#include <QtGlobal>

namespace arp {
namespace history {

/*
 * 历史登记的一行（HTDAYSTORE），字段名同原列。SIGTYPE：1 遥测、3 遥脉；STOREMODE：1 分钟级、2 秒级；
 * ID 就是 hisstore 存储的 LINKID。登记清单（读法、树、按信号找）用 hisstore 的 RegistrationList，
 * 与曲线查询、报表共用一份。
 */
typedef acquire::HTDAYSTORE HTDAYSTORE;

const qint64 kSigTypeAnalog = 1;
const qint64 kSigTypePower = 3;

/* 选点树和表头里写的点名：名称（分钟）/ 名称（秒级）。 */
QString registrationLabel(const HTDAYSTORE &registration);

}  // namespace history
}  // namespace arp

#endif
