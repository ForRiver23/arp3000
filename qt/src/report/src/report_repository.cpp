#include "arp/report/report_repository.h"

#include "arp/db/transaction.h"
#include "arp/report/report_constants.h"
#include "arp/report/report_document.h"

#include "db_values.h"

#include <QHash>
#include <QObject>
#include <QSet>

#include <algorithm>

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

/* 本模块不解释、原样写回的 CELLINFOU 列。 */
QStringList keptCellColumns()
{
    return QStringList() << QStringLiteral("CELLVALUE") << QStringLiteral("BAYID")
                         << QStringLiteral("EQUIPID") << QStringLiteral("UP") << QStringLiteral("LOW")
                         << QStringLiteral("ADDID");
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

QList<DbParam> idParam(qint64 id)
{
    return QList<DbParam>() << DbParam::integerParam(id);
}

bool selectByReport(arp::db::Database *db, const QString &table, const QStringList &columns,
                    const QString &orderColumn, qint64 reportId, QList<DbRow> *rows, QString *error)
{
    const QString sql = QStringLiteral("SELECT %1 FROM %2 WHERE %3 = ? ORDER BY %4")
                            .arg(dbNameList(columns), dbName(table), dbName(QStringLiteral("REPORTID")),
                                 dbName(orderColumn));
    return db->queryRows(sql, idParam(reportId), rows, error);
}

/*
 * 把一张子表里属于 reportId 的行同步成 rows：columns 第 0 列是行编号，第 1 列是 REPORTID，
 * rows 的每一项与 columns 对齐。已有的行 UPDATE，新行 INSERT，rows 里没有的行 DELETE。
 * 库里同一编号有多行（导出没有主键约束）时先删掉再插入一行。
 */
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
bool storedInCellTable(const ReportCell &cell)
{
    return !cell.isBlank() && cell.cellType != kCellTypeTimeLabel;
}

QString cellComment(const ReportCell &cell)
{
    return cell.cellType == kCellTypeFormula ? cell.formula : cell.text;
}

void applyCellRow(const QStringList &columns, const DbRow &row, bool legacy, ReportCell *cell)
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
    /* XIAOSHUWEI 的库默认值是 1；为空（或旧表没有这一列）时取 1，0 是整数显示。 */
    const DbValue decimals = values.value(QStringLiteral("XIAOSHUWEI"));
    source.XIAOSHUWEI = legacy || decimals.isNull() ? 1 : dbInteger(decimals);

    cell->cellId = legacy ? 0 : source.CELLID;
    cell->cellType = static_cast<int>(source.CELLTYPE);
    cell->linkId = source.LINKID;
    cell->offsetTime = source.OFFSETTIME;
    cell->valueType = static_cast<int>(source.VALUETYPE);
    cell->signalId = source.SIGNALID;
    cell->sigType = static_cast<int>(source.SIGTYPE);
    cell->bayName = source.BAYNAME;
    cell->equipName = source.EQUIPNAME;
    cell->signalName = source.SIGNALNAME;
    cell->decimalPlaces = static_cast<int>(source.XIAOSHUWEI);
    cell->text.clear();
    cell->formula.clear();
    if (cell->cellType == kCellTypeFormula) {
        cell->formula = source.COMMENT1;
    } else {
        cell->text = source.COMMENT1;
    }
    if (cell->cellType == kCellTypeTimeLabel) {
        /* 时间单元格以 RPTTIMECELLU 为准，CELLINFOU 里的这一行保存时去掉。 */
        cell->cellId = 0;
    }
    cell->keptColumns.clear();
    const QStringList kept = keptCellColumns();
    for (int i = 0; i < kept.size(); ++i) {
        cell->keptColumns.insert(kept.at(i), dbVariant(values.value(kept.at(i))));
    }
}

QList<DbParam> cellParams(const ReportCell &cell, qint64 reportId)
{
    QList<DbParam> params;
    params << DbParam::integerParam(cell.cellId) << DbParam::integerParam(reportId)
           << DbParam::integerParam(cell.col) << DbParam::integerParam(cell.row)
           << DbParam::integerParam(cell.linkId) << DbParam::integerParam(cell.cellType)
           << DbParam::integerParam(cell.offsetTime)
           << dbParam(cell.keptColumns.value(QStringLiteral("CELLVALUE")))
           << DbParam::integerParam(cell.valueType)
           << dbParam(cell.keptColumns.value(QStringLiteral("BAYID")))
           << dbParam(cell.keptColumns.value(QStringLiteral("EQUIPID")))
           << DbParam::integerParam(cell.signalId) << DbParam::integerParam(cell.sigType)
           << DbParam::text(cell.bayName) << DbParam::text(cell.equipName)
           << DbParam::text(cell.signalName) << DbParam::text(cellComment(cell))
           << dbParam(cell.keptColumns.value(QStringLiteral("UP")))
           << dbParam(cell.keptColumns.value(QStringLiteral("LOW")))
           << dbParam(cell.keptColumns.value(QStringLiteral("ADDID")))
           << DbParam::integerParam(cell.decimalPlaces);
    return params;
}

