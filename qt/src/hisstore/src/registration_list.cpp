#include "arp/hisstore/registration_list.h"

#include "arp/hisstore/store_units.h"

#include "arp/db/database.h"

namespace arp {
namespace hisstore {

namespace {

qint64 integerOf(const DbValue &value) {
    if (value.isNull()) {
        return 0;
    }
    bool ok = false;
    const qint64 number = value.text().toLongLong(&ok);
    if (ok) {
        return number;
    }
    const double real = value.text().toDouble(&ok);
    return ok ? static_cast<qint64>(real) : 0;
}

QString textOf(const DbValue &value) {
    return value.isNull() ? QString() : value.text().trimmed();
}

} // namespace

RegistrationList::RegistrationList() {
}

bool RegistrationList::load(arp::db::Database *db, QString *error) {
    if (db == nullptr || !db->isOpen()) {
        *error = QStringLiteral("没有连上数据库");
        return false;
    }
    QList<DbRow> rows;
    const QString sql = QStringLiteral(
        "SELECT ID, SIGTYPE, SIGID, SIGNAME, STOREMODE, STOREPERIOD, SITENAME, BAYNAME, EQUIPNAME "
        "FROM HTDAYSTORE WHERE SIGTYPE IN (1, 3) "
        "ORDER BY SITENAME, BAYNAME, EQUIPNAME, SIGNAME, STOREMODE, ID");
    if (!db->queryRows(sql, QList<DbParam>(), &rows, error)) {
        return false;
    }
    QList<acquire::HTDAYSTORE> items;
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &row = rows.at(i);
        if (row.size() < 9) {
            continue;
        }
        acquire::HTDAYSTORE item;
        item.ID = integerOf(row.at(0));
        item.SIGTYPE = integerOf(row.at(1));
        item.SIGID = integerOf(row.at(2));
        item.SIGNAME = textOf(row.at(3));
        item.STOREMODE = integerOf(row.at(4));
        item.STOREPERIOD = integerOf(row.at(5));
        item.SITENAME = textOf(row.at(6));
        item.BAYNAME = textOf(row.at(7));
        item.EQUIPNAME = textOf(row.at(8));
        items.append(item);
    }
    setRegistrations(items);
    return true;
}

void RegistrationList::setRegistrations(const QList<acquire::HTDAYSTORE> &registrations) {
    m_items = registrations;
    index();
}

void RegistrationList::index() {
    m_byId.clear();
    for (int i = 0; i < m_items.size(); ++i) {
        if (!m_byId.contains(m_items.at(i).ID)) {
            m_byId.insert(m_items.at(i).ID, i);
        }
    }
}

const QList<acquire::HTDAYSTORE> &RegistrationList::all() const {
    return m_items;
}

bool RegistrationList::isEmpty() const {
    return m_items.isEmpty();
}

const acquire::HTDAYSTORE *RegistrationList::find(qint64 id) const {
    const QHash<qint64, int>::const_iterator it = m_byId.constFind(id);
    return it == m_byId.constEnd() ? nullptr : &m_items.at(it.value());
}

const acquire::HTDAYSTORE *RegistrationList::findSignal(qint64 sigType, qint64 sigId) const {
    const acquire::HTDAYSTORE *chosen = nullptr;
    for (int i = 0; i < m_items.size(); ++i) {
        const acquire::HTDAYSTORE &item = m_items.at(i);
        if (item.SIGTYPE != sigType || item.SIGID != sigId) {
            continue;
        }
        if (item.STOREMODE == kStoreMinute) {
            return &item;
        }
        if (chosen == nullptr) {
            chosen = &item;
        }
    }
    return chosen;
}

QList<SiteGroup> RegistrationList::tree() const {
    QList<SiteGroup> sites;
    QHash<QString, int> siteAt;
    QHash<QString, int> bayAt;
    QHash<QString, int> equipAt;
    const QChar separator(0x1f);
    for (int i = 0; i < m_items.size(); ++i) {
        const acquire::HTDAYSTORE &item = m_items.at(i);
        const QString sitePath = item.SITENAME;
        const QString bayPath = sitePath + separator + item.BAYNAME;
        const QString equipPath = bayPath + separator + item.EQUIPNAME;
        if (!siteAt.contains(sitePath)) {
            siteAt.insert(sitePath, sites.size());
            SiteGroup site;
            site.SITENAME = item.SITENAME;
            sites.append(site);
        }
        SiteGroup &site = sites[siteAt.value(sitePath)];
        if (!bayAt.contains(bayPath)) {
            bayAt.insert(bayPath, site.bays.size());
            BayGroup bay;
            bay.BAYNAME = item.BAYNAME;
            site.bays.append(bay);
        }
        BayGroup &bay = site.bays[bayAt.value(bayPath)];
        if (!equipAt.contains(equipPath)) {
            equipAt.insert(equipPath, bay.equipments.size());
            EquipGroup equip;
            equip.EQUIPNAME = item.EQUIPNAME;
            bay.equipments.append(equip);
        }
        bay.equipments[equipAt.value(equipPath)].points.append(i);
    }
    return sites;
}

} // namespace hisstore
} // namespace arp
