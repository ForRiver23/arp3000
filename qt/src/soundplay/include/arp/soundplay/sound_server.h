#ifndef ARP_SOUNDPLAY_SOUND_SERVER_H
#define ARP_SOUNDPLAY_SOUND_SERVER_H

#include "arp/soundplay/export.h"

#include <QObject>
#include <QString>

class QLocalServer;
class QLocalSocket;

namespace arp {
namespace soundplay {

class SoundPlayer;

/* arp_soundplay 的本地套接字服务：收 arp_client 发来的命令行，交给 SoundPlayer；ping 回 pong。 */
class ARP_SOUNDPLAY_CORE_EXPORT SoundServer : public QObject {
    Q_OBJECT
public:
    SoundServer(SoundPlayer *player, QObject *parent = nullptr);
    /* 监听 soundSocketName(instance)。同名的残留套接字（上次没正常退出）先清掉。 */
    bool listen(const QString &instance, QString *error);
    QString serverName() const;

private:
    void onConnection();
    void onReadable(QLocalSocket *socket);

    SoundPlayer *m_player;
    QLocalServer *m_server;
    int m_clientCount;
};

}  // namespace soundplay
}  // namespace arp

#endif
