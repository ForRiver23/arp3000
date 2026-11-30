#include "arp/ui/single_instance_guard.h"

#include <QApplication>
#include <QByteArray>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QThread>
#include <QWidget>

#if defined(Q_OS_WIN)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace arp {
namespace ui {

namespace {

const char kActivateCommand[] = "ACTIVATE\n";
const char kAckReply[] = "OK\n";

/* 将任意字符串规整为仅含字母、数字、下划线和连字符的安全片段，兼容 Windows 命名管道与 Linux 套接字。 */
QString sanitizePart(const QString &raw, const QString &fallback)
{
    QString out;
    out.reserve(raw.size());
    for (int i = 0; i < raw.size(); ++i) {
        const QChar ch = raw.at(i);
        if (ch.isLetterOrNumber() && ch.unicode() < 128) {
            out.append(ch.toLower());
        } else if (ch == QLatin1Char('_') || ch == QLatin1Char('-')) {
            out.append(ch);
        } else {
            out.append(QLatin1Char('_'));
        }
    }
    return out.isEmpty() ? fallback : out;
}

QString currentUserName()
{
    QString user = QString::fromUtf8(qgetenv("USERNAME"));
    if (user.isEmpty()) {
        user = QString::fromUtf8(qgetenv("USER"));
    }
    return sanitizePart(user, QStringLiteral("user"));
}

bool isTopLevelTarget(const QWidget *widget)
{
    if (widget == nullptr || !widget->isWindow() || !widget->isVisible()) {
        return false;
    }
    const Qt::WindowType type = widget->windowType();
    if (type == Qt::Popup || type == Qt::ToolTip || type == Qt::SplashScreen) {
        return false;
    }
    return widget->width() > 1 && widget->height() > 1;
}

} // namespace

SingleInstanceGuard::SingleInstanceGuard(const QString &programName, QObject *parent)
    : QObject(parent)
    , m_key(defaultKey(programName))
    , m_lock()
    , m_server(nullptr)
    , m_primary(false)
{
}

SingleInstanceGuard::~SingleInstanceGuard()
{
    release();
}

QString SingleInstanceGuard::defaultKey(const QString &programName)
{
    return QStringLiteral("arp_single_") + sanitizePart(programName, QStringLiteral("app"))
        + QLatin1Char('_') + currentUserName();
}

void SingleInstanceGuard::setKey(const QString &key)
{
    if (m_primary || key.trimmed().isEmpty()) {
        return;
    }
    m_key = sanitizePart(key.trimmed(), m_key);
}

QString SingleInstanceGuard::key() const
{
    return m_key;
}

bool SingleInstanceGuard::tryAcquireOrActivate(int timeoutMs)
{
    if (m_primary) {
        return true;
    }
    const QString lockPath = QDir::temp().filePath(m_key + QStringLiteral(".lock"));
    m_lock.reset(new QLockFile(lockPath));
    // 设为 0 使 QLockFile 按锁文件中的 PID 实时判定进程是否仍存活，异常退出后可立即接管。
    m_lock->setStaleLockTime(0);
    if (m_lock->tryLock(0)) {
        QLocalServer::removeServer(m_key);
        m_server = new QLocalServer(this);
        m_server->setSocketOptions(QLocalServer::UserAccessOption);
        if (!m_server->listen(m_key)) {
            // 极端情况下先清一次旧套接字再重试。
            QLocalServer::removeServer(m_key);
            m_server->listen(m_key);
        }
        connect(m_server, &QLocalServer::newConnection, this, &SingleInstanceGuard::onNewConnection);
        m_primary = true;
        return true;
    }
    notifyExistingInstance(timeoutMs);
    m_lock.reset();
    return false;
}

bool SingleInstanceGuard::isPrimary() const
{
    return m_primary;
}

void SingleInstanceGuard::release()
{
    if (m_server != nullptr) {
        m_server->close();
        delete m_server;
        m_server = nullptr;
    }
    if (m_primary) {
        QLocalServer::removeServer(m_key);
    }
    if (m_lock) {
        m_lock->unlock();
        m_lock.reset();
    }
    m_primary = false;
}

void SingleInstanceGuard::bringWindowToFront(QWidget *window)
{
    if (window == nullptr) {
        return;
    }
    if (window->isMinimized()) {
        window->setWindowState((window->windowState() & ~Qt::WindowMinimized) | Qt::WindowActive);
    }
    window->show();
    window->raise();
    window->activateWindow();
}

void SingleInstanceGuard::bringApplicationToFront()
{
    const QWidgetList widgets = QApplication::topLevelWidgets();
    QWidgetList primaryWindows;
    QWidgetList dialogs;
    for (int i = 0; i < widgets.size(); ++i) {
        QWidget *w = widgets.at(i);
        if (!isTopLevelTarget(w)) {
            continue;
        }
        if (qobject_cast<QDialog *>(w) != nullptr) {
            dialogs.append(w);
        } else {
            primaryWindows.append(w);
        }
    }
    // 先抬起主窗口（如主接线图、任务栏），最后抬起当前打开的对话框，避免把对话框压到主图后面。
    for (int i = 0; i < primaryWindows.size(); ++i) {
        bringWindowToFront(primaryWindows.at(i));
    }
    for (int i = 0; i < dialogs.size(); ++i) {
        bringWindowToFront(dialogs.at(i));
    }
}

void SingleInstanceGuard::onNewConnection()
{
    while (m_server != nullptr && m_server->hasPendingConnections()) {
        QLocalSocket *socket = m_server->nextPendingConnection();
        if (socket == nullptr) {
            continue;
        }
        connect(socket, &QLocalSocket::readyRead, this, [this, socket]() {
            const QByteArray payload = socket->readAll();
            if (payload.contains("ACTIVATE")) {
                emit activateRequested();
                socket->write(kAckReply);
                socket->flush();
                socket->disconnectFromServer();
            }
        });
        connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
    }
}

bool SingleInstanceGuard::notifyExistingInstance(int timeoutMs) const
{
    const int budget = timeoutMs > 0 ? timeoutMs : 1500;
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < budget) {
        QLocalSocket socket;
        socket.connectToServer(m_key, QIODevice::ReadWrite);
        const int remain = qMax(50, budget - static_cast<int>(timer.elapsed()));
        if (socket.waitForConnected(qMin(250, remain))) {
#if defined(Q_OS_WIN)
            // 允许已运行的主实例接管前台焦点，避免 Windows 仅闪烁任务栏图标而不弹出窗口。
            AllowSetForegroundWindow(ASFW_ANY);
#endif
            socket.write(kActivateCommand);
            socket.flush();
            socket.waitForBytesWritten(qMin(300, remain));
            socket.waitForReadyRead(qMin(500, remain));
            socket.disconnectFromServer();
            return true;
        }
        // 处理双进程几乎同时启动时主实例尚未开始 listen 的瞬时窗口。
        QThread::msleep(30);
    }
    return false;
}

} // namespace ui
} // namespace arp
