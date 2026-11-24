#include "arp/hisstore/clickhouse_backend.h"

#include "clickhouse_http.h"
#include "segment_row.h"

#include "arp/hisstore/store_units.h"

#include <QByteArray>
#include <QPair>
#include <QStringList>
#include <QUrl>

#include <cmath>
#include <cstring>

namespace arp {
namespace hisstore {

namespace {

const char kColumns[] =
    "`ID`, `LINKID`, `YMD`, `MAXVALUE`, `MINVALUE`, `MAXTIME`, `MINTIME`, `AVGVALUE`, "
    "`SUMVALUE`, `PEAKVALUE`, `VALLEYVALUE`, `CLOCKVALUE`, `CLOCKMETER`, `CURVEVALUE`";
const char kReadColumns[] =
    "`LINKID`, `YMD`, `MAXVALUE`, `MINVALUE`, `MAXTIME`, `MINTIME`, `AVGVALUE`, `SUMVALUE`, "
    "`CURVEVALUE`";

/* 毫秒换成 DateTime 用的纪元秒（向下取整）。 */
qint64 secondsOf(qint64 ms) {
    return ms >= 0 ? ms / 1000 : -((-ms + 999) / 1000);
}

/* ---- RowBinary 编码：整数、浮点小端，DateTime 是 UInt32 纪元秒，String 是变长长度加字节，
 *      Nullable 先一个字节（1 为空，0 有值）。 ---- */

void putUnsigned(QByteArray *out, quint64 value, int bytes) {
    for (int i = 0; i < bytes; ++i) {
        out->append(static_cast<char>((value >> (8 * i)) & 0xFF));
    }
}

void putFloat(QByteArray *out, double value) {
    quint64 bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    putUnsigned(out, bits, 8);
}

void putVarUInt(QByteArray *out, quint64 value) {
    while (value >= 0x80) {
        out->append(static_cast<char>((value & 0x7F) | 0x80));
        value >>= 7;
    }
    out->append(static_cast<char>(value));
}

void putNullableFloat(QByteArray *out, bool has, double value) {
    if (!has || std::isnan(value)) {
        out->append('\x01');
        return;
    }
    out->append('\x00');
    putFloat(out, value);
}

void putNullableTime(QByteArray *out, bool has, qint64 ms) {
    if (!has) {
        out->append('\x01');
        return;
    }
    out->append('\x00');
    putUnsigned(out, static_cast<quint64>(secondsOf(ms)), 4);
}

void putNullableBytes(QByteArray *out, bool has, const QByteArray &bytes) {
    if (!has) {
        out->append('\x01');
        return;
    }
    out->append('\x00');
    putVarUInt(out, static_cast<quint64>(bytes.size()));
    out->append(bytes);
}

/* 一行，列顺序同 kColumns。ID 写登记号，与关系库后端相同。 */
void putRow(QByteArray *out, const SegmentRow &row) {
    putUnsigned(out, static_cast<quint64>(row.LINKID), 8);
    putUnsigned(out, static_cast<quint64>(row.LINKID), 8);
    putUnsigned(out, static_cast<quint64>(secondsOf(row.YMD)), 4);
    putNullableFloat(out, row.hasStats, row.MAXVALUE);
    putNullableFloat(out, row.hasStats, row.MINVALUE);
    putNullableTime(out, row.hasStats, row.MAXTIME);
    putNullableTime(out, row.hasStats, row.MINTIME);
    putNullableFloat(out, row.hasStats, row.AVGVALUE);
    putNullableFloat(out, row.hasStats, row.SUMVALUE);
    putNullableFloat(out, row.hasStats, row.MAXVALUE);
    putNullableFloat(out, row.hasStats, row.MINVALUE);
    putNullableBytes(out, row.hasClock, row.CLOCKVALUE);
    putNullableBytes(out, row.hasMeter, row.CLOCKMETER);
    putNullableBytes(out, row.hasCurve, row.CURVEVALUE);
}

/* ---- RowBinary 解码：按 kReadColumns 的顺序。数据不够一行时返回 0（等下一批），格式错返回 -1。 ---- */

class Cursor {
public:
    Cursor(const char *data, int size)
        : m_data(data), m_size(size), m_at(0), m_short(false), m_bad(false) {}

