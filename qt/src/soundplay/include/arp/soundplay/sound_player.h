#ifndef ARP_SOUNDPLAY_SOUND_PLAYER_H
#define ARP_SOUNDPLAY_SOUND_PLAYER_H

#include "arp/soundplay/sound_backend.h"
#include "arp/soundplay/sound_command.h"

#include <QObject>
#include <QString>
#include <QTimer>

#include <functional>

namespace arp {
namespace soundplay {

/*
 * 按命令放声音：play 放 repeat 遍（0 为一直放到 stop），每遍之间隔 gapMs；stop 停下；mute on 停下并
 * 忽略之后的 play，mute off 恢复。一遍有多长按声音的时长算（后端只管开始和停）。声音文件读不了时
 * 记日志并改放内置提示音；后端放不了（没有声卡）时只记日志，照常按时长排，不崩。
 */
class ARP_SOUNDPLAY_CORE_EXPORT SoundPlayer : public QObject {
    Q_OBJECT
public:
    SoundPlayer(SoundBackend *backend, QObject *parent = nullptr);

    void execute(const SoundCommand &command);
    /* 两遍之间的间隔，缺省 400 ms。 */
    void setGapMs(int ms);
    /* 自检用：每遍按这个时长算（0 按声音本身的时长）。 */
    void setFixedDurationMs(int ms);
    /* 日志去向，缺省写 stderr（「arp_soundplay: 内容」）。 */
    void setLogger(const std::function<void(const QString &)> &logger);

    bool isPlaying() const;
    bool isMuted() const;
    int volume() const;
    SoundLevel level() const;
    /* 当前这次 play 已经放了几遍。 */
    int playedCount() const;

private:
    void startOnce();
    void halt();
    void log(const QString &text);

    SoundBackend *m_backend;
    QTimer m_timer;
    SoundClip m_clip;
    SoundLevel m_level;
    int m_repeat;
    int m_played;
    int m_gapMs;
    int m_fixedMs;
    int m_volume;
    bool m_playing;
    bool m_muted;
    bool m_backendFailed;
    std::function<void(const QString &)> m_logger;
};

}  // namespace soundplay
}  // namespace arp

#endif
