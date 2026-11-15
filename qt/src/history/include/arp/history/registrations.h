#ifndef ARP_HISTORY_REGISTRATIONS_H
#define ARP_HISTORY_REGISTRATIONS_H

#include <QList>
#include <QString>
#include <QtGlobal>

namespace arp {
namespace db {
class Database;
}

namespace history {

/* 历史登记的一行（HTDAYSTORE），字段名同原列。SIGTYPE：1 遥测、3 遥脉；STOREMODE：1 分钟级、2 秒级；
 * ID 就是 hisstore 存储的 LINKID。 */
struct HTDAYSTORE {
    qint64 ID = 0;
    qint64 SIGTYPE = 0;
    qint64 SIGID = 0;
    QString SIGNAME;
    qint64 STOREMODE = 0;
    qint64 STOREPERIOD = 0;
    QString SITENAME;
    QString BAYNAME;
    QString EQUIPNAME;
};

const qint64 kSigTypeAnalog = 1;
const qint64 kSigTypePower = 3;

/*
 * 读全部遥测、遥脉的历史登记，按厂站、间隔、设备、名称排序（适配层：选点树要的登记清单应由 hisstore
 * 提供，曲线查询、报表共用，docs/ui/curve-query.md 第 7 节第 3 条；在那之前这里自己读）。
 */
bool loadRegistrations(db::Database *db, QList<HTDAYSTORE> *out, QString *error);

/* 选点树和表头里写的点名：名称（分钟）/ 名称（秒级）。 */
QString registrationLabel(const HTDAYSTORE &registration);

}  // namespace history
}  // namespace arp

#endif
