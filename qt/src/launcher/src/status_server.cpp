#include "arp/launcher/status_server.h"

#include <QByteArray>
#include <QElapsedTimer>
#include <QLocalServer>
#include <QLocalSocket>

#include "arp/launcher/launcher.h"

namespace arp {
namespace launcher {
namespace {

// 协议版本 2：每行带进程号。版本 1 没有进程号字段，读取时补一个 "-"，统一成版本 2 的字段。
const char kProtocolHeader[] = "arp_launcher_status 2";
const char kProtocolHeaderV1[] = "arp_launcher_status 1";
const char kProtocolEnd[] = "end";
const int kMaxStatusBytes = 1024 * 1024;

void setError(QString *error, const QString &text) {
    if (error != nullptr) {
        *error = text;
    }
}

}  // namespace

StatusServer::StatusServer(const Launcher *source, QObject *parent)
    : QObject(parent), m_source(source), m_server(new QLocalServer(this)) {
    connect(m_server, &QLocalServer::newConnection, this, &StatusServer::onConnection);
}

bool StatusServer::listen(const QString &name, QString *error) {
    if (name.isEmpty()) {
        setError(error, QStringLiteral("状态套接字名为空"));
        return false;
    }
    // 先用短超时客户端探测是否已有活跃实例在监听，防止误删正在运行实例的 Unix 域套接字或同管道双监听。
    {
        QLocalSocket probe;
        probe.connectToServer(name);
        if (probe.state() == QLocalSocket::ConnectedState || probe.waitForConnected(150)) {
            probe.disconnectFromServer();
            setError(error, QStringLiteral("状态套接字 %1 已被运行中的实例占用").arg(name));
            return false;
        }
    }
    if (!m_server->listen(name)) {
        // 无活跃监听者但首次监听失败（上次异常退出残留的死套接字文件）：清理后再试一次。
        QLocalServer::removeServer(name);
        if (!m_server->listen(name)) {
            setError(error, m_server->errorString());
            return false;
        }
    }
    return true;
}

void StatusServer::close() { m_server->close(); }

void StatusServer::onConnection() {
    while (m_server->hasPendingConnections()) {
        QLocalSocket *socket = m_server->nextPendingConnection();
        if (socket == nullptr) {
            continue;
        }
        connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
        QStringList out;
        out << QLatin1String(kProtocolHeader);
        if (m_source != nullptr) {
            out << m_source->statusLines();
        }
        out << QLatin1String(kProtocolEnd);
        socket->write((out.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8());
        // disconnectFromServer 会等缓冲区写完再关闭，若同步断开也确保排入 deleteLater 不泄漏。
        socket->disconnectFromServer();
        if (socket->state() == QLocalSocket::UnconnectedState) {
            socket->deleteLater();
        }
    }
}

bool readStatus(const QString &name, int timeoutMs, QStringList *lines, QString *error) {
    if (lines == nullptr) {
        setError(error, QStringLiteral("状态输出指针为空"));
        return false;
    }
    const int totalTimeoutMs = timeoutMs > 0 ? timeoutMs : 3000;
    QElapsedTimer clock;
    clock.start();
    QLocalSocket socket;
    socket.connectToServer(name);
    if (!socket.waitForConnected(totalTimeoutMs)) {
        setError(error, socket.errorString());
        return false;
    }
    QByteArray data;
    for (;;) {
        const qint64 left = static_cast<qint64>(totalTimeoutMs) - clock.elapsed();
        if (left <= 0 || !socket.waitForReadyRead(static_cast<int>(left))) {
            break;
        }
        data += socket.read(kMaxStatusBytes - data.size() + 1);
        if (data.size() > kMaxStatusBytes) {
            setError(error, QStringLiteral("状态快照超过大小上限"));
            return false;
        }
    }
    if (socket.bytesAvailable() > 0) {
        data += socket.read(kMaxStatusBytes - data.size() + 1);
        if (data.size() > kMaxStatusBytes) {
            setError(error, QStringLiteral("状态快照超过大小上限"));
            return false;
        }
    }

    const QStringList all = QString::fromUtf8(data).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    const bool v1 = !all.isEmpty() && all.first() == QLatin1String(kProtocolHeaderV1);
    if (all.isEmpty() || (!v1 && all.first() != QLatin1String(kProtocolHeader))) {
        setError(error, QStringLiteral("状态服务的协议头不对"));
        return false;
    }
    if (all.last() != QLatin1String(kProtocolEnd)) {
        setError(error, QStringLiteral("状态快照不完整，缺少 end"));
        return false;
    }
    lines->clear();
    for (int i = 1; i < all.size() - 1; ++i) {
        QString line = all.at(i);
        if (v1) {
            // 版本 1 的行是 name state restarts uptime last_exit reason，在 state 后面补 pid。
            QStringList fields = line.split(QLatin1Char('\t'));
            if (fields.size() == 6) {
                fields.insert(2, QStringLiteral("-"));
                line = fields.join(QStringLiteral("\t"));
            }
        }
        lines->append(line);
    }
    return true;
}

}  // namespace launcher
}  // namespace arp