int maxIndex(const QList<DbRow> &rows, int column)
{
    int result = -1;
    for (int i = 0; i < rows.size(); ++i) {
        const qint64 value = dbInteger(rows.at(i).at(column));
        if (value >= 0 && value < ReportDocument::kMaxRows) {
            result = qMax(result, static_cast<int>(value));
        }
    }
    return result;
}

} // namespace

ReportRepository::ReportRepository(arp::db::Database *db)
    : m_db(db)
{
}

bool ReportRepository::listReports(QList<ReportSummary> *out, QString *error) const
{
    out->clear();
    if (!dbReady(m_db, error)) {
        return false;
    }
    QSet<qint64> seen;
    for (int pass = 0; pass < 2; ++pass) {
        const bool legacy = pass == 1;
        QList<DbRow> rows;
        const QString sql = QStringLiteral("SELECT %1 FROM %2 ORDER BY %3")
                                .arg(dbNameList(QStringList() << QStringLiteral("REPORTID")
                                                              << QStringLiteral("REPORTNAME")
                                                              << QStringLiteral("REPORTTYPE")),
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
            summary.REPORTTYPE = dbInteger(rows.at(i).at(2));
            summary.legacy = legacy;
            out->append(summary);
        }
    }
    std::sort(out->begin(), out->end(), [](const ReportSummary &a, const ReportSummary &b) {
        return a.REPORTID < b.REPORTID;
    });
    return true;
}

bool ReportRepository::loadReport(qint64 reportId, ReportDocument *document, QString *error,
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
        notes.append(
            QObject::tr("报表 %1 有 %2 行，用第一行。").arg(reportId).arg(metaRows.size()));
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
    info.REPORTTYPE = dbInteger(metaRow.at(2));
    info.ROWQUERY = dbInteger(metaRow.at(10));
    info.COLQUERY = dbInteger(metaRow.at(11));
    const int rows = qMax(static_cast<int>(qBound<qint64>(0, dbInteger(metaRow.at(6)),
                                                          ReportDocument::kMaxRows)),
                          qMax(maxIndex(cellRows, 3), maxIndex(timeRows, 2)) + 1);
    const int cols = qMax(static_cast<int>(qBound<qint64>(0, dbInteger(metaRow.at(7)),
                                                          ReportDocument::kMaxCols)),
                          qMax(maxIndex(cellRows, 2), maxIndex(timeRows, 3)) + 1);
    document->resize(rows, cols);

    QSet<QString> placed;
    for (int i = 0; i < cellRows.size(); ++i) {
        const int row = static_cast<int>(dbInteger(cellRows.at(i).at(3)));
        const int col = static_cast<int>(dbInteger(cellRows.at(i).at(2)));
        if (!document->contains(row, col)) {
            notes.append(QObject::tr("跳过位置不对的单元格（第 %1 行第 %2 列）。").arg(row + 1).arg(col + 1));
            continue;
        }
        ReportCell &cell = document->cellAt(row, col);
        if (placed.contains(cell.cellKey())) {
            notes.append(QObject::tr("单元格 %1 有多行，用编号最大的一行。").arg(cell.cellKey()));
        }
        placed.insert(cell.cellKey());
        applyCellRow(cells, cellRows.at(i), legacy, &cell);
    }
    for (int i = 0; i < timeRows.size(); ++i) {
        const int row = static_cast<int>(dbInteger(timeRows.at(i).at(2)));
        const int col = static_cast<int>(dbInteger(timeRows.at(i).at(3)));
        if (!document->contains(row, col)) {
            notes.append(QObject::tr("跳过位置不对的时间单元格（第 %1 行第 %2 列）。").arg(row + 1).arg(col + 1));
            continue;
        }
        ReportCell &cell = document->cellAt(row, col);
        if (storedInCellTable(cell)) {
            notes.append(QObject::tr("单元格 %1 同时是普通单元格和时间单元格，按时间单元格。")
                             .arg(cell.cellKey()));
        }
        const int keepRow = cell.row;
        const int keepCol = cell.col;
        cell = ReportCell();
        cell.row = keepRow;
        cell.col = keepCol;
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

QStringList ReportRepository::validate(const ReportDocument &document)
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
            const ReportCell &cell = document.cellAt(row, col);
            if (!storedInCellTable(cell)) {
                continue;
            }
            const int length = cellComment(cell).size();
            if (length > kCommentChars) {
                problems.append(QObject::tr("单元格 %1 的内容有 %2 个字，最多 %3 个字。")
                                    .arg(cell.cellKey()).arg(length).arg(kCommentChars));
            }
            if (cell.signalName.size() > kNameChars || cell.bayName.size() > kNameChars
                || cell.equipName.size() > kNameChars) {
                problems.append(QObject::tr("单元格 %1 的信号、间隔或设备名称超过 %2 个字符。")
                                    .arg(cell.cellKey()).arg(kNameChars));
            }
        }
    }
    return problems;
}

