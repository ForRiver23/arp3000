#ifndef ARP_UI_SESSION_SUBSCRIBER_H
#define ARP_UI_SESSION_SUBSCRIBER_H

#include "arp/ui/export.h"

#include "arp/ui/session.h"

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QTimer>

class QLocalSocket;

namespace arp {
namespace ui {

/* 登录共享的订阅方（其它程序一侧）：收到发布方推来的登录状态。
 * 连接断开（含发布方退出）即视为未登录，并每 200 ms 自动重连。 */
class ARP_UI_EXPORT SessionSubscriber : public QObject {
    Q_OBJECT

public:
    explicit SessionSubscriber(QObject *parent = nullptr);

    /* channelName 为空时用缺省通道名。 */
    void setChannelName(const QString &channelName);
    QString channelName() const;
    void start();
    void stop();

    const Session &session() const;
    bool isConnected() const;

signals:
    /* role 为 arp::ui::Role 的数值，未登录时为 0 且 loggedIn 为假。 */
    void sessionChanged(bool loggedIn, const QString &userName, int role);

private slots:
    void tryConnect();
    void onConnected();
    void onReadyRead();
    void onDisconnected();
    void onSocketError();

private:
    void handleLine(const QString &line);
    void applyLoggedOut();
    void emitState();

    QLocalSocket *m_socket;
    QTimer m_retry;
    QByteArray m_pending;
    bool m_expectState;
    bool m_started;
    Session m_session;
    QString m_channel;
};

} // namespace ui
} // namespace arp

#endif
