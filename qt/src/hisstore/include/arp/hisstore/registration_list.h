#ifndef ARP_HISSTORE_REGISTRATION_LIST_H
#define ARP_HISSTORE_REGISTRATION_LIST_H

#include "arp/hisstore/export.h"

#include "arp/acquire/history_tables.h"

#include <QHash>
#include <QList>
#include <QString>
#include <QtGlobal>

namespace arp {

namespace db {
class Database;
}

namespace hisstore {

/* 登记树的设备层：点是清单里的下标。名称是库里的原文去掉首尾空白，可能为空。 */
struct EquipGroup {
    QString EQUIPNAME;
    QList<int> points;
};

/* 登记树的间隔层。 */
struct BayGroup {
    QString BAYNAME;
    QList<EquipGroup> equipments;
};

/* 登记树的厂站层。 */
struct SiteGroup {
    QString SITENAME;
    QList<BayGroup> bays;
};

/*
 * 历史登记清单（HTDAYSTORE），报表、历史查询、曲线查询共用：同一种读法、同一棵树、同一种找法。
 *  - 只要本模块存的登记：SIGTYPE 1 遥测、3 遥脉（见 hisstore_main 的登记规则）。
 *  - 次序：厂站、间隔、设备、点名、存储方式（库里排序）；名称去掉首尾空白（定长列可能补了空格）。
 *  - tree()：厂站 → 间隔 → 设备 → 点，各层按清单里第一次出现的先后，名称相同的归一组。
 *  - findSignal：同一个点（SIGTYPE、SIGID）有分钟级和秒级两条登记时取分钟级（保留得久，报表、
 *    主接线图打开曲线都用它）；只有秒级时取第一条。
 */
class ARP_HISSTORE_QUERY_EXPORT RegistrationList {
public:
    RegistrationList();

    bool load(arp::db::Database *db, QString *error);
    /* 不读库，直接给清单（自检、内存后端）。次序照给的。 */
    void setRegistrations(const QList<acquire::HTDAYSTORE> &registrations);

    const QList<acquire::HTDAYSTORE> &all() const;
    bool isEmpty() const;
    /* 按 ID（即 LINKID）找，没有时返回空指针。 */
    const acquire::HTDAYSTORE *find(qint64 id) const;
    const acquire::HTDAYSTORE *findSignal(qint64 sigType, qint64 sigId) const;
    QList<SiteGroup> tree() const;

private:
    void index();

    QList<acquire::HTDAYSTORE> m_items;
    QHash<qint64, int> m_byId;
};

} // namespace hisstore
} // namespace arp

#endif
