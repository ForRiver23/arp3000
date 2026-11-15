#include "arp/hisstore/relational_backend.h"

#include "arp/hisstore/curve_codec.h"
#include "arp/hisstore/day_record.h"
#include "arp/hisstore/store_units.h"

#include "arp/db/database.h"
#include "arp/db/transaction.h"

#include "arp/scada/quality.h"

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>

namespace arp {
namespace hisstore {

namespace {

const char kTable[] = "HTDAYSTORE_DATA";
const qint64 kMsPerMinute = 60000;
const qint64 kMsPerDay = 86400000;
/* streamSegments 一条语句里 IN 列表的登记数上限。 */
const int kLinksPerQuery = 500;

bool isOracleLike(const QString &driver) {
    return driver == QLatin1String("oracle") || driver == QLatin1String("dameng");
}

/* 标识符引号：语句里按标准 SQL 写双引号，MySQL（缺省没开 ANSI_QUOTES，双引号是字符串）换成反引号。
 * 要加引号是因为 MAXVALUE 在 MySQL 里是保留字。语句里没有带双引号的字符串常量（日期格式用单引号），
 * 整句替换是安全的。 */
QString forDriver(const QString &sql, const QString &driver) {
    if (driver != QLatin1String("mysql")) {
        return sql;
    }
    QString out = sql;
    out.replace(QLatin1Char('"'), QLatin1Char('`'));
    return out;
}

/* 日期占位符：oracle、dameng 需要 TO_DATE 转换，其他驱动接受文本。 */
QString dateSlot(bool oracleLike) {
    return oracleLike ? QStringLiteral("TO_DATE(?,'YYYY-MM-DD HH24:MI:SS')") : QStringLiteral("?");
}

DbParam dateParamOf(qint64 ms) {
    return DbParam::text(QDateTime::fromMSecsSinceEpoch(ms)
                             .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
}

DbParam numberParam(double value, bool has) {
    if (!has || qIsNaN(value)) {
        return DbParam::nullParam();
    }
    return DbParam::realParam(value);
}

/* 读回的日期文本：ISO 或 yyyy-MM-dd HH:mm:ss。解析不了返回 0。 */
qint64 parseDateText(const QString &text) {
    QDateTime when = QDateTime::fromString(text, Qt::ISODate);
    if (!when.isValid()) {
        when = QDateTime::fromString(text, QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    }
    return when.isValid() ? when.toMSecsSinceEpoch() : 0;
}

double numberOf(const DbValue &cell) {
    bool ok = false;
    const double value = cell.text().toDouble(&ok);
    return ok ? value : 0.0;
}

/* 每个整点取该点内最后一个有效时段的值，没有则 NaN。 */
QList<double> hourlyLast(const QList<double> &slotValues, int periodMinutes) {
    QList<double> hourly;
    for (int h = 0; h < 24; ++h) {
        hourly.append(CurveCodec::missingValue());
    }
    for (int i = 0; i < slotValues.size(); ++i) {
        if (!CurveCodec::isMissing(slotValues.at(i))) {
            hourly[(i * periodMinutes) / 60] = slotValues.at(i);
        }
    }
    return hourly;
}

/* 整点增量：本点读数减去前一点读数，两者都有效才有值；第 0 点没有前值，为 NaN。 */
QList<double> hourlyIncrements(const QList<double> &readings) {
    QList<double> increments;
    for (int h = 0; h < readings.size(); ++h) {
        if (h == 0 || CurveCodec::isMissing(readings.at(h)) || CurveCodec::isMissing(readings.at(h - 1))) {
            increments.append(CurveCodec::missingValue());
        } else {
            increments.append(readings.at(h) - readings.at(h - 1));
        }
    }
    return increments;
}

QString rowKeyPredicate(bool oracleLike) {
    return QStringLiteral("\"LINKID\" = ? AND \"YMD\" = ") + dateSlot(oracleLike);
}

/* 主键 (LINKID, YMD) 的行在不在。出错时 error 非空。 */
bool rowExists(arp::db::Database *db, qint64 linkId, const DbParam &ymd, const QString &predicate,
               QString *error) {
    error->clear();
    QList<DbRow> counted;
    QList<DbParam> keyParams;
    keyParams << DbParam::integerParam(linkId) << ymd;
    if (!db->queryRows(forDriver(QStringLiteral("SELECT COUNT(*) FROM \"%1\" WHERE %2")
                                     .arg(QString::fromLatin1(kTable), predicate),
                                 db->driver()),
                       keyParams, &counted, error)) {
        if (error->isEmpty()) {
            *error = QStringLiteral("查询 %1 失败").arg(QString::fromLatin1(kTable));
        }
        return false;
    }
    return !counted.isEmpty() && counted.at(0).at(0).text() != QLatin1String("0");
}

/* 段的 CURVEVALUE 解出时段数组：版本 1，缺数为 NaN。 */
QList<HistoryPoint> minutePoints(const QByteArray &blob, qint64 startMs, qint64 *periodMs) {
    QList<HistoryPoint> points;
    QList<double> slotValues;
    *periodMs = 0;
    if (blob.isEmpty() || !CurveCodec::decode(blob, &slotValues) || slotValues.isEmpty()) {
        return points;
    }
    *periodMs = kMsPerDay / slotValues.size();
    for (int i = 0; i < slotValues.size(); ++i) {
        const qint64 at = startMs + static_cast<qint64>(i) * (*periodMs);
        if (CurveCodec::isMissing(slotValues.at(i))) {
            points.append(HistoryPoint(at, CurveCodec::missingValue(), scada::quality::Invalid));
        } else {
            points.append(HistoryPoint(at, slotValues.at(i), 0));
        }
    }
    return points;
}

/*
 * 一行读回的段：offset 起依次是 YMD、MAXVALUE、MINVALUE、MAXTIME、MINTIME、AVGVALUE、SUMVALUE、
 * CURVEVALUE。秒级的曲线解不开时返回假。
 */
bool segmentFromRow(const DbRow &row, int offset, qint64 linkId, int storeMode, Segment *segment,
                    QString *error) {
    segment->linkId = linkId;
    segment->storeMode = storeMode;
    segment->startMs = parseDateText(row.at(offset).text());
    if (!row.at(offset + 1).isNull()) {
        segment->stats.hasValue = true;
        segment->stats.maxValue = numberOf(row.at(offset + 1));
        segment->stats.minValue = numberOf(row.at(offset + 2));
        segment->stats.maxTimeMs = parseDateText(row.at(offset + 3).text());
        segment->stats.minTimeMs = parseDateText(row.at(offset + 4).text());
        segment->stats.avgValue = numberOf(row.at(offset + 5));
        segment->stats.sumValue = numberOf(row.at(offset + 6));
    }
    const DbValue &curve = row.at(offset + 7);
    if (storeMode == kStoreMinute) {
        segment->points = minutePoints(curve.bytes(), segment->startMs, &segment->periodMs);
    } else if (!curve.isNull() && !CurveCodec::decodeChanges(curve.bytes(), segment->startMs,
                                                             &segment->points)) {
        *error = QStringLiteral("秒级段的曲线不是版本 2 的格式（%1）").arg(row.at(offset).text());
        return false;
    }
    return true;
}

/* streamSegments 的逐行接收：第一列是 LINKID，后面同 segmentFromRow；一行解出一段就交给 sink。 */
class SegmentRowSink : public arp::db::DbRowSink {
public:
    SegmentRowSink(int storeMode, SegmentSink *sink)
        : m_storeMode(storeMode)
        , m_sink(sink)
        , m_stopped(false)
    {
    }

    bool onRow(const DbRow &row) override {
        Segment segment;
        if (row.size() < 9) {
            m_error = QStringLiteral("读回的段列数不对");
            return false;
        }
        bool ok = false;
        const qint64 linkId = row.at(0).text().toLongLong(&ok);
        if (!ok) {
            m_error = QStringLiteral("读回的段没有 LINKID");
            return false;
        }
        if (!segmentFromRow(row, 1, linkId, m_storeMode, &segment, &m_error)) {
            return false;
        }
        if (!m_sink->onSegment(segment)) {
            m_stopped = true;
            return false;
        }
        return true;
    }

    const QString &error() const { return m_error; }
    bool stopped() const { return m_stopped; }

private:
    int m_storeMode;
    SegmentSink *m_sink;
    bool m_stopped;
    QString m_error;
};

} // namespace

RelationalBackend::RelationalBackend(arp::db::Database *db)
    : m_db(db)
{
}

bool RelationalBackend::writeSegment(const Segment &segment, QString *error) {
    const bool oracleLike = isOracleLike(m_db->driver());
    const bool minute = segment.storeMode == kStoreMinute;
    DbParam curve = DbParam::nullParam();
    DbParam clock = DbParam::nullParam();
    DbParam meter = DbParam::nullParam();
    if (minute) {
        if (segment.periodMs <= 0 || kMsPerDay % segment.periodMs != 0) {
            *error = QStringLiteral("分钟级段的时段长度不合法: %1").arg(segment.periodMs);
            return false;
        }
        DayRecord day(segment.startMs, static_cast<int>(segment.periodMs / kMsPerMinute));
        QList<double> slotValues;
        for (int i = 0; i < day.slotCount(); ++i) {
            slotValues.append(CurveCodec::missingValue());
        }
        for (int i = 0; i < segment.points.size(); ++i) {
            const HistoryPoint &point = segment.points.at(i);
            const qint64 offset = point.timeMs - segment.startMs;
            if (offset < 0 || offset % segment.periodMs != 0) {
                continue;
            }
            const qint64 index = offset / segment.periodMs;
            if (index < slotValues.size() && isGoodPoint(point)) {
                slotValues[static_cast<int>(index)] = point.value;
            }
        }
        if (!day.restoreSlots(slotValues)) {
            *error = QStringLiteral("分钟级段的时段数不对");
            return false;
        }
        curve = DbParam::bytes(day.curveBlob());
        if (segment.energy) {
            const QList<double> readings = hourlyLast(slotValues, static_cast<int>(segment.periodMs / kMsPerMinute));
            clock = DbParam::bytes(CurveCodec::encode(hourlyIncrements(readings)));
            meter = DbParam::bytes(CurveCodec::encode(readings));
        } else {
            clock = DbParam::bytes(day.clockBlob());
        }
    } else {
        const QByteArray blob = CurveCodec::encodeChanges(segment.points, segment.startMs);
        if (blob.isEmpty()) {
            *error = QStringLiteral("秒级段有变化点超出一小时范围");
            return false;
        }
        curve = DbParam::bytes(blob);
    }

    const DayStats &stats = segment.stats;
    const DbParam maxValue = numberParam(stats.maxValue, stats.hasValue);
    const DbParam minValue = numberParam(stats.minValue, stats.hasValue);
    const DbParam maxTime = stats.hasValue ? dateParamOf(stats.maxTimeMs) : DbParam::nullParam();
    const DbParam minTime = stats.hasValue ? dateParamOf(stats.minTimeMs) : DbParam::nullParam();
    const DbParam avgValue = numberParam(stats.avgValue, stats.hasValue);
    const DbParam sumValue = numberParam(stats.sumValue, stats.hasValue);
    const QString table = QString::fromLatin1(kTable);
    const QString predicate = rowKeyPredicate(oracleLike);
    const DbParam ymd = dateParamOf(segment.startMs);

    /* 先按主键 UPDATE，没有这一行（受影响 0 行）再 INSERT。日段在一天里、秒级段在一小时里
     * 要反复改写，UPDATE 是常见情况，比先 SELECT COUNT 再写少一条语句。
     * 驱动给不出受影响行数（-1，或旧驱动）时退回先 SELECT COUNT 的做法。 */
    const QString update = forDriver(QStringLiteral(
        "UPDATE \"%1\" SET \"MAXVALUE\" = ?, \"MINVALUE\" = ?, "
        "\"MAXTIME\" = %2, \"MINTIME\" = %3, \"AVGVALUE\" = ?, "
        "\"SUMVALUE\" = ?, \"PEAKVALUE\" = ?, \"VALLEYVALUE\" = ?, "
        "\"CLOCKVALUE\" = ?, \"CLOCKMETER\" = ?, \"CURVEVALUE\" = ? "
        "WHERE \"LINKID\" = ? AND \"YMD\" = %4")
        .arg(table, dateSlot(oracleLike), dateSlot(oracleLike), dateSlot(oracleLike)),
        m_db->driver());
    QList<DbParam> params;
    params << maxValue << minValue << maxTime << minTime << avgValue << sumValue
           << maxValue << minValue << clock << meter << curve
           << DbParam::integerParam(segment.linkId) << ymd;
    bool exists = false;
    if (m_db->supportsTransactions()) {
        qint64 affected = -1;
        if (!m_db->execParams(update, params, &affected, error)) {
            return false;
        }
        if (affected > 0) {
            return true;
        }
        if (affected < 0) {
            exists = rowExists(m_db, segment.linkId, ymd, predicate, error);
            if (!error->isEmpty()) {
                return false;
            }
        }
    } else {
        exists = rowExists(m_db, segment.linkId, ymd, predicate, error);
        if (!error->isEmpty()) {
            return false;
        }
        if (exists) {
            return m_db->execParams(update, params, error);
        }
    }
    if (exists) {
        return true;
    }
    const QString insert = forDriver(QStringLiteral(
        "INSERT INTO \"%1\" (\"ID\", \"LINKID\", \"YMD\", \"MAXVALUE\", "
        "\"MINVALUE\", \"MAXTIME\", \"MINTIME\", \"AVGVALUE\", \"SUMVALUE\", "
        "\"PEAKVALUE\", \"VALLEYVALUE\", \"CLOCKVALUE\", \"CLOCKMETER\", "
        "\"CURVEVALUE\") VALUES (?, ?, %2, ?, ?, %3, %4, ?, ?, ?, ?, ?, "
        "?, ?)")
        .arg(table, dateSlot(oracleLike), dateSlot(oracleLike), dateSlot(oracleLike)),
        m_db->driver());
    params.clear();
    params << DbParam::integerParam(segment.linkId) << DbParam::integerParam(segment.linkId)
           << ymd << maxValue << minValue << maxTime << minTime << avgValue << sumValue
           << maxValue << minValue << clock << meter << curve;
    return m_db->execParams(insert, params, error);
}

bool RelationalBackend::writeSegments(const QList<Segment> &segments, QString *error) {
    /* 一批放进一个事务：每条自动提交的语句都要落盘或往返一次，一批只提交一次快得多。
     * 失败时守卫回滚整批，调用方下次重写。旧驱动没有事务接口，逐段自动提交。 */
    if (segments.size() < 2 || !m_db->supportsTransactions()) {
        return HistoryBackend::writeSegments(segments, error);
    }
    arp::db::Transaction transaction(m_db);
    if (!transaction.begin(error)) {
        return false;
    }
    for (int i = 0; i < segments.size(); ++i) {
        if (!writeSegment(segments.at(i), error)) {
            return false;
        }
    }
    return transaction.commit(error);
}

bool RelationalBackend::readSegments(qint64 linkId, int storeMode, qint64 fromMs, qint64 toMs,
                                     QList<Segment> *out, QString *error) {
    out->clear();
    const bool oracleLike = isOracleLike(m_db->driver());
    const qint64 lowStart = segmentStartOf(storeMode, fromMs);
    const QString sql = QStringLiteral(
        "SELECT \"YMD\", \"MAXVALUE\", \"MINVALUE\", \"MAXTIME\", \"MINTIME\", \"AVGVALUE\", "
        "\"SUMVALUE\", \"CURVEVALUE\" FROM \"%1\" WHERE \"LINKID\" = ? AND \"YMD\" >= %2 "
        "AND \"YMD\" <= %3 ORDER BY \"YMD\"")
        .arg(QString::fromLatin1(kTable), dateSlot(oracleLike), dateSlot(oracleLike));
    /* 段起点是整秒。起点 < toMs 等价于 起点 <= toMs - 1 毫秒，文本格式只到秒，取 toMs - 1 再截断。 */
    QList<DbParam> params;
    params << DbParam::integerParam(linkId) << dateParamOf(lowStart) << dateParamOf(toMs - 1);
    QList<DbRow> rows;
    if (!m_db->queryRows(forDriver(sql, m_db->driver()), params, &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        Segment segment;
        if (!segmentFromRow(rows.at(i), 0, linkId, storeMode, &segment, error)) {
            return false;
        }
        out->append(segment);
    }
    return true;
}

bool RelationalBackend::streamSegments(const QList<qint64> &linkIds, int storeMode,
                                       qint64 fromMs, qint64 toMs, SegmentSink *sink,
                                       QString *error) {
    const bool oracleLike = isOracleLike(m_db->driver());
    const qint64 lowStart = segmentStartOf(storeMode, fromMs);
    /* 一条语句的 IN 列表不超过 kLinksPerQuery 个（Oracle 一个 IN 最多 1000 项），多了分几条读。 */
    for (int first = 0; first < linkIds.size(); first += kLinksPerQuery) {
        const QList<qint64> chunk = linkIds.mid(first, kLinksPerQuery);
        QStringList marks;
        QList<DbParam> params;
        for (int i = 0; i < chunk.size(); ++i) {
            marks << QStringLiteral("?");
            params << DbParam::integerParam(chunk.at(i));
        }
        params << dateParamOf(lowStart) << dateParamOf(toMs - 1);
        const QString sql = QStringLiteral(
            "SELECT \"LINKID\", \"YMD\", \"MAXVALUE\", \"MINVALUE\", \"MAXTIME\", \"MINTIME\", "
            "\"AVGVALUE\", \"SUMVALUE\", \"CURVEVALUE\" FROM \"%1\" WHERE \"LINKID\" IN (%2) "
            "AND \"YMD\" >= %3 AND \"YMD\" <= %4 ORDER BY \"LINKID\", \"YMD\"")
            .arg(QString::fromLatin1(kTable), marks.join(QStringLiteral(", ")),
                 dateSlot(oracleLike), dateSlot(oracleLike));
        SegmentRowSink rows(storeMode, sink);
        if (!m_db->queryEach(forDriver(sql, m_db->driver()), params, &rows, error)) {
            return false;
        }
        if (!rows.error().isEmpty()) {
            *error = rows.error();
            return false;
        }
        if (rows.stopped()) {
            return true;
        }
    }
    return true;
}

bool RelationalBackend::purgeBefore(int storeMode, qint64 cutoffMs, qint64 *deleted,
                                    QString *error) {
    const bool oracleLike = isOracleLike(m_db->driver());
    /* 段结束不晚于 cutoffMs 的段：起点不晚于 cutoffMs - 段长。 */
    const qint64 threshold = cutoffMs - segmentLengthMs(storeMode);
    const QString where = QStringLiteral(
        "\"YMD\" <= %1 AND \"LINKID\" IN (SELECT \"ID\" FROM \"HTDAYSTORE\" WHERE \"STOREMODE\" = ?)")
        .arg(dateSlot(oracleLike));
    QList<DbParam> params;
    params << dateParamOf(threshold) << DbParam::integerParam(storeMode);
    const QString remove = forDriver(QStringLiteral("DELETE FROM \"%1\" WHERE %2")
                                         .arg(QString::fromLatin1(kTable), where),
                                     m_db->driver());
    /* 删掉的行数取 DELETE 的受影响行数；驱动给不出时（-1，或旧驱动）先 SELECT COUNT。 */
    if (m_db->supportsTransactions()) {
        qint64 affected = -1;
        if (!m_db->execParams(remove, params, &affected, error)) {
            return false;
        }
        if (affected >= 0) {
            if (deleted != nullptr) {
                *deleted = affected;
            }
            return true;
        }
        /* 行已经删了，数不出来：按 0 报。 */
        if (deleted != nullptr) {
            *deleted = 0;
        }
        return true;
    }
    QList<DbRow> counted;
    if (!m_db->queryRows(forDriver(QStringLiteral("SELECT COUNT(*) FROM \"%1\" WHERE %2")
                                       .arg(QString::fromLatin1(kTable), where),
                                   m_db->driver()),
                         params, &counted, error)) {
        return false;
    }
    if (deleted != nullptr) {
        *deleted = counted.isEmpty() ? 0 : counted.at(0).at(0).text().toLongLong();
    }
    return m_db->execParams(remove, params, error);
}

bool RelationalBackend::reconnect(QString *error) {
    m_db->close();
    return m_db->open(error);
}

QString RelationalBackend::backendName() const {
    return QStringLiteral("relational");
}

} // namespace hisstore
} // namespace arp
