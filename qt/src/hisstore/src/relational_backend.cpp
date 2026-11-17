#include "arp/hisstore/relational_backend.h"

#include "segment_row.h"

#include "arp/hisstore/store_units.h"

#include "arp/db/database.h"
#include "arp/db/transaction.h"

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>

namespace arp {
namespace hisstore {

namespace {

const char kTable[] = "HTDAYSTORE_DATA";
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

/*
 * 一行读回的段：offset 起依次是 YMD、MAXVALUE、MINVALUE、MAXTIME、MINTIME、AVGVALUE、SUMVALUE、
 * CURVEVALUE。换算与 ClickHouse 后端共用（segment_row.h）。秒级的曲线解不开时返回假。
 */
bool segmentFromDbRow(const DbRow &row, int offset, qint64 linkId, int storeMode, Segment *segment,
                      QString *error) {
    SegmentRow stored;
    stored.LINKID = linkId;
    stored.YMD = parseDateText(row.at(offset).text());
    stored.hasStats = !row.at(offset + 1).isNull();
    if (stored.hasStats) {
        stored.MAXVALUE = numberOf(row.at(offset + 1));
        stored.MINVALUE = numberOf(row.at(offset + 2));
        stored.MAXTIME = parseDateText(row.at(offset + 3).text());
        stored.MINTIME = parseDateText(row.at(offset + 4).text());
        stored.AVGVALUE = numberOf(row.at(offset + 5));
        stored.SUMVALUE = numberOf(row.at(offset + 6));
    }
    const DbValue &curve = row.at(offset + 7);
    stored.hasCurve = !curve.isNull();
    stored.CURVEVALUE = curve.bytes();
    return segmentFromRow(stored, storeMode, segment, error);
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
        if (!segmentFromDbRow(row, 1, linkId, m_storeMode, &segment, &m_error)) {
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
    SegmentRow row;
    if (!rowFromSegment(segment, &row, error)) {
        return false;
    }
    const DbParam curve = row.hasCurve ? DbParam::bytes(row.CURVEVALUE) : DbParam::nullParam();
    const DbParam clock = row.hasClock ? DbParam::bytes(row.CLOCKVALUE) : DbParam::nullParam();
    const DbParam meter = row.hasMeter ? DbParam::bytes(row.CLOCKMETER) : DbParam::nullParam();
    const DbParam maxValue = numberParam(row.MAXVALUE, row.hasStats);
    const DbParam minValue = numberParam(row.MINVALUE, row.hasStats);
    const DbParam maxTime = row.hasStats ? dateParamOf(row.MAXTIME) : DbParam::nullParam();
    const DbParam minTime = row.hasStats ? dateParamOf(row.MINTIME) : DbParam::nullParam();
    const DbParam avgValue = numberParam(row.AVGVALUE, row.hasStats);
    const DbParam sumValue = numberParam(row.SUMVALUE, row.hasStats);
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
        if (!segmentFromDbRow(rows.at(i), 0, linkId, storeMode, &segment, error)) {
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
