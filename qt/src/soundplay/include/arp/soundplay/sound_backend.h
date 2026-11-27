#ifndef ARP_SOUNDPLAY_SOUND_BACKEND_H
#define ARP_SOUNDPLAY_SOUND_BACKEND_H

#include "arp/soundplay/sound_clip.h"

#include <QString>
#include <QStringList>

namespace arp {
namespace soundplay {

/*
 * 放声音的后端：开始放一段（不等放完就返回）、停下、设音量（0..100）。放几次、什么时候再放由
 * SoundPlayer 按时长排。
 * 系统后端：Windows 用 winmm 的 waveOut（接入系统音量合成器，支持 waveOutSetVolume）；
 * Linux 运行时加载 ALSA（libasound.so.2，依次尝试 default/pipewire/pulse/plughw）放 PCM，
 * 机器上没有 ALSA 或打不开声卡时 start 返回 false 并给出原因，调用方只记日志。
 */
class ARP_SOUNDPLAY_CORE_EXPORT SoundBackend {
public:
    virtual ~SoundBackend();
    virtual QString name() const = 0;
    virtual bool start(const SoundClip &clip, QString *error) = 0;
    virtual void stop() = 0;
    virtual void setVolume(int volumePercent);
};

/* 本机的系统后端。 */
ARP_SOUNDPLAY_CORE_EXPORT SoundBackend *createSystemBackend();

/* 不出声的后端：什么都不放（--backend none）。 */
class ARP_SOUNDPLAY_CORE_EXPORT NullBackend : public SoundBackend {
public:
    QString name() const override;
    bool start(const SoundClip &clip, QString *error) override;
    void stop() override;
};

/* 自检用的假后端：把「放了什么、什么时候停」记成一行一行的事件（start <来源>、stop），
 * 给了文件时同时追加到文件里（arp_soundplay --backend record:<文件>）。 */
class ARP_SOUNDPLAY_CORE_EXPORT RecordingBackend : public SoundBackend {
public:
    explicit RecordingBackend(const QString &file = QString());
    QString name() const override;
    bool start(const SoundClip &clip, QString *error) override;
    void stop() override;
    void setVolume(int volumePercent) override;
    QStringList events() const;
    int startCount() const;
    int volume() const;

private:
    void record(const QString &line);

    QString m_file;
    QStringList m_events;
    int m_volume = 100;
};

}  // namespace soundplay
}  // namespace arp

#endif
