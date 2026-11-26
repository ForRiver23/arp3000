#ifndef ARP_UI_SESSION_PUBLISHER_H
#define ARP_UI_SESSION_PUBLISHER_H

#include "arp/ui/export.h"

#include "arp/ui/session.h"

#include <QList>
#include <QObject>
#include <QString>

class QLocalServer;
class QLocalSocket;

namespace arp {
namespace ui {

/* 登录共享的发布方（任务栏一侧）：持有当前登录状态，连上来的程序立即收到一次，之后每次登录、注销都推。
 * 服务端只允许同一个操作系统用户连接。 */
class ARP_UI_EXPORT SessionPublisher : public QObject {
    Q_OBJECT

public:
    explicit SessionPublisher(QObject *parent = nullptr);
    ~SessionPublisher() override;

    /* channelName 为空时用缺省通道名（arp_session_<操作系统用户名>）。 */
    bool listen(const QString &channelName, QString *error);
    QString channelName() const;
    void publish(const Session &session);
    void close();
    int clientCount() const;

private slots:
    void onNewConnection();

private:
    void sendState(QLocalSocket *client) const;

    QLocalServer *m_server;
    QList<QLocalSocket *> m_clients;
    Session m_session;
    QString m_channel;
};

} // namespace ui
} // namespace arp

#endif
