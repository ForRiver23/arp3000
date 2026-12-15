#include "arp/report/repository.h"

#include "arp/db/transaction.h"
#include "arp/report/constants.h"
#include "arp/report/document.h"

#include "db_values.h"
#include "workbook_codec.h"

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QSet>

#include <algorithm>
#include <cmath>

namespace arp {
namespace report {

namespace {

/* REPORTNAME 在 REPORTINFOU 是 VARCHAR2(480)，按字节计（UTF-8）。 */
const int kReportNameBytes = 480;
/* CELLINFOU.COMMENT1 是 NVARCHAR2(50)，SIGNALNAME、BAYNAME、EQUIPNAME 是 NVARCHAR2(80)，按字符计。 */
const int kCommentChars = 50;
const int kNameChars = 80;

QStringList metaColumns()
{
    return QStringList() << QStringLiteral("REPORTID") << QStringLiteral("REPORTNAME")
                         << QStringLiteral("REPORTTYPE") << QStringLiteral("BASEDATE")
                         << QStringLiteral("OFFSETTIME") << QStringLiteral("SITEID")
                         << QStringLiteral("ROWDATA") << QStringLiteral("COLDATA")
                         << QStringLiteral("ROWCAPTION") << QStringLiteral("COLCAPTION")
                         << QStringLiteral("ROWQUERY") << QStringLiteral("COLQUERY")
                         << QStringLiteral("ISQUERYSHOW") << QStringLiteral("ISAUTOPRINT")
                         << QStringLiteral("PRINTTIME") << QStringLiteral("PRINTCOPIES")
                         << QStringLiteral("REFRESHSEQCOL");
}

/* 本模块写的 REPORTINFOU 列；其余列原样保存在 keptMetaColumns 里。 */
QSet<QString> managedMetaColumns()
{
    return QSet<QString>() << QStringLiteral("REPORTID") << QStringLiteral("REPORTNAME")
                           << QStringLiteral("REPORTTYPE") << QStringLiteral("ROWDATA")
                           << QStringLiteral("COLDATA") << QStringLiteral("ROWQUERY")
                           << QStringLiteral("COLQUERY");
}

/* CELLINFOU 的全部列，CELLID 在第 0 位、REPORTID 在第 1 位（syncRows 依赖这个顺序）。 */
QStringList cellColumns(bool legacy)
{
    QStringList columns;
    columns << QStringLiteral("CELLID") << QStringLiteral("REPORTID") << QStringLiteral("COL")
            << QStringLiteral("ROW1") << QStringLiteral("LINKID") << QStringLiteral("CELLTYPE")
            << QStringLiteral("OFFSETTIME") << QStringLiteral("CELLVALUE")
            << QStringLiteral("VALUETYPE") << QStringLiteral("BAYID") << QStringLiteral("EQUIPID")
            << QStringLiteral("SIGNALID") << QStringLiteral("SIGTYPE") << QStringLiteral("BAYNAME")
            << QStringLiteral("EQUIPNAME") << QStringLiteral("SIGNALNAME")
            << QStringLiteral("COMMENT1") << QStringLiteral("UP") << QStringLiteral("LOW")
            << QStringLiteral("ADDID");
    if (!legacy) {
        /* 旧表 CELLINFO 没有 XIAOSHUWEI。 */
        columns << QStringLiteral("XIAOSHUWEI");
    }
    return columns;
}

/* 本模块不解释、原样写回的 CELLINFOU 列（UP/LOW 已由 Cell 显式读写）。 */
QStringList keptCellColumns()
{
    return QStringList() << QStringLiteral("CELLVALUE") << QStringLiteral("BAYID")
                         << QStringLiteral("EQUIPID") << QStringLiteral("ADDID");
}

QStringList timeColumns()
{
    return QStringList() << QStringLiteral("TIMECELLID") << QStringLiteral("REPORTID")
                         << QStringLiteral("CELLROW") << QStringLiteral("CELLCOL")
                         << QStringLiteral("OFFSETTIME");
}

QString metaTable(bool legacy)
{
    return legacy ? QStringLiteral("REPORTINFO") : QStringLiteral("REPORTINFOU");
}

QString cellTable(bool legacy)
{
    return legacy ? QStringLiteral("CELLINFO") : QStringLiteral("CELLINFOU");
}

QString timeTable(bool legacy)
{
    return legacy ? QStringLiteral("RPTTIMECELL") : QStringLiteral("RPTTIMECELLU");
}

QString fileTable(bool legacy)
{
    return legacy ? QStringLiteral("REPORTFILEINFO") : QStringLiteral("REPORTFILEINFOU");
}

QString ruleTable(bool legacy)
{
    return legacy ? QStringLiteral("RULEINFO") : QStringLiteral("RULEINFOU");
}

QList<DbParam> idParam(qint64 id)
{
    return QList<DbParam>() << DbParam::integerParam(id);
}

DbParam numericLimitParam(bool hasValue, double value)
{
    if (!hasValue) {
        return DbParam::nullParam();
    }
    /* 整数按整数绑定，避免 SQLite 存成带小数点的文本导致按整型读取失配。 */
    if (std::isfinite(value) && std::floor(value) == value && std::fabs(value) < 1e15) {
        return DbParam::integerParam(static_cast<qint64>(value));
    }
    return DbParam::realParam(value);
}

bool selectByReport(arp::db::Database *db, const QString &table, const QStringList &columns,
                    const QString &orderColumn, qint64 reportId, QList<DbRow> *rows, QString *error)
{
    const QString sql = QStringLiteral("SELECT %1 FROM %2 WHERE %3 = ? ORDER BY %4")
                            .arg(dbNameList(columns), dbName(table), dbName(QStringLiteral("REPORTID")),
                                 dbName(orderColumn));
    return db->queryRows(sql, idParam(reportId), rows, error);
}

bool syncRows(arp::db::Database *db, const QString &table, const QStringList &columns,
              qint64 reportId, const QList<QList<DbParam> > &rows, QString *error)
{
    const QString idColumn = columns.at(0);
    const QString reportColumn = columns.at(1);
    QList<DbRow> existingRows;
    if (!db->queryRows(QStringLiteral("SELECT %1 FROM %2 WHERE %3 = ?")
                           .arg(dbName(idColumn), dbName(table), dbName(reportColumn)),
                       idParam(reportId), &existingRows, error)) {
        return false;
    }
    QHash<qint64, int> existing;
    for (int i = 0; i < existingRows.size(); ++i) {
        existing[dbInteger(existingRows.at(i).at(0))] += 1;
    }
    const QString deleteSql = QStringLiteral("DELETE FROM %1 WHERE %2 = ? AND %3 = ?")
                                  .arg(dbName(table), dbName(reportColumn), dbName(idColumn));
    QStringList assignments;
    for (int i = 2; i < columns.size(); ++i) {
        assignments.append(dbName(columns.at(i)) + QStringLiteral(" = ?"));
    }
    const QString updateSql = QStringLiteral("UPDATE %1 SET %2 WHERE %3 = ? AND %4 = ?")
                                  .arg(dbName(table), assignments.join(QStringLiteral(", ")),
                                       dbName(reportColumn), dbName(idColumn));
    const QString insertSql = QStringLiteral("INSERT INTO %1 (%2) VALUES (%3)")
                                  .arg(dbName(table), dbNameList(columns), dbPlaceholders(columns.size()));
    QSet<qint64> kept;
    for (int i = 0; i < rows.size(); ++i) {
        const QList<DbParam> &row = rows.at(i);
        const qint64 id = row.at(0).integer;
        kept.insert(id);
        const int count = existing.value(id);
        if (count == 1) {
            QList<DbParam> params = row.mid(2);
            params << DbParam::integerParam(reportId) << DbParam::integerParam(id);
            if (!db->execParams(updateSql, params, error)) {
                return false;
            }
            continue;
        }
        if (count > 1) {
            QList<DbParam> params;
            params << DbParam::integerParam(reportId) << DbParam::integerParam(id);
            if (!db->execParams(deleteSql, params, error)) {
                return false;
            }
        }
        if (!db->execParams(insertSql, row, error)) {
            return false;
        }
    }
    for (QHash<qint64, int>::const_iterator it = existing.constBegin(); it != existing.constEnd(); ++it) {
        if (kept.contains(it.key())) {
            continue;
        }
        QList<DbParam> params;
        params << DbParam::integerParam(reportId) << DbParam::integerParam(it.key());
        if (!db->execParams(deleteSql, params, error)) {
            return false;
        }
    }
    return true;
}

/* 写进 CELLINFOU 的单元格：非空、不是时间单元格（时间单元格写 RPTTIMECELLU）。 */
bool storedInCellTable(const Cell &cell)
{
    return !cell.isBlank() && cell.cellType != kCellTypeTimeLabel;
}

/* 写入 CELLINFOU.COMMENT1 的文字（超出 50 字时截断存摘要，完整内容存在 REPORTFILEINFOU）。 */
QString cellCommentForColumn(const Cell &cell)
{
    const QString full = cell.cellType == kCellTypeFormula ? cell.formula : cell.text;
    return full.size() > kCommentChars ? full.left(kCommentChars) : full;
}

void applyCellRow(const QStringList &columns, const DbRow &row, bool legacy, bool hasWorkbook,
                  Cell *cell)
{
    QHash<QString, DbValue> values;
    for (int i = 0; i < columns.size() && i < row.size(); ++i) {
        values.insert(columns.at(i), row.at(i));
    }
    CELLINFOU source;
    source.CELLID = dbInteger(values.value(QStringLiteral("CELLID")));
    source.LINKID = dbInteger(values.value(QStringLiteral("LINKID")));
    source.CELLTYPE = dbInteger(values.value(QStringLiteral("CELLTYPE")));
    source.OFFSETTIME = dbInteger(values.value(QStringLiteral("OFFSETTIME")));
    source.VALUETYPE = dbInteger(values.value(QStringLiteral("VALUETYPE")));
    source.SIGNALID = dbInteger(values.value(QStringLiteral("SIGNALID")));
    source.SIGTYPE = dbInteger(values.value(QStringLiteral("SIGTYPE")));
    source.BAYNAME = values.value(QStringLiteral("BAYNAME")).text();
    source.EQUIPNAME = values.value(QStringLiteral("EQUIPNAME")).text();
    source.SIGNALNAME = values.value(QStringLiteral("SIGNALNAME")).text();
    source.COMMENT1 = values.value(QStringLiteral("COMMENT1")).text();
    const DbValue decimals = values.value(QStringLiteral("XIAOSHUWEI"));
    source.XIAOSHUWEI = legacy || decimals.isNull() ? 1 : dbInteger(decimals);

    const int rawCellType = static_cast<int>(source.CELLTYPE);
    const bool statCell = isStatCellType(rawCellType);
    cell->cellId = legacy ? 0 : source.CELLID;
    cell->linkId = source.LINKID;
    cell->offsetTime = source.OFFSETTIME;
    cell->signalId = source.SIGNALID;
    cell->sigType = static_cast<int>(source.SIGTYPE);
    cell->bayName = source.BAYNAME;
    cell->equipName = source.EQUIPNAME;
    cell->signalName = source.SIGNALNAME;
    cell->decimalPlaces = static_cast<int>(source.XIAOSHUWEI);

    const DbValue upVal = values.value(QStringLiteral("UP"));
    const DbValue lowVal = values.value(QStringLiteral("LOW"));
    bool upOk = false;
    bool lowOk = false;
    const double upNum = dbReal(upVal, &upOk);
    const double lowNum = dbReal(lowVal, &lowOk);
    cell->hasUpLimit = !upVal.isNull() && upOk;
    cell->upLimit = cell->hasUpLimit ? upNum : 100.0;
    cell->hasLowLimit = !lowVal.isNull() && lowOk;
    cell->lowLimit = cell->hasLowLimit ? lowNum : 0.0;

    if (statCell) {
        cell->cellType = kCellTypeSignal;
        cell->statType = rawCellType;
        cell->valueType = source.VALUETYPE != 0 ? static_cast<int>(source.VALUETYPE)
                                                : legacyValueTypeFromStat(rawCellType);
        cell->text.clear();
        cell->formula.clear();
    } else {
        cell->cellType = rawCellType;
        cell->statType = 0;
        cell->valueType = static_cast<int>(source.VALUETYPE);
        if (cell->cellType == kCellTypeFormula) {
            /* 若工作簿已还原出更长的完整公式，不被 COMMENT1 的 50 字符摘要覆盖。 */
            const bool keepFull = hasWorkbook && cell->formula.size() > source.COMMENT1.size()
                                  && cell->formula.startsWith(source.COMMENT1);
            if (!keepFull) {
                cell->formula = source.COMMENT1;
            }
            cell->text.clear();
        } else {
            const bool keepFull = hasWorkbook && cell->text.size() > source.COMMENT1.size()
                                  && cell->text.startsWith(source.COMMENT1);
            if (!keepFull) {
                cell->text = source.COMMENT1;
            }
            cell->formula.clear();
        }
        if (cell->cellType == kCellTypeTimeLabel) {
            cell->cellId = 0;
        }
    }
    cell->keptColumns.clear();
    const QStringList kept = keptCellColumns();
    for (int i = 0; i < kept.size(); ++i) {
        cell->keptColumns.insert(kept.at(i), dbVariant(values.value(kept.at(i))));
    }
}

QList<DbParam> cellParams(const Cell &cell, qint64 reportId)
{
    const bool isStat = cell.cellType == kCellTypeSignal && isStatCellType(cell.statType);
    const int dbCellType = isStat ? cell.statType : cell.cellType;
    const int dbValueType = isStat ? legacyValueTypeFromStat(cell.statType) : cell.valueType;
    QList<DbParam> params;
    params << DbParam::integerParam(cell.cellId) << DbParam::integerParam(reportId)
           << DbParam::integerParam(cell.col) << DbParam::integerParam(cell.row)
           << DbParam::integerParam(cell.linkId) << DbParam::integerParam(dbCellType)
           << DbParam::integerParam(cell.offsetTime)
           << dbParam(cell.keptColumns.value(QStringLiteral("CELLVALUE")))
           << DbParam::integerParam(dbValueType)
           << dbParam(cell.keptColumns.value(QStringLiteral("BAYID")))
           << dbParam(cell.keptColumns.value(QStringLiteral("EQUIPID")))
           << DbParam::integerParam(cell.signalId) << DbParam::integerParam(cell.sigType)
           << DbParam::text(cell.bayName) << DbParam::text(cell.equipName)
           << DbParam::text(cell.signalName) << DbParam::text(cellCommentForColumn(cell))
           << numericLimitParam(cell.hasUpLimit, cell.upLimit)
           << numericLimitParam(cell.hasLowLimit, cell.lowLimit)
           << dbParam(cell.keptColumns.value(QStringLiteral("ADDID")))
           << DbParam::integerParam(cell.decimalPlaces);
    return params;
}

int maxIndex(const QList<DbRow> &rows, int column, int limit)
{
    int result = -1;
    for (int i = 0; i < rows.size(); ++i) {
        const qint64 value = dbInteger(rows.at(i).at(column));
        if (value >= 0 && value < limit) {
            result = qMax(result, static_cast<int>(value));
        }
    }
    return result;
}

} // namespace

Repository::Repository(arp::db::Database *db)
    : m_db(db)
{
}

bool Repository::listReports(QList<ReportSummary> *out, QString *error) const
{
    out->clear();
    if (!dbReady(m_db, error)) {
        return false;
    }
    QSet<qint64> seen;
    for (int pass = 0; pass < 2; ++pass) {
        const bool legacy = pass == 1;
        QList<DbRow> rows;
        const QString sql =
            QStringLiteral("SELECT %1 FROM %2 ORDER BY %3")
                .arg(dbNameList(QStringList()
                                << QStringLiteral("REPORTID") << QStringLiteral("REPORTNAME")
                                << QStringLiteral("REPORTTYPE") << QStringLiteral("SITEID")),
                     dbName(metaTable(legacy)), dbName(QStringLiteral("REPORTID")));
        if (!m_db->queryRows(sql, QList<DbParam>(), &rows, error)) {
            return false;
        }
        for (int i = 0; i < rows.size(); ++i) {
            ReportSummary summary;
            summary.REPORTID = dbInteger(rows.at(i).at(0));
            if (seen.contains(summary.REPORTID)) {
                continue;
            }
            seen.insert(summary.REPORTID);
            summary.REPORTNAME = rows.at(i).at(1).text();
            summary.REPORTTYPE = normalizeReportType(static_cast<int>(dbInteger(rows.at(i).at(2))));
            summary.SITEID = dbInteger(rows.at(i).at(3));
            summary.legacy = legacy;
            out->append(summary);
        }
    }
    std::sort(out->begin(), out->end(), [](const ReportSummary &a, const ReportSummary &b) {
        return a.REPORTID < b.REPORTID;
    });
    return true;
}

bool Repository::listSites(QList<ReportSite> *out, QString *error) const
{
    out->clear();
    if (!dbReady(m_db, error)) {
        return false;
    }
    QList<DbRow> rows;
    const QString sql =
        QStringLiteral("SELECT %1 FROM %2 ORDER BY %3")
            .arg(
                dbNameList(QStringList() << QStringLiteral("SITEID") << QStringLiteral("SITENAME")),
                dbName(QStringLiteral("CFGSITE")), dbName(QStringLiteral("SITEID")));
    if (!m_db->queryRows(sql, QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        ReportSite site;
        site.SITEID = dbInteger(rows.at(i).at(0));
        site.SITENAME = rows.at(i).at(1).text().trimmed();
        out->append(site);
    }
    return true;
}

QList<ReportSiteGroup> groupReportsBySite(const QList<ReportSite> &sites,
                                          const QList<ReportSummary> &reports)
{
    QList<ReportSiteGroup> groups;
    for (int i = 0; i < sites.size(); ++i) {
        ReportSiteGroup group;
        group.SITEID = sites.at(i).SITEID;
        group.SITENAME = sites.at(i).SITENAME.isEmpty()
                             ? QObject::tr("厂站 %1").arg(sites.at(i).SITEID)
                             : sites.at(i).SITENAME;
        groups.append(group);
    }
    ReportSiteGroup orphans;
    orphans.SITENAME = sites.isEmpty() ? QObject::tr("报表") : QObject::tr("未指定厂站");
    for (int r = 0; r < reports.size(); ++r) {
        bool placed = false;
        for (int g = 0; g < groups.size() && !placed; ++g) {
            if (groups.at(g).SITEID == reports.at(r).SITEID) {
                groups[g].reports.append(reports.at(r));
                placed = true;
            }
        }
        if (!placed) {
            orphans.reports.append(reports.at(r));
        }
    }
    if (sites.isEmpty() || !orphans.reports.isEmpty()) {
        groups.append(orphans);
    }
    return groups;
}

bool Repository::loadWorkbook(qint64 reportId, bool legacy, Document *document,
                                    QString *error) const
{
    QList<DbRow> rows;
    const QString sql = QStringLiteral("SELECT %1 FROM %2 WHERE %3 = ?")
                            .arg(dbName(QStringLiteral("CONTENT")), dbName(fileTable(legacy)),
                                 dbName(QStringLiteral("ID")));
    if (!m_db->queryRows(sql, idParam(reportId), &rows, error)) {
        return false;
    }
    if (rows.isEmpty() && !legacy) {
        const QString fallback = QStringLiteral("SELECT %1 FROM %2 WHERE %3 = ?")
                                     .arg(dbName(QStringLiteral("CONTENT")), dbName(fileTable(true)),
                                          dbName(QStringLiteral("ID")));
        if (!m_db->queryRows(fallback, idParam(reportId), &rows, error)) {
            return false;
        }
    }
    if (rows.isEmpty() || rows.first().isEmpty() || rows.first().at(0).isNull()) {
        return false;
    }
    const DbValue &blob = rows.first().at(0);
    const QByteArray bytes = blob.isBytes() ? blob.bytes() : blob.text().toUtf8();
    return decodeReportWorkbook(bytes, document);
}

bool Repository::loadReport(qint64 reportId, Document *document, QString *error,
                                  QStringList *warnings) const
{
    if (!dbReady(m_db, error)) {
        return false;
    }
    const QStringList meta = metaColumns();
    QList<DbRow> metaRows;
    bool legacy = false;
    if (!selectByReport(m_db, metaTable(false), meta, QStringLiteral("REPORTID"), reportId, &metaRows,
                        error)) {
        return false;
    }
    if (metaRows.isEmpty()) {
        legacy = true;
        if (!selectByReport(m_db, metaTable(true), meta, QStringLiteral("REPORTID"), reportId,
                            &metaRows, error)) {
            return false;
        }
    }
    if (metaRows.isEmpty()) {
        *error = QObject::tr("报表 %1 不存在。").arg(reportId);
        return false;
    }
    const QStringList cells = cellColumns(legacy);
    QList<DbRow> cellRows;
    QList<DbRow> timeRows;
    if (!selectByReport(m_db, cellTable(legacy), cells, QStringLiteral("CELLID"), reportId, &cellRows,
                        error)
        || !selectByReport(m_db, timeTable(legacy), timeColumns(), QStringLiteral("TIMECELLID"),
                           reportId, &timeRows, error)) {
        return false;
    }

    QStringList notes;
    if (metaRows.size() > 1) {
        notes.append(QObject::tr("报表 %1 有 %2 行，用第一行。").arg(reportId).arg(metaRows.size()));
    }
    document->clear();
    const DbRow &metaRow = metaRows.first();
    const QSet<QString> managed = managedMetaColumns();
    for (int i = 0; i < meta.size(); ++i) {
        if (!managed.contains(meta.at(i))) {
            document->keptMetaColumns().insert(meta.at(i), dbVariant(metaRow.at(i)));
        }
    }
    REPORTINFOU &info = document->meta();
    info.REPORTID = reportId;
    info.REPORTNAME = metaRow.at(1).text();
    info.REPORTTYPE = normalizeReportType(static_cast<int>(dbInteger(metaRow.at(2))));
    /* ROWDATA、COLDATA 是数据区左上格，ROWQUERY、COLQUERY 是查询时段格（同原报表工具，
     * Document::syncLayoutColumns）；网格大小按单元格和查询时段格定，工作簿里记的更大时
     * 按工作簿。 */
    info.ROWDATA = qBound<qint64>(0, dbInteger(metaRow.at(6)), Document::kMaxRows - 1);
    info.COLDATA = qBound<qint64>(0, dbInteger(metaRow.at(7)), Document::kMaxCols - 1);
    info.ROWQUERY = qBound<qint64>(0, dbInteger(metaRow.at(10)), Document::kMaxRows - 1);
    info.COLQUERY = qBound<qint64>(0, dbInteger(metaRow.at(11)), Document::kMaxCols - 1);
    const int rows =
        qMax(qMax(maxIndex(cellRows, 3, Document::kMaxRows),
                  maxIndex(timeRows, 2, Document::kMaxRows)),
             static_cast<int>(info.ROWQUERY))
        + 1;
    const int cols =
        qMax(qMax(maxIndex(cellRows, 2, Document::kMaxCols),
                  maxIndex(timeRows, 3, Document::kMaxCols)),
             static_cast<int>(info.COLQUERY))
        + 1;
    document->resize(rows, cols);

    /* 先还原 REPORTFILEINFOU JSON 工作簿（合并格、样式、列宽行高、>50 字符公式与文本），再叠加单元格绑定。 */
    QString wbError;
    const bool hasWorkbook = loadWorkbook(reportId, legacy, document, &wbError);
    if (!hasWorkbook && info.ROWQUERY > 0) {
        // 原报表工具建的报表：查询时段格只在 ROWQUERY、COLQUERY 里，尊重 ISQUERYSHOW=0 的显式关闭设置。
        const DbValue isQueryShowVal = metaRow.at(12);
        const bool showQuery = isQueryShowVal.isNull() || dbInteger(isQueryShowVal) != 0;
        document->setQueryRangeCell(static_cast<int>(info.ROWQUERY),
                                    static_cast<int>(info.COLQUERY));
        document->setShowQueryRange(showQuery);
    }

    QSet<QString> placed;
    for (int i = 0; i < cellRows.size(); ++i) {
        const int row = static_cast<int>(dbInteger(cellRows.at(i).at(3)));
        const int col = static_cast<int>(dbInteger(cellRows.at(i).at(2)));
        if (!document->contains(row, col)) {
            notes.append(QObject::tr("跳过位置不对的单元格（第 %1 行第 %2 列）。").arg(row + 1).arg(col + 1));
            continue;
        }
        Cell &cell = document->cellAt(row, col);
        if (placed.contains(cell.cellKey())) {
            notes.append(QObject::tr("单元格 %1 有多行，用编号最大的一行。").arg(cell.cellKey()));
        }
        placed.insert(cell.cellKey());
        applyCellRow(cells, cellRows.at(i), legacy, hasWorkbook, &cell);
    }
    for (int i = 0; i < timeRows.size(); ++i) {
        const int row = static_cast<int>(dbInteger(timeRows.at(i).at(2)));
        const int col = static_cast<int>(dbInteger(timeRows.at(i).at(3)));
        if (!document->contains(row, col)) {
            notes.append(QObject::tr("跳过位置不对的时间单元格（第 %1 行第 %2 列）。").arg(row + 1).arg(col + 1));
            continue;
        }
        Cell &cell = document->cellAt(row, col);
        if (storedInCellTable(cell)) {
            notes.append(QObject::tr("单元格 %1 同时是普通单元格和时间单元格，按时间单元格。")
                             .arg(cell.cellKey()));
        }
        const int keepRow = cell.row;
        const int keepCol = cell.col;
        const bool keepBold = cell.bold;
        const bool keepItalic = cell.italic;
        const bool keepUnderline = cell.underline;
        const int keepHAlign = cell.hAlign;
        const int keepVAlign = cell.vAlign;
        const int keepFontSize = cell.fontSize;
        cell = Cell();
        cell.row = keepRow;
        cell.col = keepCol;
        cell.bold = keepBold;
        cell.italic = keepItalic;
        cell.underline = keepUnderline;
        cell.hAlign = keepHAlign;
        cell.vAlign = keepVAlign;
        cell.fontSize = keepFontSize;
        cell.cellType = kCellTypeTimeLabel;
        cell.offsetTime = dbInteger(timeRows.at(i).at(4));
        cell.timeCellId = legacy ? 0 : dbInteger(timeRows.at(i).at(0));
    }
    if (legacy) {
        notes.append(QObject::tr("这是旧版格式的报表，保存后转为新格式。"));
    }
    if (warnings != nullptr) {
        *warnings = notes;
    }
    return true;
}

QStringList Repository::validate(const Document &document)
{
    QStringList problems;
    const QString name = document.meta().REPORTNAME.trimmed();
    if (name.isEmpty()) {
        problems.append(QObject::tr("报表名称不能为空。"));
    } else if (document.meta().REPORTNAME.toUtf8().size() > kReportNameBytes) {
        problems.append(QObject::tr("报表名称太长：最多 %1 个汉字。").arg(kReportNameBytes / 3));
    }
    for (int row = 0; row < document.rowCount(); ++row) {
        for (int col = 0; col < document.colCount(); ++col) {
            const Cell &cell = document.cellAt(row, col);
            if (!storedInCellTable(cell)) {
                continue;
            }
            if (cell.signalName.size() > kNameChars || cell.bayName.size() > kNameChars
                || cell.equipName.size() > kNameChars) {
                problems.append(QObject::tr("单元格 %1 的信号、间隔或设备名称超过 %2 个字符。")
                                    .arg(cell.cellKey())
                                    .arg(kNameChars));
            }
        }
    }
    return problems;
}

bool Repository::writeMeta(Document *document, QString *error) const
{
    document->syncLayoutColumns();
    const REPORTINFOU &info = document->meta();
    QList<DbRow> counted;
    if (!m_db->queryRows(QStringLiteral("SELECT COUNT(*) FROM %1 WHERE %2 = ?")
                             .arg(dbName(metaTable(false)), dbName(QStringLiteral("REPORTID"))),
                         idParam(info.REPORTID), &counted, error)) {
        return false;
    }
    const bool exists = !counted.isEmpty() && dbInteger(counted.at(0).at(0)) > 0;
    const QStringList columns = metaColumns();
    QList<DbParam> values;
    for (int i = 0; i < columns.size(); ++i) {
        const QString &column = columns.at(i);
        if (column == QLatin1String("REPORTID")) {
            values << DbParam::integerParam(info.REPORTID);
        } else if (column == QLatin1String("REPORTNAME")) {
            values << DbParam::text(info.REPORTNAME);
        } else if (column == QLatin1String("REPORTTYPE")) {
            values << DbParam::integerParam(normalizeReportType(static_cast<int>(info.REPORTTYPE)));
        } else if (column == QLatin1String("ROWDATA")) {
            values << DbParam::integerParam(info.ROWDATA);
        } else if (column == QLatin1String("COLDATA")) {
            values << DbParam::integerParam(info.COLDATA);
        } else if (column == QLatin1String("ROWQUERY")) {
            values << DbParam::integerParam(info.ROWQUERY);
        } else if (column == QLatin1String("COLQUERY")) {
            values << DbParam::integerParam(info.COLQUERY);
        } else {
            values << dbParam(document->keptMetaColumns().value(column));
        }
    }
    if (!exists) {
        return m_db->execParams(QStringLiteral("INSERT INTO %1 (%2) VALUES (%3)")
                                    .arg(dbName(metaTable(false)), dbNameList(columns),
                                         dbPlaceholders(columns.size())),
                                values, error);
    }
    QStringList assignments;
    for (int i = 1; i < columns.size(); ++i) {
        assignments.append(dbName(columns.at(i)) + QStringLiteral(" = ?"));
    }
    QList<DbParam> params = values.mid(1);
    params << DbParam::integerParam(info.REPORTID);
    return m_db->execParams(QStringLiteral("UPDATE %1 SET %2 WHERE %3 = ?")
                                .arg(dbName(metaTable(false)), assignments.join(QStringLiteral(", ")),
                                     dbName(QStringLiteral("REPORTID"))),
                            params, error);
}

bool Repository::writeCells(Document *document, QString *error) const
{
    qint64 nextId = 0;
    QSet<qint64> used;
    QList<QList<DbParam> > rows;
    for (int row = 0; row < document->rowCount(); ++row) {
        for (int col = 0; col < document->colCount(); ++col) {
            Cell &cell = document->cellAt(row, col);
            if (!storedInCellTable(cell)) {
                cell.cellId = 0;
                continue;
            }
            if (cell.cellId <= 0 || used.contains(cell.cellId)) {
                if (nextId == 0
                    && !dbNextId(m_db, QStringList() << cellTable(false), QStringLiteral("CELLID"),
                                 &nextId, error)) {
                    return false;
                }
                cell.cellId = nextId++;
            }
            used.insert(cell.cellId);
            rows.append(cellParams(cell, document->meta().REPORTID));
        }
    }
    return syncRows(m_db, cellTable(false), cellColumns(false), document->meta().REPORTID, rows, error);
}

bool Repository::writeTimeCells(Document *document, QString *error) const
{
    qint64 nextId = 0;
    QSet<qint64> used;
    QList<QList<DbParam> > rows;
    for (int row = 0; row < document->rowCount(); ++row) {
        for (int col = 0; col < document->colCount(); ++col) {
            Cell &cell = document->cellAt(row, col);
            if (cell.cellType != kCellTypeTimeLabel) {
                cell.timeCellId = 0;
                continue;
            }
            if (cell.timeCellId <= 0 || used.contains(cell.timeCellId)) {
                if (nextId == 0
                    && !dbNextId(m_db, QStringList() << timeTable(false), QStringLiteral("TIMECELLID"),
                                 &nextId, error)) {
                    return false;
                }
                cell.timeCellId = nextId++;
            }
            used.insert(cell.timeCellId);
            QList<DbParam> params;
            params << DbParam::integerParam(cell.timeCellId)
                   << DbParam::integerParam(document->meta().REPORTID)
                   << DbParam::integerParam(cell.row) << DbParam::integerParam(cell.col)
                   << DbParam::integerParam(cell.offsetTime);
            rows.append(params);
        }
    }
    return syncRows(m_db, timeTable(false), timeColumns(), document->meta().REPORTID, rows, error);
}

bool Repository::writeWorkbook(const Document &document, QString *error) const
{
    const qint64 reportId = document.meta().REPORTID;
    const QByteArray payload = encodeReportWorkbook(document);
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const QString table = dbName(fileTable(false));
    const QString dateSlot = dbDateSlot(m_db);

    QList<DbRow> counted;
    if (!m_db->queryRows(QStringLiteral("SELECT COUNT(*) FROM %1 WHERE %2 = ?")
                             .arg(table, dbName(QStringLiteral("ID"))),
                         idParam(reportId), &counted, error)) {
        return false;
    }
    const qint64 count = counted.isEmpty() ? 0 : dbInteger(counted.at(0).at(0));
    if (count == 1) {
        const QString sql = QStringLiteral("UPDATE %1 SET %2 = ?, %3 = ?, %4 = ?, %5 = %6 WHERE %7 = ?")
                                .arg(table, dbName(QStringLiteral("FILENAME")),
                                     dbName(QStringLiteral("VERSION")), dbName(QStringLiteral("CONTENT")),
                                     dbName(QStringLiteral("LASTSAVETIME")), dateSlot,
                                     dbName(QStringLiteral("ID")));
        QList<DbParam> params;
        params << DbParam::text(document.meta().REPORTNAME) << DbParam::integerParam(1)
               << DbParam::bytes(payload) << dbDateParam(nowMs) << DbParam::integerParam(reportId);
        return m_db->execParams(sql, params, error);
    }
    if (count > 1) {
        if (!m_db->execParams(QStringLiteral("DELETE FROM %1 WHERE %2 = ?")
                                  .arg(table, dbName(QStringLiteral("ID"))),
                              idParam(reportId), error)) {
            return false;
        }
    }
    const QStringList cols = QStringList() << QStringLiteral("ID") << QStringLiteral("FILENAME")
                                           << QStringLiteral("VERSION") << QStringLiteral("CONTENT")
                                           << QStringLiteral("LASTSAVETIME");
    const QString sql = QStringLiteral("INSERT INTO %1 (%2) VALUES (?, ?, ?, ?, %3)")
                            .arg(table, dbNameList(cols), dateSlot);
    QList<DbParam> params;
    params << DbParam::integerParam(reportId) << DbParam::text(document.meta().REPORTNAME)
           << DbParam::integerParam(1) << DbParam::bytes(payload) << dbDateParam(nowMs);
    return m_db->execParams(sql, params, error);
}

bool Repository::saveReport(Document *document, QString *error) const
{
    if (!dbReady(m_db, error)) {
        return false;
    }
    const QStringList problems = validate(*document);
    if (!problems.isEmpty()) {
        *error = problems.join(QLatin1Char('\n'));
        return false;
    }
    Document work = *document;
    work.meta().REPORTTYPE = normalizeReportType(static_cast<int>(work.meta().REPORTTYPE));
    const bool transactional = m_db->supportsTransactions();
    arp::db::Transaction transaction(m_db);
    if (transactional && !transaction.begin(error)) {
        return false;
    }
    if (work.meta().REPORTID <= 0) {
        qint64 nextId = 0;
        if (!dbNextId(m_db, QStringList() << metaTable(false) << metaTable(true),
                      QStringLiteral("REPORTID"), &nextId, error)) {
            return false;
        }
        work.meta().REPORTID = nextId;
    }
    if (!writeMeta(&work, error) || !writeCells(&work, error) || !writeTimeCells(&work, error)
        || !writeWorkbook(work, error)) {
        return false;
    }
    if (transactional && !transaction.commit(error)) {
        return false;
    }
    *document = work;
    return true;
}

bool Repository::saveReportAs(Document *document, const QString &newName,
                                    QString *error) const
{
    Document copy = *document;
    copy.meta().REPORTID = 0;
    copy.meta().REPORTNAME = newName;
    for (int row = 0; row < copy.rowCount(); ++row) {
        for (int col = 0; col < copy.colCount(); ++col) {
            copy.cellAt(row, col).cellId = 0;
            copy.cellAt(row, col).timeCellId = 0;
        }
    }
    if (!saveReport(&copy, error)) {
        return false;
    }
    *document = copy;
    return true;
}

bool Repository::saveQueryParams(qint64 reportId, const QDateTime &baseDateTime, int span,
                                       QString *error) const
{
    if (!dbReady(m_db, error) || reportId <= 0) {
        return false;
    }
    const QString sql = QStringLiteral("UPDATE %1 SET %2 = ?, %3 = ? WHERE %4 = ?")
                            .arg(dbName(metaTable(false)), dbName(QStringLiteral("BASEDATE")),
                                 dbName(QStringLiteral("OFFSETTIME")), dbName(QStringLiteral("REPORTID")));
    QList<DbParam> params;
    params << (baseDateTime.isValid() ? DbParam::integerParam(baseDateTime.toSecsSinceEpoch())
                                      : DbParam::nullParam())
           << (span > 0 ? DbParam::integerParam(span) : DbParam::nullParam())
           << DbParam::integerParam(reportId);
    return m_db->execParams(sql, params, error);
}

bool Repository::autoPrintReportIds(QList<qint64> *out, QString *error) const
{
    out->clear();
    if (!dbReady(m_db, error)) {
        return false;
    }
    QSet<qint64> uIds;
    QList<DbRow> uRows;
    if (!m_db->queryRows(QStringLiteral("SELECT %1, %3 FROM %2 ORDER BY %1")
                             .arg(dbName(QStringLiteral("REPORTID")), dbName(metaTable(false)),
                                  dbName(QStringLiteral("ISAUTOPRINT"))),
                         QList<DbParam>(), &uRows, error)) {
        return false;
    }
    for (int i = 0; i < uRows.size(); ++i) {
        const qint64 id = dbInteger(uRows.at(i).at(0));
        uIds.insert(id);
        if (dbInteger(uRows.at(i).at(1)) == 1) {
            out->append(id);
        }
    }
    QList<DbRow> legacyRows;
    if (!m_db->queryRows(QStringLiteral("SELECT %1 FROM %2 WHERE %3 = ? ORDER BY %1")
                             .arg(dbName(QStringLiteral("REPORTID")), dbName(metaTable(true)),
                                  dbName(QStringLiteral("ISAUTOPRINT"))),
                         idParam(1), &legacyRows, error)) {
        return false;
    }
    for (int i = 0; i < legacyRows.size(); ++i) {
        const qint64 id = dbInteger(legacyRows.at(i).at(0));
        if (!uIds.contains(id)) {
            out->append(id);
        }
    }
    std::sort(out->begin(), out->end());
    return true;
}

bool Repository::deleteReport(qint64 reportId, QString *error) const
{
    if (!dbReady(m_db, error)) {
        return false;
    }
    if (reportId <= 0) {
        if (error != nullptr) {
            *error = QObject::tr("报表编号无效。");
        }
        return false;
    }
    const bool ownTx = m_db->supportsTransactions() && !m_db->inTransaction();
    arp::db::Transaction tx(m_db);
    if (ownTx && !tx.begin(error)) {
        return false;
    }
    for (int pass = 0; pass < 2; ++pass) {
        const bool legacy = pass == 1;
        const QStringList byReportId = QStringList() << cellTable(legacy) << timeTable(legacy)
                                                     << ruleTable(legacy) << metaTable(legacy);
        for (int i = 0; i < byReportId.size(); ++i) {
            if (!m_db->execParams(QStringLiteral("DELETE FROM %1 WHERE %2 = ?")
                                      .arg(dbName(byReportId.at(i)), dbName(QStringLiteral("REPORTID"))),
                                  idParam(reportId), error)) {
                return false;
            }
        }
        // REPORTFILEINFO 旧表按流水 ID 存储且只读回退（ID 并非 REPORTID），仅删除新表 REPORTFILEINFOU。
        if (!legacy) {
            if (!m_db->execParams(QStringLiteral("DELETE FROM %1 WHERE %2 = ?")
                                      .arg(dbName(fileTable(false)), dbName(QStringLiteral("ID"))),
                                  idParam(reportId), error)) {
                return false;
            }
        }
    }
    if (ownTx && !tx.commit(error)) {
        return false;
    }
    return true;
}

} // namespace report
} // namespace arp
