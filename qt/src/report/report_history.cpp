#include "report_history.h"

#include "report_constants.h"

#include <QObject>

namespace arp {
namespace report {

namespace {

struct HistoryQueryContext {
    ReportHistoryFetcher *fetcher;
    int valueType;
    HistorySample *out;
    bool found;
};

int historyQueryRow(void *context, int columnCount, const char *const *columnNames,
                    const char *const *values)
{
    Q_UNUSED(columnCount);
    Q_UNUSED(columnNames);
    HistoryQueryContext *ctx = static_cast<HistoryQueryContext *>(context);
    if (ctx == 0 || ctx->found || values == 0 || values[0] == 0) {
        return 0;
    }
    *(ctx->out) = ctx->fetcher->parseHistoryRow(ctx->valueType, QString::fromUtf8(values[0]));
    ctx->found = ctx->out->ok;
    return 0;
}

QString escapeSqlLiteral(const QString &text)
{
    QString out = text;
    out.replace(QLatin1Char('\''), QString::fromUtf8("''"));
    return out;
}

} // namespace

ReportHistoryFetcher::ReportHistoryFetcher(const ReportDbCallbacks *callbacks)
    : m_callbacks(callbacks)
{
}

QString ReportHistoryFetcher::dateLiteral(const QDate &date) const
{
    return QString::fromUtf8("DATE '%1'").arg(date.toString(QLatin1String("yyyy-MM-dd")));
}

QString ReportHistoryFetcher::sqlForValueType(int valueType) const
{
    switch (valueType) {
    case kValueTypeMax:
        return QString::fromUtf8("MAXVALUE");
    case kValueTypeMin:
        return QString::fromUtf8("MINVALUE");
    case kValueTypeAvg:
        return QString::fromUtf8("AVGVALUE");
    case kValueTypeSum:
        return QString::fromUtf8("SUMVALUE");
    case kValueTypeCurvePoint:
        return QString::fromUtf8("CURVEVALUE");
    default:
        return QString::fromUtf8("AVGVALUE");
    }
}

HistorySample ReportHistoryFetcher::parseHistoryRow(int valueType, const QString &columnValue) const
{
    HistorySample sample;
    if (columnValue.isEmpty()) {
        return sample;
    }
    if (valueType == kValueTypeCurvePoint) {
        sample.raw = columnValue;
        sample.ok = false;
        return sample;
    }
    bool parsed = false;
    const double v = columnValue.toDouble(&parsed);
    if (parsed) {
        sample.ok = true;
        sample.value = v;
        sample.raw = columnValue;
    }
    return sample;
}

HistorySample ReportHistoryFetcher::fetchForCell(const ReportCell &cell, const REPORTINFOU &meta,
                                                 const QDate &periodDate, QString *error) const
{
    HistorySample sample;
    if (cell.cellType != kCellTypeSignal || cell.signalId <= 0) {
        return sample;
    }
    if (m_callbacks == 0) {
        if (error != 0) {
            *error = QObject::tr("Database is not available for history fetch.");
        }
        return sample;
    }

    QString linkFilter;
    if (cell.linkId > 0) {
        linkFilter = QString::fromUtf8(" AND HTDAYSTORE.ID = %1").arg(cell.linkId);
    } else {
        linkFilter = QString::fromUtf8(" AND HTDAYSTORE.SIGID = %1 AND HTDAYSTORE.SIGTYPE = %2")
                           .arg(cell.signalId)
                           .arg(cell.sigType > 0 ? cell.sigType : kSigTypeAnalog);
    }

    const QString columnName = sqlForValueType(cell.valueType);
    const QString ymd = dateLiteral(periodDate);

    const QString sql = QString::fromUtf8(
                            "SELECT %1 FROM HTDAYSTORE_DATA "
                            "INNER JOIN HTDAYSTORE ON HTDAYSTORE_DATA.LINKID = HTDAYSTORE.ID "
                            "WHERE HTDAYSTORE_DATA.YMD = %2%3")
                            .arg(columnName, ymd, linkFilter);

    HistoryQueryContext ctx;
    ctx.fetcher = const_cast<ReportHistoryFetcher *>(this);
    ctx.valueType = cell.valueType;
    ctx.out = &sample;
    ctx.found = false;

    QString queryError;
    if (!reportDbQuery(m_callbacks, sql, historyQueryRow, &queryError)) {
        if (error != 0) {
            *error = queryError;
        }
        return sample;
    }
    return sample;
}

} // namespace report
} // namespace arp
