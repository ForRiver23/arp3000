#include "arp/hisstore/history_writer.h"

#include "arp/hisstore/curve_codec.h"

#include "arp_db.h"

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>

namespace arp {
namespace hisstore {

namespace {

const char kTableName[] = "HTDAYSTORE_DATA";

bool isOracleLike(const QString &driver) {
    return driver == QLatin1String("oracle") || driver == QLatin1String("dameng");
}

/* 日期占位符。Oracle 和达梦的 DATE 列要求显式转换，其他驱动接受文本。 */
QString dateSlot(bool oracleLike) {
    return oracleLike ? QStringLiteral("TO_DATE(?,'YYYY-MM-DD HH24:MI:SS')") : QStringLiteral("?");
}

DbParam dateParam(qint64 ms, bool has) {
    if (!has) {
        return DbParam::nullParam();
    }
    return DbParam::text(QDateTime::fromMSecsSinceEpoch(ms)
                             .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
}

DbParam numberParam(double value, bool has) {
    if (!has || CurveCodec::isMissing(value)) {
        return DbParam::nullParam();
    }
    return DbParam::realParam(value);
}

QString rowKeyPredicate(bool oracleLike) {
    return QStringLiteral("\"LINKID\" = ? AND \"YMD\" = ") + dateSlot(oracleLike);
}

QList<DbParam> rowKeyParams(qint64 linkId, qint64 dayStartMs) {
    QList<DbParam> params;
    params << DbParam::integerParam(linkId) << dateParam(dayStartMs, true);
    return params;
}

} // namespace

HistoryWriter::HistoryWriter(arp::ArpDb *db)
    : m_db(db)
{
}

bool HistoryWriter::writeDay(qint64 linkId, const DayRecord &day, QString *error) {
    const bool oracleLike = isOracleLike(m_db->driver());
    const QString table = QString::fromLatin1(kTableName);
    const QString predicate = rowKeyPredicate(oracleLike);

    QList<DbRow> counted;
    const QString countSql = QStringLiteral("SELECT COUNT(*) FROM \"%1\" WHERE %2").arg(table, predicate);
    if (!m_db->queryRows(countSql, rowKeyParams(linkId, day.dayStartMs()), &counted, error)) {
        return false;
    }
    const bool exists = !counted.isEmpty() && counted.at(0).at(0).text() != QLatin1String("0");

    const DayStats stats = day.stats();
    const DbParam maxValue = numberParam(stats.maxValue, stats.hasValue);
    const DbParam minValue = numberParam(stats.minValue, stats.hasValue);
    const DbParam maxTime = dateParam(stats.maxTimeMs, stats.hasValue);
    const DbParam minTime = dateParam(stats.minTimeMs, stats.hasValue);
    const DbParam avgValue = numberParam(stats.avgValue, stats.hasValue);
    const DbParam sumValue = numberParam(stats.sumValue, stats.hasValue);
    const DbParam clockValue = DbParam::bytes(day.clockBlob());
    const DbParam curveValue = DbParam::bytes(day.curveBlob());

    QString sql;
    QList<DbParam> params;
    if (exists) {
        sql = QStringLiteral("UPDATE \"%1\" SET \"MAXVALUE\" = ?, \"MINVALUE\" = ?, "
                             "\"MAXTIME\" = %2, \"MINTIME\" = %3, \"AVGVALUE\" = ?, "
                             "\"SUMVALUE\" = ?, \"PEAKVALUE\" = ?, \"VALLEYVALUE\" = ?, "
                             "\"CLOCKVALUE\" = ?, \"CLOCKMETER\" = NULL, \"CURVEVALUE\" = ? "
                             "WHERE \"LINKID\" = ? AND \"YMD\" = %4")
                  .arg(table, dateSlot(oracleLike), dateSlot(oracleLike), dateSlot(oracleLike));
        params << maxValue << minValue << maxTime << minTime << avgValue << sumValue
               << maxValue << minValue << clockValue << curveValue
               << DbParam::integerParam(linkId) << dateParam(day.dayStartMs(), true);
    } else {
        sql = QStringLiteral("INSERT INTO \"%1\" (\"ID\", \"LINKID\", \"YMD\", \"MAXVALUE\", "
                             "\"MINVALUE\", \"MAXTIME\", \"MINTIME\", \"AVGVALUE\", \"SUMVALUE\", "
                             "\"PEAKVALUE\", \"VALLEYVALUE\", \"CLOCKVALUE\", \"CLOCKMETER\", "
                             "\"CURVEVALUE\") VALUES (?, ?, %2, ?, ?, %3, %4, ?, ?, ?, ?, ?, "
                             "NULL, ?)")
                  .arg(table, dateSlot(oracleLike), dateSlot(oracleLike), dateSlot(oracleLike));
        params << DbParam::integerParam(linkId) << DbParam::integerParam(linkId)
               << dateParam(day.dayStartMs(), true)
               << maxValue << minValue << maxTime << minTime << avgValue << sumValue
               << maxValue << minValue << clockValue << curveValue;
    }
    return m_db->execParams(sql, params, error);
}

bool HistoryWriter::readCurve(qint64 linkId, qint64 dayStartMs, QList<double> *values, bool *found,
                              QString *error) {
    values->clear();
    *found = false;
    const bool oracleLike = isOracleLike(m_db->driver());
    const QString sql = QStringLiteral("SELECT \"CURVEVALUE\" FROM \"%1\" WHERE %2")
                            .arg(QString::fromLatin1(kTableName), rowKeyPredicate(oracleLike));
    QList<DbRow> rows;
    if (!m_db->queryRows(sql, rowKeyParams(linkId, dayStartMs), &rows, error)) {
        return false;
    }
    if (rows.isEmpty()) {
        return true;
    }
    *found = true;
    const DbValue &cell = rows.at(0).at(0);
    if (cell.isNull() || cell.bytes().isEmpty()) {
        return true;
    }
    if (!CurveCodec::decode(cell.bytes(), values)) {
        *error = QStringLiteral("已有曲线不是版本 1 的格式");
        return false;
    }
    return true;
}

bool HistoryWriter::reconnect(QString *error) {
    m_db->close();
    return m_db->open(error);
}

} // namespace hisstore
} // namespace arp
