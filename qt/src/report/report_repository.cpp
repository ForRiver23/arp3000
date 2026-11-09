#include "report_repository.h"

#include <QObject>
#include <QVector>

namespace arp {
namespace report {

namespace {

struct MetaQueryContext {
    REPORTINFOU *meta;
    bool found;
};

struct CellQueryContext {
    QVector<CELLINFOU> *cells;
};

struct TimeCellQueryContext {
    QVector<RPTTIMECELLU> *cells;
};

int metaQueryRow(void *context, int columnCount, const char *const *columnNames, const char *const *values)
{
    Q_UNUSED(columnCount);
    MetaQueryContext *ctx = static_cast<MetaQueryContext *>(context);
    if (ctx == 0 || values == 0) {
        return 0;
    }
    for (int i = 0; columnNames != 0 && i < columnCount; ++i) {
        const QString col = QString::fromUtf8(columnNames[i]).toUpper();
        const QString val = values[i] == 0 ? QString() : QString::fromUtf8(values[i]);
        if (col == QLatin1String("REPORTID")) {
            ctx->meta->REPORTID = val.toLongLong();
        } else if (col == QLatin1String("REPORTNAME")) {
            ctx->meta->REPORTNAME = val;
        } else if (col == QLatin1String("REPORTTYPE")) {
            ctx->meta->REPORTTYPE = val.toLongLong();
        } else if (col == QLatin1String("ROWDATA")) {
            ctx->meta->ROWDATA = val.toLongLong();
        } else if (col == QLatin1String("COLDATA")) {
            ctx->meta->COLDATA = val.toLongLong();
        } else if (col == QLatin1String("ROWQUERY")) {
            ctx->meta->ROWQUERY = val.toLongLong();
        } else if (col == QLatin1String("COLQUERY")) {
            ctx->meta->COLQUERY = val.toLongLong();
        } else if (col == QLatin1String("SITEID")) {
            ctx->meta->SITEID = val.toLongLong();
        }
    }
    ctx->found = true;
    return 0;
}

int cellQueryRow(void *context, int columnCount, const char *const *columnNames, const char *const *values)
{
    CellQueryContext *ctx = static_cast<CellQueryContext *>(context);
    if (ctx == 0 || values == 0) {
        return 0;
    }
    CELLINFOU row;
    for (int i = 0; columnNames != 0 && i < columnCount; ++i) {
        const QString col = QString::fromUtf8(columnNames[i]).toUpper();
        const QString val = values[i] == 0 ? QString() : QString::fromUtf8(values[i]);
        if (col == QLatin1String("CELLID")) {
            row.CELLID = val.toLongLong();
        } else if (col == QLatin1String("REPORTID")) {
            row.REPORTID = val.toLongLong();
        } else if (col == QLatin1String("COL")) {
            row.COL = val.toLongLong();
        } else if (col == QLatin1String("ROW1")) {
            row.ROW1 = val.toLongLong();
        } else if (col == QLatin1String("LINKID")) {
            row.LINKID = val.toLongLong();
        } else if (col == QLatin1String("CELLTYPE")) {
            row.CELLTYPE = val.toLongLong();
        } else if (col == QLatin1String("OFFSETTIME")) {
            row.OFFSETTIME = val.toLongLong();
        } else if (col == QLatin1String("VALUETYPE")) {
            row.VALUETYPE = val.toLongLong();
        } else if (col == QLatin1String("SIGNALID")) {
            row.SIGNALID = val.toLongLong();
        } else if (col == QLatin1String("SIGTYPE")) {
            row.SIGTYPE = val.toLongLong();
        } else if (col == QLatin1String("COMMENT1")) {
            row.COMMENT1 = val;
        } else if (col == QLatin1String("XIAOSHUWEI")) {
            row.XIAOSHUWEI = val.toLongLong();
        }
    }
    ctx->cells->append(row);
    return 0;
}

int timeCellQueryRow(void *context, int columnCount, const char *const *columnNames, const char *const *values)
{
    Q_UNUSED(columnCount);
    TimeCellQueryContext *ctx = static_cast<TimeCellQueryContext *>(context);
    if (ctx == 0 || values == 0) {
        return 0;
    }
    RPTTIMECELLU row;
    for (int i = 0; columnNames != 0 && i < columnCount; ++i) {
        const QString col = QString::fromUtf8(columnNames[i]).toUpper();
        const QString val = values[i] == 0 ? QString() : QString::fromUtf8(values[i]);
        if (col == QLatin1String("TIMECELLID")) {
            row.TIMECELLID = val.toLongLong();
        } else if (col == QLatin1String("REPORTID")) {
            row.REPORTID = val.toLongLong();
        } else if (col == QLatin1String("CELLROW")) {
            row.CELLROW = val.toLongLong();
        } else if (col == QLatin1String("CELLCOL")) {
            row.CELLCOL = val.toLongLong();
        } else if (col == QLatin1String("OFFSETTIME")) {
            row.OFFSETTIME = val.toLongLong();
        }
    }
    ctx->cells->append(row);
    return 0;
}

} // namespace

ReportRepository::ReportRepository(const ReportDbCallbacks *callbacks)
    : m_callbacks(callbacks)
{
}

QString ReportRepository::sqlEscape(const QString &value) const
{
    QString out = value;
    out.replace(QLatin1Char('\''), QString::fromUtf8("''"));
    return out;
}

bool ReportRepository::loadMeta(qint64 reportId, REPORTINFOU *meta, QString *error) const
{
    const QString sql = QString::fromUtf8(
                            "SELECT REPORTID, REPORTNAME, REPORTTYPE, ROWDATA, COLDATA, ROWQUERY, COLQUERY, SITEID "
                            "FROM REPORTINFOU WHERE REPORTID = %1")
                            .arg(reportId);
    MetaQueryContext ctx;
    ctx.meta = meta;
    ctx.found = false;
    if (!reportDbQuery(m_callbacks, sql, metaQueryRow, error)) {
        return false;
    }
    if (!ctx.found) {
        const QString modelSql = QString::fromUtf8(
                                     "SELECT REPORTID, REPORTNAME, REPORTTYPE, ROWDATA, COLDATA, ROWQUERY, COLQUERY, SITEID "
                                     "FROM REPORTMODEL WHERE REPORTID = %1")
                                     .arg(reportId);
        if (!reportDbQuery(m_callbacks, modelSql, metaQueryRow, error)) {
            return false;
        }
    }
    return ctx.found;
}

bool ReportRepository::loadCells(qint64 reportId, QVector<CELLINFOU> *cells, QString *error) const
{
    const QString sql = QString::fromUtf8(
                            "SELECT CELLID, REPORTID, COL, ROW1, LINKID, CELLTYPE, OFFSETTIME, "
                            "VALUETYPE, SIGNALID, SIGTYPE, COMMENT1, XIAOSHUWEI "
                            "FROM CELLINFOU WHERE REPORTID = %1")
                            .arg(reportId);
    CellQueryContext ctx;
    ctx.cells = cells;
    return reportDbQuery(m_callbacks, sql, cellQueryRow, error);
}

bool ReportRepository::loadTimeCells(qint64 reportId, QVector<RPTTIMECELLU> *cells, QString *error) const
{
    const QString sql = QString::fromUtf8(
                            "SELECT TIMECELLID, REPORTID, CELLROW, CELLCOL, OFFSETTIME "
                            "FROM RPTTIMECELLU WHERE REPORTID = %1")
                            .arg(reportId);
    TimeCellQueryContext ctx;
    ctx.cells = cells;
    return reportDbQuery(m_callbacks, sql, timeCellQueryRow, error);
}

bool ReportRepository::loadReport(qint64 reportId, ReportDocument *document, QString *error) const
{
    if (document == 0) {
        return false;
    }
    REPORTINFOU meta;
    if (!loadMeta(reportId, &meta, error)) {
        return false;
    }
    QVector<CELLINFOU> cells;
    if (!loadCells(reportId, &cells, error)) {
        return false;
    }
    QVector<RPTTIMECELLU> timeCells;
    if (!loadTimeCells(reportId, &timeCells, error)) {
        return false;
    }
    document->clear();
    document->meta() = meta;
    if (meta.ROWDATA > 0) {
        document->setRowCount(static_cast<int>(meta.ROWDATA));
    }
    if (meta.COLDATA > 0) {
        document->setColCount(static_cast<int>(meta.COLDATA));
    }
    document->fromCellInfoRows(cells);
    document->timeCells() = timeCells;
    if (meta.ROWQUERY > 0) {
        document->setTimeAxisOrientation(kTimeAxisHorizontal);
    } else if (meta.COLQUERY > 0) {
        document->setTimeAxisOrientation(kTimeAxisVertical);
    }
    return true;
}

bool ReportRepository::saveReport(const ReportDocument &document, QString *error) const
{
    const REPORTINFOU &meta = document.meta();
    if (meta.REPORTID <= 0) {
        if (error != 0) {
            *error = QObject::tr("Report ID is required before save.");
        }
        return false;
    }
    if (m_callbacks != 0 && m_callbacks->beginBatch != 0) {
        m_callbacks->beginBatch(m_callbacks->context);
    }
    const QString metaSql = QString::fromUtf8(
                                "UPDATE REPORTINFOU SET REPORTNAME='%1', REPORTTYPE=%2, ROWDATA=%3, COLDATA=%4, "
                                "ROWQUERY=%5, COLQUERY=%6, SITEID=%7 WHERE REPORTID=%8")
                                .arg(sqlEscape(meta.REPORTNAME))
                                .arg(meta.REPORTTYPE)
                                .arg(meta.ROWDATA)
                                .arg(meta.COLDATA)
                                .arg(meta.ROWQUERY)
                                .arg(meta.COLQUERY)
                                .arg(meta.SITEID)
                                .arg(meta.REPORTID);
    if (!reportDbExec(m_callbacks, metaSql, error)) {
        if (m_callbacks != 0 && m_callbacks->endBatch != 0) {
            m_callbacks->endBatch(m_callbacks->context, 0);
        }
        return false;
    }
    const QString deleteCells = QString::fromUtf8("DELETE FROM CELLINFOU WHERE REPORTID=%1").arg(meta.REPORTID);
    if (!reportDbExec(m_callbacks, deleteCells, error)) {
        if (m_callbacks != 0 && m_callbacks->endBatch != 0) {
            m_callbacks->endBatch(m_callbacks->context, 0);
        }
        return false;
    }
    const QVector<CELLINFOU> rows = document.toCellInfoRows();
    for (int i = 0; i < rows.size(); ++i) {
        const CELLINFOU &row = rows.at(i);
        const QString insert = QString::fromUtf8(
                                   "INSERT INTO CELLINFOU "
                                   "(CELLID, REPORTID, COL, ROW1, LINKID, CELLTYPE, OFFSETTIME, VALUETYPE, "
                                   "SIGNALID, SIGTYPE, COMMENT1, XIAOSHUWEI) "
                                   "VALUES (%1,%2,%3,%4,%5,%6,%7,%8,%9,%10,'%11',%12)")
                                   .arg(row.CELLID)
                                   .arg(row.REPORTID)
                                   .arg(row.COL)
                                   .arg(row.ROW1)
                                   .arg(row.LINKID)
                                   .arg(row.CELLTYPE)
                                   .arg(row.OFFSETTIME)
                                   .arg(row.VALUETYPE)
                                   .arg(row.SIGNALID)
                                   .arg(row.SIGTYPE)
                                   .arg(sqlEscape(row.COMMENT1))
                                   .arg(row.XIAOSHUWEI);
        if (!reportDbExec(m_callbacks, insert, error)) {
            if (m_callbacks != 0 && m_callbacks->endBatch != 0) {
                m_callbacks->endBatch(m_callbacks->context, 0);
            }
            return false;
        }
    }
    if (m_callbacks != 0 && m_callbacks->endBatch != 0) {
        m_callbacks->endBatch(m_callbacks->context, 1);
    }
    return true;
}

} // namespace report
} // namespace arp
