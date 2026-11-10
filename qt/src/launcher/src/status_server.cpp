#include "arp/launcher/status_server.h"

#include <QByteArray>
#include <QLocalServer>
#include <QLocalSocket>

#include "arp/launcher/launcher.h"

namespace arp {
namespace launcher {
namespace {

const char kProtocolHeader[] = "arp_launcher_status 1";
const char kProtocolEnd[] = "end";

}  // namespace

StatusServer::StatusServer(const Launcher *source, QObject *parent)
    : QObject(parent), m_source(source), m_server(new QLocalServer(this)) {
    connect(m_server, &QLocalServer::newConnection, this, &StatusServer::onConnection);
}

bool StatusServer::listen(const QString &name, QString *error) {
    // 清掉上次异常退出留下的同名套接字（Unix 域套接字的文件会残留）。
    QLocalServer::removeServer(name);
    if (!m_server->listen(name)) {
        *error = m_server->errorString();
        return false;
    }
    return true;
}

void StatusServer::close() { m_server->close(); }

void StatusServer::onConnection() {
    while (m_server->hasPendingConnections()) {
        QLocalSocket *socket = m_server->nextPendingConnection();
        QStringList out;
        out << QLatin1String(kProtocolHeader);
        if (m_source != nullptr) {
            out << m_source->statusLines();
        }
        out << QLatin1String(kProtocolEnd);
        socket->write((out.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8());
        // disconnectFromServer 会等缓冲区写完再关闭，所以快照不会被截断。
        socket->disconnectFromServer();
        connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
    }
}

bool readStatus(const QString &name, int timeoutMs, QStringList *lines, QString *error) {
    QLocalSocket socket;
    socket.connectToServer(name);
    if (!socket.waitForConnected(timeoutMs)) {
        *error = socket.errorString();
        return false;
    }
    QByteArray data;
    while (socket.waitForReadyRead(timeoutMs)) {
        data += socket.readAll();
    }
    data += socket.readAll();

    const QStringList all = QString::fromUtf8(data).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    if (all.isEmpty() || all.first() != QLatin1String(kProtocolHeader)) {
        *error = QStringLiteral("状态服务的协议头不对");
        return false;
    }
    if (all.last() != QLatin1String(kProtocolEnd)) {
        *error = QStringLiteral("状态快照不完整，缺少 end");
        return false;
    }
    lines->clear();
    for (int i = 1; i < all.size() - 1; ++i) {
        lines->append(all.at(i));
    }
    return true;
}

}  // namespace launcher
}  // namespace arp
