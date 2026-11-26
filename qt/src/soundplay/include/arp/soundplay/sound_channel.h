#ifndef ARP_SOUNDPLAY_SOUND_CHANNEL_H
#define ARP_SOUNDPLAY_SOUND_CHANNEL_H

#include "arp/soundplay/sound_command.h"

#include <QByteArray>
#include <QObject>
#include <QString>

class QLocalSocket;

namespace arp {
namespace soundplay {

/*
 * arp_client 一侧：把命令发给本机的 arp_soundplay。没连上时先连（不阻塞界面），连上前的命令排队；
 * 连不上（声音进程没起来）时丢掉队列，记一次，下一条命令再试。
 */
class ARP_SOUNDPLAY_CORE_EXPORT SoundChannel : public QObject {
    Q_OBJECT
public:
    explicit SoundChannel(QObject *parent = nullptr);

    void setInstance(const QString &instance);
    QString serverName() const;
    void send(const SoundCommand &command);
    bool isConnected() const;
    /* 最近一次连不上的原因；连上后清空。 */
    QString lastError() const;

signals:
    void connectedChanged(bool connected);

private:
    void flush();

    QLocalSocket *m_socket;
    QString m_instance;
    QByteArray m_queue;
    QString m_error;
};

}  // namespace soundplay
}  // namespace arp

#endif