    quint64 takeUnsigned(int bytes) {
        if (!need(bytes)) {
            return 0;
        }
        quint64 value = 0;
        for (int i = 0; i < bytes; ++i) {
            value |= static_cast<quint64>(static_cast<unsigned char>(m_data[m_at + i])) << (8 * i);
        }
        m_at += bytes;
        return value;
    }

    double takeFloat() {
        const quint64 bits = takeUnsigned(8);
        double value = 0;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    }

    /* Nullable 的标志：真为有值。 */
    bool takePresent() { return takeUnsigned(1) == 0; }

    bool takeBytes(QByteArray *out) {
        quint64 length = 0;
        int shift = 0;
        for (;;) {
            if (!need(1)) {
                return false;
            }
            const unsigned char byte = static_cast<unsigned char>(m_data[m_at++]);
            length |= static_cast<quint64>(byte & 0x7F) << shift;
            if ((byte & 0x80) == 0) {
                break;
            }
            shift += 7;
            if (shift > 56) {
                m_bad = true;
                return false;
            }
        }
        if (length > static_cast<quint64>(0x7FFFFFFF)) {
            m_bad = true;
            return false;
        }
        if (!need(static_cast<int>(length))) {
            return false;
        }
        *out = QByteArray(m_data + m_at, static_cast<int>(length));
        m_at += static_cast<int>(length);
        return true;
    }

    bool isShort() const { return m_short; }
    bool isBad() const { return m_bad; }
    int position() const { return m_at; }

private:
    bool need(int bytes) {
        if (m_short || m_size - m_at < bytes) {
            m_short = true;
            return false;
        }
        return true;
    }

    const char *m_data;
    int m_size;
    int m_at;
    bool m_short;
    bool m_bad;
};

int takeRow(const char *data, int size, SegmentRow *row) {
    Cursor cursor(data, size);
    *row = SegmentRow();
    row->LINKID = static_cast<qint64>(cursor.takeUnsigned(8));
    row->YMD = static_cast<qint64>(cursor.takeUnsigned(4)) * 1000;
    const bool hasMax = cursor.takePresent();
    const double maxValue = hasMax ? cursor.takeFloat() : 0.0;
    const bool hasMin = cursor.takePresent();
    const double minValue = hasMin ? cursor.takeFloat() : 0.0;
    const bool hasMaxTime = cursor.takePresent();
    const qint64 maxTime = hasMaxTime ? static_cast<qint64>(cursor.takeUnsigned(4)) * 1000 : 0;
    const bool hasMinTime = cursor.takePresent();
    const qint64 minTime = hasMinTime ? static_cast<qint64>(cursor.takeUnsigned(4)) * 1000 : 0;
    const bool hasAvg = cursor.takePresent();
    const double avgValue = hasAvg ? cursor.takeFloat() : 0.0;
    const bool hasSum = cursor.takePresent();
    const double sumValue = hasSum ? cursor.takeFloat() : 0.0;
    row->hasCurve = cursor.takePresent();
    if (row->hasCurve) {
        cursor.takeBytes(&row->CURVEVALUE);
    }
    if (cursor.isBad()) {
        return -1;
    }
    if (cursor.isShort()) {
        return 0;
    }
    /* 与关系库后端相同：MAXVALUE 有值就算有统计，其余空的按 0。 */
    row->hasStats = hasMax;
    row->MAXVALUE = maxValue;
    row->MINVALUE = minValue;
    row->MAXTIME = maxTime;
    row->MINTIME = minTime;
    row->AVGVALUE = avgValue;
    row->SUMVALUE = sumValue;
    return cursor.position();
}

/* 边收边解：每解出完整的一行就换成段交给接收方。 */
class RowDecoder : public ClickHouseBodySink {
public:
    RowDecoder(int storeMode, SegmentSink *sink)
        : m_storeMode(storeMode)
        , m_sink(sink)
        , m_stopped(false)
    {
    }

    bool onData(const char *data, int size) override {
        m_pending.append(data, size);
        int at = 0;
        while (at < m_pending.size()) {
            SegmentRow row;
            const int used = takeRow(m_pending.constData() + at, m_pending.size() - at, &row);
            if (used < 0) {
                m_error = QStringLiteral("ClickHouse 返回的行格式不对");
                return false;
            }
            if (used == 0) {
                break;
            }
            at += used;
            Segment segment;
            if (!segmentFromRow(row, m_storeMode, &segment, &m_error)) {
                return false;
            }
            if (!m_sink->onSegment(segment)) {
                m_stopped = true;
                return false;
            }
        }
        m_pending.remove(0, at);
        return true;
    }

