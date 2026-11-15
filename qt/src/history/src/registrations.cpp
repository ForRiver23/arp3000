#include "arp/history/registrations.h"

#include "arp/db/database.h"
#include "arp/history/history_text.h"
#include "arp/history/sql_dialect.h"

namespace arp {
namespace history {

bool loadRegistrations(db::Database *db, QList<HTDAYSTORE> *out, QString *error) {
    if (db == nullptr || !db->isOpen()) {
        if (error != nullptr) {
            *error = HistoryText::tr("没有连上数据库");
        }
        return false;
    }
    QList<DbRow> rows;
    const QString sql = QStringLiteral(
        "SELECT ID, SIGTYPE, SIGID, SIGNAME, STOREMODE, STOREPERIOD, SITENAME, BAYNAME, EQUIPNAME "
        "FROM HTDAYSTORE WHERE SIGTYPE IN (1, 3) "
        "ORDER BY SITENAME, BAYNAME, EQUIPNAME, SIGNAME, STOREMODE");
    if (!db->queryRows(sql, QList<DbParam>(), &rows, error)) {
        return false;
    }
    out->clear();
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &row = rows.at(i);
        if (row.size() < 9) {
            continue;
        }
        HTDAYSTORE item;
        item.ID = SqlDialect::longOf(row.at(0));
        item.SIGTYPE = SqlDialect::longOf(row.at(1));
        item.SIGID = SqlDialect::longOf(row.at(2));
        item.SIGNAME = SqlDialect::textOf(row.at(3)).trimmed();
        item.STOREMODE = SqlDialect::longOf(row.at(4));
        item.STOREPERIOD = SqlDialect::longOf(row.at(5));
        item.SITENAME = SqlDialect::textOf(row.at(6)).trimmed();
        item.BAYNAME = SqlDialect::textOf(row.at(7)).trimmed();
        item.EQUIPNAME = SqlDialect::textOf(row.at(8)).trimmed();
        out->append(item);
    }
    return true;
}

QString registrationLabel(const HTDAYSTORE &registration) {
    const QString mode =
        registration.STOREMODE == 2 ? HistoryText::tr("秒级") : HistoryText::tr("分钟");
    return HistoryText::tr("%1（%2）").arg(registration.SIGNAME, mode);
}

}  // namespace history
}  // namespace arp
