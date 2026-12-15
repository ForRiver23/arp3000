#include "clickhouse_http.h"

#include <QElapsedTimer>
#include <QNetworkProxy>
#include <QTcpSocket>
#include <QUrl>

namespace arp {
namespace hisstore {

namespace {

const int kReadBlock = 64 * 1024;
const int kMaxErrorBytes = 64 * 1024;
const int kMaxHeaderBytes = 64 * 1024;
const int kMaxChunkLineBytes = 1024;

QString scrubPassword(QString text, const QString &password) {
    if (!password.isEmpty()) {
        text.replace(password, QStringLiteral("***"));
    }
    return text;
}

void setError(QString *error, const QString &text, const QString &password = QString()) {
    if (error != nullptr) {
        *error = scrubPassword(text, password);
    }
}

bool hasHeaderControl(const QString &text) {
    for (int i = 0; i < text.size(); ++i) {
        const ushort ch = text.at(i).unicode();
        if (ch == '\r' || ch == '\n' || ch == '\0') {
            return true;
        }
    }
    return false;
}

/*
 * HTTP/1.1 响应的解析：状态行与头部，然后按 Transfer-Encoding: chunked、Content-Length 或读到连接关闭
 * 交出响应体。200 的响应体交给接收方，其他状态的响应体是 ClickHouse 的错误文字，留下来报给调用方。
 */
class ResponseReader {
public:
    explicit ResponseReader(ClickHouseBodySink *sink)
        : m_sink(sink)
        , m_state(Head)
        , m_status(0)
        , m_chunked(false)
        , m_hasLength(false)
        , m_remaining(0)
        , m_stopped(false)
    {
    }

    /* 喂入收到的字节。格式错时写 error 并返回假。 */
    bool feed(const QByteArray &bytes, QString *error) {
        m_pending.append(bytes);
        for (;;) {
            if (m_stopped || m_state == Done) {
                return true;
            }
            if (m_state == Head) {
                const int end = m_pending.indexOf("\r\n\r\n");
                if (end < 0) {
                    if (m_pending.size() > kMaxHeaderBytes) {
                        setError(error, QStringLiteral("ClickHouse 的响应头过长"));
                        return false;
                    }
                    return true;
                }
                if (end > kMaxHeaderBytes) {
                    setError(error, QStringLiteral("ClickHouse 的响应头过长"));
                    return false;
                }
                if (!parseHead(m_pending.left(end), error)) {
                    return false;
                }
                m_pending.remove(0, end + 4);
                m_state = m_chunked ? ChunkSize : Body;
                if (!m_chunked && m_hasLength && m_remaining == 0) {
                    m_state = Done;
                }
                continue;
            }
            if (m_state == Body) {
                if (m_pending.isEmpty()) {
                    return true;
                }
                int take = m_pending.size();
                if (m_hasLength && take > m_remaining) {
                    take = static_cast<int>(m_remaining);
                }
                deliver(m_pending.constData(), take);
                m_pending.remove(0, take);
                if (m_hasLength) {
                    m_remaining -= take;
                    if (m_remaining == 0) {
                        m_state = Done;
                    }
                }
                continue;
            }
            if (m_state == ChunkSize) {
                const int end = m_pending.indexOf("\r\n");
                if (end < 0) {
                    if (m_pending.size() > kMaxChunkLineBytes) {
                        setError(error, QStringLiteral("ClickHouse 的响应分块头过长"));
                        return false;
                    }
                    return true;
                }
                if (end > kMaxChunkLineBytes) {
                    setError(error, QStringLiteral("ClickHouse 的响应分块头过长"));
                    return false;
                }
                QByteArray line = m_pending.left(end);
                m_pending.remove(0, end + 2);
                const int extension = line.indexOf(';');
                if (extension >= 0) {
                    line.truncate(extension);
                }
                bool ok = false;
                m_remaining = line.trimmed().toLongLong(&ok, 16);
                if (!ok || m_remaining < 0) {
                    setError(error, QStringLiteral("ClickHouse 的响应分块长度不对"));
                    return false;
                }
                m_state = m_remaining == 0 ? Done : ChunkData;
                continue;
            }
            if (m_state == ChunkData) {
                if (m_pending.isEmpty()) {
                    return true;
                }
                const int take = static_cast<int>(qMin<qint64>(m_remaining, m_pending.size()));
                deliver(m_pending.constData(), take);
                m_pending.remove(0, take);
                m_remaining -= take;
                if (m_remaining == 0) {
                    m_state = ChunkEnd;
                }
                continue;
            }
            /* ChunkEnd：每块数据后面的 CRLF。 */
            if (m_pending.size() < 2) {
                return true;
            }
            if (!m_pending.startsWith("\r\n")) {
                setError(error, QStringLiteral("ClickHouse 的响应分块格式不对"));
                return false;
            }
            m_pending.remove(0, 2);
            m_state = ChunkSize;
        }
    }

