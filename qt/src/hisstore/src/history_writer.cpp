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

bool supportsCurveRead(const QString &driver) {
    return driver == QLatin1String("sqlite") || driver == QLatin1String("mysql");
}

QString dateLiteral(qint64 ms, bool oracleLike) {
    const QString text = QDateTime::fromMSecsSinceEpoch(ms)
                             .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    if (oracleLike) {
        return QStringLiteral("TO_DATE('%1','YYYY-MM-DD HH24:MI:SS')").arg(text);
    }
    return QStringLiteral("'%1'").arg(text);
}

QString dateOrNull(qint64 ms, bool has, bool oracleLike) {
    return has ? dateLiteral(ms, oracleLike) : QStringLiteral("NULL");
}

QString numberOrNull(double value, bool has) {
    if (!has || CurveCodec::isMissing(value)) {
        return QStringLiteral("NULL");
    }
    return QString::number(value, 'g', 17);
}

QString blobLiteral(const QByteArray &blob, bool oracleLike) {
    const QString hex = QString::fromLatin1(blob.toHex());
    if (oracleLike) {
        return QStringLiteral("TO_BLOB(HEXTORAW('%1'))").arg(hex);
    }
    return QStringLiteral("X'%1'").arg(hex);
}

/* 行的文本，NULL 写成空串。这里只读计数和十六进制文本，空串就是没有值。 */
int collectTextRow(void *userData,
                   int columnCount,
                   const char *const *columnNames,
                   const char *const *values) {
    (void)columnNames;
    QList<QStringList> *rows = static_cast<QList<QStringList> *>(userData);
    if (columnCount <= 0 || values == nullptr) {
        return 0;
    }
    QStringList row;
    for (int i = 0; i < columnCount; ++i) {
        row << (values[i] == nullptr ? QString() : QString::fromUtf8(values[i]));
    }
    rows->append(row);
    return 0;
}

QString rowKeyPredicate(qint64 linkId, qint64 dayStartMs, bool oracleLike) {
    return QStringLiteral("\"LINKID\" = %1 AND \"YMD\" = %2")
        .arg(QString::number(linkId), dateLiteral(dayStartMs, oracleLike));
}

} // namespace

HistoryWriter::HistoryWriter(arp::ArpDb *db)
    : m_db(db)
{
}

bool HistoryWriter::writeDay(qint64 linkId, const DayRecord &day, QString *error) {
    const QString driver = m_db->driver();
    const bool oracleLike = isOracleLike(driver);
    const QString predicate = rowKeyPredicate(linkId, day.dayStartMs(), oracleLike);

    QList<QStringList> counted;
    const QString countSql = QStringLiteral("SELECT COUNT(*) FROM \"%1\" WHERE %2")
                                 .arg(QString::fromLatin1(kTableName), predicate);
    if (!m_db->query(countSql, collectTextRow, &counted, error)) {
        return false;
    }
    const bool exists = !counted.isEmpty() && counted.at(0).at(0) != QLatin1String("0");

    const DayStats stats = day.stats();
    const QString key = QString::number(linkId);
    const QString maxValue = numberOrNull(stats.maxValue, stats.hasValue);
    const QString minValue = numberOrNull(stats.minValue, stats.hasValue);
    const QString maxTime = dateOrNull(stats.maxTimeMs, stats.hasValue, oracleLike);
    const QString minTime = dateOrNull(stats.minTimeMs, stats.hasValue, oracleLike);
    const QString avgValue = numberOrNull(stats.avgValue, stats.hasValue);
    const QString sumValue = numberOrNull(stats.sumValue, stats.hasValue);
    const QString clockValue = blobLiteral(day.clockBlob(), oracleLike);
    const QString curveValue = blobLiteral(day.curveBlob(), oracleLike);

    const QString table = QString::fromLatin1(kTableName);
    QString sql;
    if (exists) {
        const QStringList assignments = QStringList()
            << (QStringLiteral("\"MAXVALUE\" = ") + maxValue)
            << (QStringLiteral("\"MINVALUE\" = ") + minValue)
            << (QStringLiteral("\"MAXTIME\" = ") + maxTime)
            << (QStringLiteral("\"MINTIME\" = ") + minTime)
            << (QStringLiteral("\"AVGVALUE\" = ") + avgValue)
            << (QStringLiteral("\"SUMVALUE\" = ") + sumValue)
            << (QStringLiteral("\"PEAKVALUE\" = ") + maxValue)
            << (QStringLiteral("\"VALLEYVALUE\" = ") + minValue)
            << (QStringLiteral("\"CLOCKVALUE\" = ") + clockValue)
            << QStringLiteral("\"CLOCKMETER\" = NULL")
            << (QStringLiteral("\"CURVEVALUE\" = ") + curveValue);
        sql = QStringLiteral("UPDATE \"") + table + QStringLiteral("\" SET ")
              + assignments.join(QStringLiteral(", ")) + QStringLiteral(" WHERE ") + predicate;
    } else {
        const QString dayText = dateLiteral(day.dayStartMs(), oracleLike);
        const QStringList values = QStringList()
            << key << key << dayText
            << maxValue << minValue << maxTime << minTime
            << avgValue << sumValue
            << maxValue << minValue
            << clockValue << QStringLiteral("NULL") << curveValue;
        sql = QStringLiteral("INSERT INTO \"") + table
              + QStringLiteral("\" (\"ID\", \"LINKID\", \"YMD\", \"MAXVALUE\", \"MINVALUE\", "
                               "\"MAXTIME\", \"MINTIME\", \"AVGVALUE\", \"SUMVALUE\", "
                               "\"PEAKVALUE\", \"VALLEYVALUE\", \"CLOCKVALUE\", "
                               "\"CLOCKMETER\", \"CURVEVALUE\") VALUES (")
              + values.join(QStringLiteral(", ")) + QStringLiteral(")");
    }
    return m_db->exec(sql, error);
}

bool HistoryWriter::readCurve(qint64 linkId, qint64 dayStartMs, QList<double> *values, bool *found,
                              QString *error) {
    values->clear();
    *found = false;
    const QString driver = m_db->driver();
    if (!supportsCurveRead(driver)) {
        *error = QStringLiteral("驱动 %1 不支持读回曲线").arg(driver);
        return false;
    }
    const bool oracleLike = isOracleLike(driver);
    const QString sql = QStringLiteral("SELECT HEX(\"CURVEVALUE\") FROM \"%1\" WHERE %2")
                            .arg(QString::fromLatin1(kTableName),
                                 rowKeyPredicate(linkId, dayStartMs, oracleLike));
    QList<QStringList> rows;
    if (!m_db->query(sql, collectTextRow, &rows, error)) {
        return false;
    }
    if (rows.isEmpty()) {
        return true;
    }
    *found = true;
    const QByteArray blob = QByteArray::fromHex(rows.at(0).at(0).toLatin1());
    if (blob.isEmpty()) {
        return true;
    }
    if (!CurveCodec::decode(blob, values)) {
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