    /* 接收方叫停了：后面的不用再读。 */
    bool stopped() const { return m_stopped; }

    /* 收完之后：不能还剩半行。 */
    bool finish(QString *error) const {
        if (!m_error.isEmpty()) {
            if (error != nullptr) {
                *error = m_error;
            }
            return false;
        }
        if (!m_stopped && !m_pending.isEmpty()) {
            if (error != nullptr) {
                *error = QStringLiteral("ClickHouse 返回的数据末尾不完整");
            }
            return false;
        }
        return true;
    }

private:
    int m_storeMode;
    SegmentSink *m_sink;
    bool m_stopped;
    QByteArray m_pending;
    QString m_error;
};

/* 不要响应体（ALTER 这类语句）。 */
class DiscardSink : public ClickHouseBodySink {
public:
    bool onData(const char *, int) override { return true; }
};

/* 收集成段列表。 */
class ListSink : public SegmentSink {
public:
    explicit ListSink(QList<Segment> *out) : m_out(out) {}
    bool onSegment(const Segment &segment) override {
        m_out->append(segment);
        return true;
    }

private:
    QList<Segment> *m_out;
};

QString idList(const QList<qint64> &ids) {
    QStringList parts;
    for (int i = 0; i < ids.size(); ++i) {
        parts << QString::number(ids.at(i));
    }
    return parts.join(QStringLiteral(", "));
}

} // namespace

ClickHouseBackend::ClickHouseBackend(const HistoryStoreConfig &config, const QString &password,
                                     const LinkSource &links)
    : m_port(8123)
    , m_database(config.database)
    , m_user(config.user)
    , m_password(password)
    , m_timeoutMs(config.timeoutMs > 0 ? config.timeoutMs : 30000)
    , m_links(links)
{
    const QUrl url(config.url);
    m_host = url.host();
    m_port = static_cast<quint16>(url.port(8123));
}

ClickHouseEndpoint ClickHouseBackend::endpoint() const {
    ClickHouseEndpoint endpoint;
    endpoint.host = m_host;
    endpoint.port = m_port;
    endpoint.database = m_database;
    endpoint.user = m_user;
    endpoint.password = m_password;
    endpoint.timeoutMs = m_timeoutMs;
    return endpoint;
}

bool ClickHouseBackend::checkUrl(const QString &url, QString *error) {
    const QUrl parsed(url);
    if (!parsed.isValid() || parsed.scheme() != QLatin1String("http") || parsed.host().isEmpty()) {
        if (error != nullptr) {
            *error = QStringLiteral("ClickHouse 地址要写成 http://<主机>:<端口>：%1").arg(url);
        }
        return false;
    }
    if (!parsed.path().isEmpty() && parsed.path() != QLatin1String("/")) {
        if (error != nullptr) {
            *error = QStringLiteral("ClickHouse 地址不带路径：%1").arg(url);
        }
        return false;
    }
    return true;
}

bool ClickHouseBackend::writeSegment(const Segment &segment, QString *error) {
    QList<Segment> one;
    one.append(segment);
    return writeSegments(one, error);
}

bool ClickHouseBackend::writeSegments(const QList<Segment> &segments, QString *error) {
    if (segments.isEmpty()) {
        return true;
    }
    /* 整批先换算，有一段不合法就整批不发。 */
    QByteArray body;
    for (int i = 0; i < segments.size(); ++i) {
        SegmentRow row;
        if (!rowFromSegment(segments.at(i), &row, error)) {
            return false;
        }
        putRow(&body, row);
    }
    const ClickHouseEndpoint endpoint = this->endpoint();
    QByteArray response;
    return clickHousePost(endpoint,
                          QStringLiteral("INSERT INTO `HTDAYSTORE_DATA` (%1) FORMAT RowBinary")
                              .arg(QString::fromLatin1(kColumns)),
                          body, &response, error);
}

bool ClickHouseBackend::readSegments(qint64 linkId, int storeMode, qint64 fromMs, qint64 toMs,
                                     QList<Segment> *out, QString *error) {
    if (out == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("段列表输出指针为空");
        }
        return false;
    }
    out->clear();
    QList<qint64> one;
    one.append(linkId);
    ListSink sink(out);
    return streamSegments(one, storeMode, fromMs, toMs, &sink, error);
}

bool ClickHouseBackend::streamSegments(const QList<qint64> &linkIds, int storeMode, qint64 fromMs,
                                       qint64 toMs, SegmentSink *sink, QString *error) {
    /* 与关系库后端相同的范围：段起点不早于 fromMs 所在段的起点、早于 toMs。 */
    const qint64 low = secondsOf(segmentStartOf(storeMode, fromMs));
    const qint64 high = secondsOf(toMs - 1);
    const ClickHouseEndpoint endpoint = this->endpoint();
    const int perQuery = kLinksPerQuery;
    for (int first = 0; first < linkIds.size(); first += perQuery) {
        const QString sql = QStringLiteral(
            "SELECT %1 FROM `HTDAYSTORE_DATA` FINAL WHERE `LINKID` IN (%2) "
            "AND `YMD` >= toDateTime(%3) AND `YMD` <= toDateTime(%4) "
            "ORDER BY `LINKID`, `YMD` FORMAT RowBinary")
            .arg(QString::fromLatin1(kReadColumns), idList(linkIds.mid(first, perQuery)))
            .arg(low)
            .arg(high);
        RowDecoder decoder(storeMode, sink);
        if (!clickHousePost(endpoint, sql, QByteArray(), QList<QPair<QString, QString> >(),
                            &decoder, error)) {
            return false;
        }
        if (!decoder.finish(error)) {
            return false;
        }
        if (decoder.stopped()) {
            return true;
        }
    }
    return true;
}

bool ClickHouseBackend::purgeBefore(int storeMode, qint64 cutoffMs, qint64 *deleted,
                                    QString *error) {
    if (deleted != nullptr) {
        *deleted = 0;
    }
    QList<qint64> ids;
    QString linkError;
    if (!m_links || !m_links(storeMode, &ids, &linkError)) {
        if (error != nullptr) {
            *error = linkError.isEmpty() ? QStringLiteral("不知道哪些登记是这种存储方式，没有清理")
                                         : linkError;
        }
        return false;
    }
    /* 段结束不晚于 cutoffMs 的段：起点不晚于 cutoffMs - 段长。 */
    const qint64 threshold = secondsOf(cutoffMs - segmentLengthMs(storeMode));
    const ClickHouseEndpoint endpoint = this->endpoint();
    QList<QPair<QString, QString> > waitForDelete;
    waitForDelete.append(qMakePair(QStringLiteral("mutations_sync"), QStringLiteral("1")));
    const int perQuery = kLinksPerQuery;
    for (int first = 0; first < ids.size(); first += perQuery) {
        const QString where = QStringLiteral("`LINKID` IN (%1) AND `YMD` <= toDateTime(%2)")
                                  .arg(idList(ids.mid(first, perQuery)))
                                  .arg(threshold);
        QByteArray counted;
        if (!clickHousePost(endpoint,
                            QStringLiteral("SELECT count() FROM `HTDAYSTORE_DATA` FINAL WHERE %1 "
                                           "FORMAT TabSeparated")
                                .arg(where),
                            QByteArray(), &counted, error)) {
            return false;
        }
        bool ok = false;
        const qint64 rows = counted.trimmed().toLongLong(&ok);
        if (!ok) {
            if (error != nullptr) {
                *error = QStringLiteral("ClickHouse 返回的计数不对");
            }
            return false;
        }
        if (rows == 0) {
            continue;
        }
        DiscardSink discard;
        if (!clickHousePost(endpoint,
                            QStringLiteral("ALTER TABLE `HTDAYSTORE_DATA` DELETE WHERE %1").arg(where),
                            QByteArray(), waitForDelete, &discard, error)) {
            return false;
        }
        if (deleted != nullptr) {
            *deleted += rows;
        }
    }
    return true;
}

bool ClickHouseBackend::reconnect(QString *error) {
    return execute(QStringLiteral("SELECT 1"), error);
}

QString ClickHouseBackend::backendName() const {
    return QStringLiteral("clickhouse");
}

bool ClickHouseBackend::execute(const QString &sql, QString *error) {
    const ClickHouseEndpoint endpoint = this->endpoint();
    QByteArray response;
    return clickHousePost(endpoint, sql, QByteArray(), &response, error);
}

} // namespace hisstore
} // namespace arp
