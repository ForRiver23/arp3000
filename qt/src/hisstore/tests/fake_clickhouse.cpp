#include "fake_clickhouse.h"

#include <QElapsedTimer>
#include <QHostAddress>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QSet>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>
#include <QUrlQuery>

namespace arp {
namespace hisstore {

namespace {

const int kWaitMs = 5000;
// 响应分块很小，后端要能边收边解、跨块拼行。
const int kChunkBytes = 7;

/* 按 RowBinary 规范读一行里的各列，原样留下各列的字节。 */
class Reader {
public:
    explicit Reader(const QByteArray &data) : m_data(data), m_at(0), m_ok(true) {}

    bool atEnd() const { return m_at >= m_data.size(); }
    bool ok() const { return m_ok; }

    quint64 fixed(int bytes, QByteArray *raw = nullptr) {
        if (m_data.size() - m_at < bytes) {
            m_ok = false;
            return 0;
        }
        quint64 value = 0;
        for (int i = 0; i < bytes; ++i) {
            value |= static_cast<quint64>(static_cast<unsigned char>(m_data.at(m_at + i))) << (8 * i);
        }
        if (raw != nullptr) {
            raw->append(m_data.mid(m_at, bytes));
        }
        m_at += bytes;
        return value;
    }

    /* Nullable(固定宽度)：标志字节，有值时再跟 bytes 个字节。 */
    void nullableFixed(int bytes, QByteArray *raw) {
        const quint64 flag = fixed(1, raw);
        if (m_ok && flag == 0) {
            fixed(bytes, raw);
        }
    }