    /* 连接关闭之后：响应要完整（读到连接关闭的响应体本来就以关闭为结束）。 */
    bool complete() const {
        return m_stopped || m_state == Done || (m_state == Body && !m_hasLength);
    }

    bool done() const { return m_state == Done; }
    bool stopped() const { return m_stopped; }
    int status() const { return m_status; }
    const QByteArray &errorBody() const { return m_errorBody; }

private:
    enum State { Head, Body, ChunkSize, ChunkData, ChunkEnd, Done };

    bool parseHead(const QByteArray &head, QString *error) {
        const QList<QByteArray> lines = head.split('\n');
        const QList<QByteArray> status = lines.at(0).trimmed().split(' ');
        bool ok = false;
        m_status = status.size() >= 2 ? status.at(1).toInt(&ok) : 0;
        if (!ok || !status.at(0).startsWith("HTTP/")) {
            setError(error, QStringLiteral("ClickHouse 的响应不是 HTTP"));
            return false;
        }
        for (int i = 1; i < lines.size(); ++i) {
            const QByteArray line = lines.at(i).trimmed();
            const int colon = line.indexOf(':');
            if (colon <= 0) {
                continue;
            }
            const QByteArray name = line.left(colon).trimmed().toLower();
            const QByteArray value = line.mid(colon + 1).trimmed();
            if (name == "transfer-encoding" && value.toLower().contains("chunked")) {
                m_chunked = true;
            } else if (name == "content-length") {
                const qint64 length = value.toLongLong(&ok);
                if (!ok || length < 0 || (m_hasLength && m_remaining != length)) {
                    setError(error, QStringLiteral("ClickHouse 的响应长度不对"));
                    return false;
                }
                m_remaining = length;
                m_hasLength = true;
            }
        }
        return true;
    }

    void deliver(const char *data, int size) {
        if (size <= 0) {
            return;
        }
        if (m_status != 200) {
            if (m_errorBody.size() < kMaxErrorBytes) {
                m_errorBody.append(data, qMin(size, kMaxErrorBytes - m_errorBody.size()));
            }
            return;
        }
        if (m_sink != nullptr && !m_sink->onData(data, size)) {
            m_stopped = true;
        }
    }

