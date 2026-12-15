#include "arp/report/archive.h"

#include "arp/db/transaction.h"
#include "arp/report/document.h"
#include "arp/report/exporter.h"
#include "arp/report/period.h"

#include "db_values.h"

#include <QObject>

namespace arp {
namespace report {

namespace {

QString titleOf(const Document &document, const Period &period)
{
    return QObject::tr("%1 %2").arg(document.meta().REPORTNAME, period.title());
}

int missingCells(const Document &document)
{
    int count = 0;
    for (int row = 0; row < document.rowCount(); ++row) {
        for (int col = 0; col < document.colCount(); ++col) {
            const Cell &cell = document.cellAt(row, col);
            if (cell.missing || cell.hasError) {
                ++count;
            }
        }
    }
    return count;
}

WEBREPORT rowToArchive(const DbRow &row, bool withFile)
{
    WEBREPORT item;
    item.ID = dbInteger(row.at(0));
    item.REPORTID = dbInteger(row.at(1));
    const qint64 oper = dbDateMs(row.at(2));
    const qint64 begin = dbDateMs(row.at(3));
    const qint64 end = dbDateMs(row.at(4));
    item.DATE_OPER = oper > 0 ? QDateTime::fromMSecsSinceEpoch(oper) : QDateTime();
    item.DATE_BEGIN = begin > 0 ? QDateTime::fromMSecsSinceEpoch(begin) : QDateTime();
    item.DATE_END = end > 0 ? QDateTime::fromMSecsSinceEpoch(end) : QDateTime();
    item.ERRCODE = dbInteger(row.at(5));
    item.WEBCREATED = dbInteger(row.at(6));
    if (withFile && row.size() > 7) {
        item.WEBFILE = row.at(7).bytes();
    }
    return item;
}

QStringList archiveColumns(bool withFile)
{
    QStringList columns = QStringList() << QStringLiteral("ID") << QStringLiteral("REPORTID")
                                        << QStringLiteral("DATE_OPER") << QStringLiteral("DATE_BEGIN")
                                        << QStringLiteral("DATE_END") << QStringLiteral("ERRCODE")
                                        << QStringLiteral("WEBCREATED");
    if (withFile) {
        columns << QStringLiteral("WEBFILE");
    }
    return columns;
}

QString archiveSelectList(arp::db::Database *db, bool withFile)
{
    const arp::db::SqlDialect dialect = db->dialect();
    QStringList exprs;
    exprs << dbName(QStringLiteral("ID"))
          << dbName(QStringLiteral("REPORTID"))
          << dialect.dateText(dbName(QStringLiteral("DATE_OPER")))
          << dialect.dateText(dbName(QStringLiteral("DATE_BEGIN")))
          << dialect.dateText(dbName(QStringLiteral("DATE_END")))
          << dbName(QStringLiteral("ERRCODE"))
          << dbName(QStringLiteral("WEBCREATED"));
    if (withFile) {
        exprs << dbName(QStringLiteral("WEBFILE"));
    }
    return exprs.join(QStringLiteral(", "));
}

} // namespace

Archive::Archive(arp::db::Database *db)
    : m_db(db)
{
}

bool Archive::archiveRun(const Document &document, const Period &period, qint64 *archiveId,
                               QString *error, const QDateTime &operTime)
{
    if (!dbReady(m_db, error)) {
        return false;
    }
    /* 编号的读取和插入放在一个事务里（支持事务的驱动）；旧驱动退回自动提交。 */
    const bool transactional = m_db->supportsTransactions();
    arp::db::Transaction transaction(m_db);
    if (transactional && !transaction.begin(error)) {
        return false;
    }
    qint64 nextId = 0;
    if (!dbNextId(m_db, QStringList() << QStringLiteral("WEBREPORT"), QStringLiteral("ID"), &nextId, error)) {
        return false;
    }
    const QString date = dbDateSlot(m_db);
    const QString sql = QStringLiteral("INSERT INTO %1 (%2) VALUES (?, ?, %3, %3, %3, ?, ?, ?)")
                            .arg(dbName(QStringLiteral("WEBREPORT")), dbNameList(archiveColumns(true)), date);
    QList<DbParam> params;
    params << DbParam::integerParam(nextId) << DbParam::integerParam(document.meta().REPORTID)
           << dbDateParam(operTime.isValid() ? operTime.toMSecsSinceEpoch() : QDateTime::currentMSecsSinceEpoch()) << dbDateParam(period.start().toMSecsSinceEpoch())
           << dbDateParam(period.end().toMSecsSinceEpoch()) << DbParam::integerParam(missingCells(document))
           << DbParam::integerParam(1)
           << DbParam::bytes(Exporter::toHtml(document, true, titleOf(document, period)).toUtf8());
    if (!m_db->execParams(sql, params, error)) {
        return false;
    }
    if (transactional && !transaction.commit(error)) {
        return false;
    }
    if (archiveId != nullptr) {
        *archiveId = nextId;
    }
    return true;
}

bool Archive::listArchives(qint64 reportId, QList<WEBREPORT> *out, QString *error)
{
    out->clear();
    if (!dbReady(m_db, error)) {
        return false;
    }
    QList<DbRow> rows;
    if (!m_db->queryRows(QStringLiteral("SELECT %1 FROM %2 WHERE %3 = ? ORDER BY %4 DESC, %5 DESC")
                             .arg(archiveSelectList(m_db, false), dbName(QStringLiteral("WEBREPORT")),
                                  dbName(QStringLiteral("REPORTID")), dbName(QStringLiteral("DATE_OPER")),
                                  dbName(QStringLiteral("ID"))),
                         QList<DbParam>() << DbParam::integerParam(reportId), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        out->append(rowToArchive(rows.at(i), false));
    }
    return true;
}

bool Archive::loadArchive(qint64 archiveId, WEBREPORT *out, QString *error)
{
    if (!dbReady(m_db, error)) {
        return false;
    }
    QList<DbRow> rows;
    if (!m_db->queryRows(QStringLiteral("SELECT %1 FROM %2 WHERE %3 = ?")
                             .arg(archiveSelectList(m_db, true), dbName(QStringLiteral("WEBREPORT")),
                                  dbName(QStringLiteral("ID"))),
                         QList<DbParam>() << DbParam::integerParam(archiveId), &rows, error)) {
        return false;
    }
    if (rows.isEmpty()) {
        if (error != nullptr) {
            *error = QObject::tr("存档 %1 不存在。").arg(archiveId);
        }
        return false;
    }
    *out = rowToArchive(rows.first(), true);
    return true;
}

} // namespace report
} // namespace arp