    /* Nullable(String)：标志字节，有值时跟变长长度和字节。 */
    void nullableString(QByteArray *raw) {
        const quint64 flag = fixed(1, raw);
        if (!m_ok || flag != 0) {
            return;
        }
        quint64 length = 0;
        int shift = 0;
        for (;;) {
            const quint64 byte = fixed(1, raw);
            if (!m_ok) {
                return;
            }
            length |= (byte & 0x7F) << shift;
            if ((byte & 0x80) == 0) {
                break;
            }
            shift += 7;
        }
        if (static_cast<quint64>(m_data.size() - m_at) < length) {
            m_ok = false;
            return;
        }
        raw->append(m_data.mid(m_at, static_cast<int>(length)));
        m_at += static_cast<int>(length);
    }

private:
    const QByteArray &m_data;
    int m_at;
    bool m_ok;
};

void putFixed(QByteArray *out, quint64 value, int bytes) {
    for (int i = 0; i < bytes; ++i) {
        out->append(static_cast<char>((value >> (8 * i)) & 0xFF));
    }
}

QByteArray response(int status, const QByteArray &body) {
    QByteArray out = "HTTP/1.1 " + QByteArray::number(status)
        + (status == 200 ? " OK\r\n" : " Bad Request\r\n");
    out += "Content-Type: application/octet-stream\r\nConnection: close\r\n";
    out += "Transfer-Encoding: chunked\r\n\r\n";
    for (int at = 0; at < body.size(); at += kChunkBytes) {
        const QByteArray piece = body.mid(at, kChunkBytes);
        out += QByteArray::number(piece.size(), 16) + "\r\n" + piece + "\r\n";
    }
    out += "0\r\n\r\n";
    return out;
}

QSet<qint64> idsIn(const QString &query) {
    QSet<qint64> ids;
    const QRegularExpressionMatch match =
        QRegularExpression(QStringLiteral("IN \\(([0-9, ]+)\\)")).match(query);
    if (match.hasMatch()) {
        const QStringList parts = match.captured(1).split(QLatin1Char(','));
        for (int i = 0; i < parts.size(); ++i) {
            ids.insert(parts.at(i).trimmed().toLongLong());
        }
    }
    return ids;
}

/* 语句里的 toDateTime(秒)，按出现顺序。 */
QList<quint32> timesIn(const QString &query) {
    QList<quint32> times;
    QRegularExpressionMatchIterator it =
        QRegularExpression(QStringLiteral("toDateTime\\((\\d+)\\)")).globalMatch(query);
    while (it.hasNext()) {
        times.append(static_cast<quint32>(it.next().captured(1).toULongLong()));
    }
    return times;
}

} // namespace

FakeClickHouse::FakeClickHouse()
    : m_stop(false)
    , m_port(0)
    , m_requests(0)
    , m_inserts(0)
    , m_withUser(0)
{
}

FakeClickHouse::~FakeClickHouse() {
    end();
}

quint16 FakeClickHouse::begin() {
    start();
    QElapsedTimer timer;
    timer.start();
    while (m_port.load() == 0 && timer.elapsed() < kWaitMs) {
        QThread::msleep(5);
    }
    const int port = m_port.load();
    return port > 0 ? static_cast<quint16>(port) : 0;
}

void FakeClickHouse::end() {
    m_stop = true;
    wait();
}

int FakeClickHouse::rowCount() {
    QMutexLocker lock(&m_mutex);
    return m_rows.size();
}

void FakeClickHouse::run() {
    QTcpServer server;
    if (!server.listen(QHostAddress::LocalHost, 0)) {
        m_port = -1;
        return;
    }
    m_port = server.serverPort();
    while (!m_stop.load()) {
        if (!server.waitForNewConnection(50)) {
            continue;
        }
        QTcpSocket *socket = server.nextPendingConnection();
        QByteArray request;
        int headEnd = -1;
        while (headEnd < 0 && socket->waitForReadyRead(kWaitMs)) {
            request += socket->readAll();
            headEnd = request.indexOf("\r\n\r\n");
        }
        if (headEnd >= 0) {
            const QByteArray head = request.left(headEnd);
            QByteArray body = request.mid(headEnd + 4);
            const QRegularExpressionMatch length =
                QRegularExpression(QStringLiteral("Content-Length: *(\\d+)"),
                                   QRegularExpression::CaseInsensitiveOption)
                    .match(QString::fromLatin1(head));
            const int expected = length.hasMatch() ? length.captured(1).toInt() : 0;
            while (body.size() < expected && socket->waitForReadyRead(kWaitMs)) {
                body += socket->readAll();
            }
            const QByteArray line = head.left(head.indexOf("\r\n"));
            const QList<QByteArray> parts = line.split(' ');
            const QByteArray target = parts.size() >= 2 ? parts.at(1) : QByteArray("/");
            socket->write(handle(target, head, body));
            while (socket->bytesToWrite() > 0 && socket->waitForBytesWritten(kWaitMs)) {
            }
        }
        socket->disconnectFromHost();
        if (socket->state() != QAbstractSocket::UnconnectedState) {
            socket->waitForDisconnected(kWaitMs);
        }
        delete socket;
    }
}

QByteArray FakeClickHouse::handle(const QByteArray &target, const QByteArray &headers,
                                  const QByteArray &body) {
    m_requests += 1;
    if (headers.toLower().contains("x-clickhouse-user:")) {
        m_withUser += 1;
    }
    const QUrlQuery parameters(QUrl::fromEncoded("http://fake" + target));
    QString query = parameters.queryItemValue(QStringLiteral("query"), QUrl::FullyDecoded);
    if (query.isEmpty()) {
        query = QString::fromUtf8(body).trimmed();
    }
    QMutexLocker lock(&m_mutex);
    if (query.startsWith(QLatin1String("INSERT INTO `HTDAYSTORE_DATA`"))
        && query.endsWith(QLatin1String("FORMAT RowBinary"))) {
        Reader reader(body);
        QList<Row> parsed;
        while (!reader.atEnd() && reader.ok()) {
            Row row;
            reader.fixed(8);  // ID
            row.LINKID = static_cast<qint64>(reader.fixed(8));
            row.YMD = static_cast<quint32>(reader.fixed(4));
            for (int i = 0; i < 2; ++i) {
                reader.nullableFixed(8, &row.readColumns);  // MAXVALUE、MINVALUE
            }
            for (int i = 0; i < 2; ++i) {
                reader.nullableFixed(4, &row.readColumns);  // MAXTIME、MINTIME
            }
            for (int i = 0; i < 2; ++i) {
                reader.nullableFixed(8, &row.readColumns);  // AVGVALUE、SUMVALUE
            }
            QByteArray skipped;
            reader.nullableFixed(8, &skipped);  // PEAKVALUE
            reader.nullableFixed(8, &skipped);  // VALLEYVALUE
            reader.nullableString(&skipped);    // CLOCKVALUE
            reader.nullableString(&skipped);    // CLOCKMETER
            reader.nullableString(&row.readColumns);  // CURVEVALUE
            parsed.append(row);
        }
        if (!reader.ok()) {
            return response(400, "Code: 33. DB::Exception: Cannot read all data in RowBinary format");
        }
        /* 一个数据块：解析全部成功才落表，按排序键覆盖。 */
        for (int i = 0; i < parsed.size(); ++i) {
            m_rows.insert(qMakePair(parsed.at(i).LINKID, parsed.at(i).YMD), parsed.at(i));
        }
        m_inserts += 1;
        return response(200, QByteArray());
    }
    if (query.startsWith(QLatin1String("SELECT `LINKID`"))) {
        const QSet<qint64> ids = idsIn(query);
        const QList<quint32> times = timesIn(query);
        if (times.size() != 2 || !query.contains(QLatin1String(" FINAL "))) {
            return response(400, "Code: 62. DB::Exception: fake server expects FINAL and two bounds");
        }
        QByteArray out;
        for (QMap<QPair<qint64, quint32>, Row>::const_iterator it = m_rows.constBegin();
             it != m_rows.constEnd(); ++it) {
            const Row &row = it.value();
            if (ids.contains(row.LINKID) && row.YMD >= times.at(0) && row.YMD <= times.at(1)) {
                putFixed(&out, static_cast<quint64>(row.LINKID), 8);
                putFixed(&out, row.YMD, 4);
                out += row.readColumns;
            }
        }
        return response(200, out);
    }
    if (query.startsWith(QLatin1String("SELECT count()"))
        || query.startsWith(QLatin1String("ALTER TABLE `HTDAYSTORE_DATA` DELETE"))) {
        const bool remove = query.startsWith(QLatin1String("ALTER"));
        if (remove && parameters.queryItemValue(QStringLiteral("mutations_sync")) != QLatin1String("1")) {
            return response(400, "Code: 62. DB::Exception: fake server wants mutations_sync=1");
        }
        const QSet<qint64> ids = idsIn(query);
        const QList<quint32> times = timesIn(query);
        if (times.size() != 1) {
            return response(400, "Code: 62. DB::Exception: fake server expects one bound");
        }
        int count = 0;
        QMap<QPair<qint64, quint32>, Row>::iterator it = m_rows.begin();
        while (it != m_rows.end()) {
            if (ids.contains(it.value().LINKID) && it.value().YMD <= times.at(0)) {
                ++count;
                if (remove) {
                    it = m_rows.erase(it);
                    continue;
                }
            }
            ++it;
        }
        return response(200, remove ? QByteArray() : QByteArray::number(count) + "\n");
    }
    if (query == QLatin1String("SELECT 1")) {
        return response(200, "1\n");
    }
    if (query.startsWith(QLatin1String("CREATE")) || query.startsWith(QLatin1String("DROP"))) {
        return response(200, QByteArray());
    }
    return response(400, "Code: 62. DB::Exception: fake server does not know this query");
}

} // namespace hisstore
} // namespace arp