    ClickHouseBodySink *m_sink;
    State m_state;
    int m_status;
    bool m_chunked;
    bool m_hasLength;
    qint64 m_remaining;
    bool m_stopped;
    QByteArray m_pending;
    QByteArray m_errorBody;
};

/* 把整个响应体收下。 */
class BufferSink : public ClickHouseBodySink {
public:
    explicit BufferSink(QByteArray *out) : m_out(out) {}
    bool onData(const char *data, int size) override {
        m_out->append(data, size);
        return true;
    }

private:
    QByteArray *m_out;
};

QByteArray parameter(const char *name, const QString &value) {
    return QByteArray(name) + '=' + QUrl::toPercentEncoding(value);
}

QByteArray requestOf(const ClickHouseEndpoint &endpoint, const QString &query,
                     const QByteArray &body, const QList<QPair<QString, QString> > &settings) {
    // 无独立二进制负载（SELECT / ALTER DELETE / CREATE TABLE）时把 SQL 放进 POST 请求体，
    // 避免 500 个 LINKID 的长 IN 列表拼在 URL 查询串触发代理或服务端 HTTP 414。
    const bool queryInBody = body.isEmpty();
    const QByteArray payload = queryInBody ? query.toUtf8() : body;
    QList<QByteArray> queryParts;
    if (!queryInBody) {
        queryParts.append(parameter("query", query));
    }
    if (!endpoint.database.isEmpty()) {
        queryParts.append(parameter("database", endpoint.database));
    }
    for (int i = 0; i < settings.size(); ++i) {
        queryParts.append(QUrl::toPercentEncoding(settings.at(i).first) + '='
                          + QUrl::toPercentEncoding(settings.at(i).second));
    }
    QByteArray target = "/";
    if (!queryParts.isEmpty()) {
        target += '?' + queryParts.join('&');
    }
    QByteArray request = "POST " + target + " HTTP/1.1\r\n";
    request += "Host: " + endpoint.host.toUtf8() + ':' + QByteArray::number(endpoint.port) + "\r\n";
    request += "Connection: close\r\n";
    request += queryInBody ? "Content-Type: text/plain; charset=utf-8\r\n"
                           : "Content-Type: application/octet-stream\r\n";
    request += "Content-Length: " + QByteArray::number(payload.size()) + "\r\n";
    if (!endpoint.user.isEmpty()) {
        request += "X-ClickHouse-User: " + endpoint.user.toUtf8() + "\r\n";
    }
    if (!endpoint.password.isEmpty()) {
        request += "X-ClickHouse-Key: " + endpoint.password.toUtf8() + "\r\n";
    }
    request += "\r\n";
    request += payload;
    return request;
}

int remainingMs(const QElapsedTimer &clock, int totalTimeoutMs) {
    const qint64 left = static_cast<qint64>(totalTimeoutMs) - clock.elapsed();
    return left > 0 ? static_cast<int>(left) : 0;
}

} // namespace

ClickHouseEndpoint::ClickHouseEndpoint()
    : port(8123)
    , timeoutMs(30000)
{
}

ClickHouseBodySink::~ClickHouseBodySink() {}

bool clickHousePost(const ClickHouseEndpoint &endpoint, const QString &query,
                    const QByteArray &body, const QList<QPair<QString, QString> > &settings,
                    ClickHouseBodySink *sink, QString *error) {
    if (hasHeaderControl(endpoint.host) || hasHeaderControl(endpoint.user)
        || hasHeaderControl(endpoint.password)) {
        setError(error, QStringLiteral("ClickHouse 连接参数包含非法的换行或空字符"),
                 endpoint.password);
        return false;
    }
    const int totalTimeoutMs = endpoint.timeoutMs > 0 ? endpoint.timeoutMs : 30000;
    QElapsedTimer clock;
    clock.start();
    const QString where = QStringLiteral("%1:%2").arg(endpoint.host).arg(endpoint.port);
    QTcpSocket socket;
    socket.setProxy(QNetworkProxy::NoProxy);
    socket.connectToHost(endpoint.host, endpoint.port);
    if (!socket.waitForConnected(totalTimeoutMs)) {
        setError(error, QStringLiteral("连不上 ClickHouse %1：%2").arg(where, socket.errorString()),
                 endpoint.password);
        return false;
    }
    socket.write(requestOf(endpoint, query, body, settings));
    while (socket.bytesToWrite() > 0) {
        const int left = remainingMs(clock, totalTimeoutMs);
        if (left <= 0 || !socket.waitForBytesWritten(left)) {
            setError(error,
                     QStringLiteral("向 ClickHouse %1 发送请求失败：%2").arg(where, socket.errorString()),
                     endpoint.password);
            return false;
        }
    }
    ResponseReader reader(sink);
    while (!reader.done() && !reader.stopped()) {
        if (socket.bytesAvailable() > 0) {
            QString feedError;
            if (!reader.feed(socket.read(kReadBlock), &feedError)) {
                socket.abort();
                setError(error, feedError, endpoint.password);
                return false;
            }
            continue;
        }
        if (socket.state() == QAbstractSocket::UnconnectedState) {
            break;
        }
        const int left = remainingMs(clock, totalTimeoutMs);
        if (left <= 0 || (!socket.waitForReadyRead(left) && socket.bytesAvailable() == 0)) {
            if (left > 0
                && (socket.error() == QAbstractSocket::RemoteHostClosedError
                    || socket.state() == QAbstractSocket::UnconnectedState)) {
                break;
            }
            socket.abort();
            setError(error, QStringLiteral("等 ClickHouse %1 的响应超时").arg(where),
                     endpoint.password);
            return false;
        }
    }
    socket.abort();
    if (!reader.complete()) {
        setError(error, QStringLiteral("ClickHouse %1 的响应不完整").arg(where),
                 endpoint.password);
        return false;
    }
    if (reader.status() != 200) {
        const QString text = QString::fromUtf8(reader.errorBody()).trimmed();
        setError(error,
                 text.isEmpty()
                     ? QStringLiteral("ClickHouse %1 返回 HTTP %2").arg(where).arg(reader.status())
                     : QStringLiteral("ClickHouse：%1").arg(text),
                 endpoint.password);
        return false;
    }
    return true;
}

bool clickHousePost(const ClickHouseEndpoint &endpoint, const QString &query,
                    const QByteArray &body, QByteArray *response, QString *error) {
    if (response == nullptr) {
        setError(error, QStringLiteral("响应输出指针为空"), endpoint.password);
        return false;
    }
    response->clear();
    BufferSink sink(response);
    return clickHousePost(endpoint, query, body, QList<QPair<QString, QString> >(), &sink, error);
}

} // namespace hisstore
} // namespace arp
