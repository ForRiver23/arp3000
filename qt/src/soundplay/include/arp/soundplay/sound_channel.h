#ifndef ARP_SOUNDPLAY_SOUND_CHANNEL_H
#define ARP_SOUNDPLAY_SOUND_CHANNEL_H

#include "arp/soundplay/sound_command.h"

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QTimer>

class QLocalSocket;

namespace arp {
namespace soundplay {

/*
 * arp_client 一侧：把命令发给本机的 arp_soundplay。没连上时先连（不阻塞界面），连上前的命令排队；
 * 断链后若有未停的持续告警音（repeat == 0），按周期自动重连并重同步静音、音量与当前告警音。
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
    void noteCommandState(const SoundCommand &command);
    void scheduleReconnect();

    QLocalSocket *m_socket;
    QString m_instance;
    QByteArray m_queue;
    QString m_error;
    QTimer m_reconnectTimer;
    bool m_needResync;
    bool m_haveMute;
    bool m_muted;
    bool m_haveVolume;
    int m_volume;
    bool m_activeContinuous;
    SoundCommand m_continuousPlay;
};

}  // namespace soundplay
}  // namespace arp

#endif