bool ReportRepository::writeMeta(ReportDocument *document, QString *error) const
{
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
            values << DbParam::integerParam(info.REPORTTYPE);
        } else if (column == QLatin1String("ROWDATA")) {
            values << DbParam::integerParam(document->rowCount());
        } else if (column == QLatin1String("COLDATA")) {
            values << DbParam::integerParam(document->colCount());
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

bool ReportRepository::writeCells(ReportDocument *document, QString *error) const
{
    qint64 nextId = 0;
    QSet<qint64> used;
    QList<QList<DbParam> > rows;
    for (int row = 0; row < document->rowCount(); ++row) {
        for (int col = 0; col < document->colCount(); ++col) {
            ReportCell &cell = document->cellAt(row, col);
            if (!storedInCellTable(cell)) {
                cell.cellId = 0;
                continue;
            }
            /* 库里两行同号（导出没有主键约束）时，第二个单元格换新号，保存后每格一个编号。 */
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

bool ReportRepository::writeTimeCells(ReportDocument *document, QString *error) const
{
    qint64 nextId = 0;
    QSet<qint64> used;
    QList<QList<DbParam> > rows;
    for (int row = 0; row < document->rowCount(); ++row) {
        for (int col = 0; col < document->colCount(); ++col) {
            ReportCell &cell = document->cellAt(row, col);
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

bool ReportRepository::saveReport(ReportDocument *document, QString *error) const
{
    if (!dbReady(m_db, error)) {
        return false;
    }
    const QStringList problems = validate(*document);
    if (!problems.isEmpty()) {
        *error = problems.join(QLatin1Char('\n'));
        return false;
    }
    /*
     * 在副本上写：失败时调用方的文档（编号、单元格编号）保持保存前的样子。
     * 支持事务的驱动：定义、单元格、时间单元格整份在一个事务里写，中途失败时
     * Transaction 析构回滚。旧驱动退回逐条自动提交，那时中途失败可能只写了一部分。
     */
    ReportDocument work = *document;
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
    if (!writeMeta(&work, error) || !writeCells(&work, error) || !writeTimeCells(&work, error)) {
        return false;
    }
    if (transactional && !transaction.commit(error)) {
        return false;
    }
    *document = work;
    return true;
}

bool ReportRepository::saveReportAs(ReportDocument *document, const QString &newName,
                                    QString *error) const
{
    ReportDocument copy = *document;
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

bool ReportRepository::autoPrintReportIds(QList<qint64> *out, QString *error) const
{
    out->clear();
    if (!dbReady(m_db, error)) {
        return false;
    }
    QList<DbRow> rows;
    if (!m_db->queryRows(QStringLiteral("SELECT %1 FROM %2 WHERE %3 = ? ORDER BY %1")
                             .arg(dbName(QStringLiteral("REPORTID")), dbName(metaTable(false)),
                                  dbName(QStringLiteral("ISAUTOPRINT"))),
                         idParam(1), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        out->append(dbInteger(rows.at(i).at(0)));
    }
    return true;
}

bool ReportRepository::deleteReport(qint64 reportId, QString *error) const
{
    if (!dbReady(m_db, error)) {
        return false;
    }
    /* 先删单元格再删定义：中途失败时报表仍在清单里，可以再删一次。 */
    for (int pass = 0; pass < 2; ++pass) {
        const bool legacy = pass == 1;
        const QStringList tables = QStringList() << cellTable(legacy) << timeTable(legacy)
                                                 << metaTable(legacy);
        for (int i = 0; i < tables.size(); ++i) {
            if (!m_db->execParams(QStringLiteral("DELETE FROM %1 WHERE %2 = ?")
                                      .arg(dbName(tables.at(i)), dbName(QStringLiteral("REPORTID"))),
                                  idParam(reportId), error)) {
                return false;
            }
        }
    }
    return true;
}

} // namespace report
} // namespace arp
