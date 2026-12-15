#ifndef ARP_CLIENT_ALARM_SOUND_H
#define ARP_CLIENT_ALARM_SOUND_H

#include "alarm_model.h"
#include "arp/soundplay/sound_command.h"

#include <QList>
#include <QObject>
#include <QString>
#include <QTimer>

namespace arp {
namespace soundplay {
class SoundChannel;
}

namespace client {

typedef arp::soundplay::SoundLevel SoundLevel;

/* 告警分类对应的声音级别（docs/ui/alarm-window.md 第 6 节）：事故 → 事故；预告、越限 → 预告；
 * 告知和没有告警信号类型的遥信变位 → 告知；其余分类不响也不弹。 */
SoundLevel soundLevelOf(AlarmCategory category);
/* 一个声音级别包含的告警分类。 */
QList<AlarmCategory> categoriesOf(SoundLevel level);
QString soundLevelTitle(SoundLevel level);
/* 分类闪不闪：有声音级别的（事故、预告、越限、告知、变位）闪到确认为止，其余分类不闪。 */
bool flashes(AlarmCategory category);

/* 一个级别的设置：响不响、声音文件（空为内置提示音）、响几遍（0 为一直响到确认）、自动弹出告警窗。
 */
struct LevelSetting {
    bool sound = false;
    QString file;
    int repeat = 0;
    bool popup = false;
};

/*
 * 告警声音与弹窗的设置，存在本机 conf 目录的
 * alarm_sound.ini（不进数据库）。缺省：事故响、一直响到确认、 自动弹出；预告（含越限）响 3
 * 遍、不弹；告知不响、不弹。
 */
class AlarmSoundSettings {
public:
    AlarmSoundSettings();

    static LevelSetting defaults(SoundLevel level);
    static QList<SoundLevel> levels();
    static const int kDefaultVolume = 80;
    /* <程序目录>/../conf/alarm_sound.ini。 */
    static QString defaultPath();

    LevelSetting level(SoundLevel level) const;
    void setLevel(SoundLevel level, const LevelSetting &setting);
    bool muted() const;
    void setMuted(bool muted);
    /* 告警音量百分比（0..100，缺省 80）。 */
    int volume() const;
    void setVolume(int percent);

    /* 文件不存在时保留缺省值，返回 true；读坏的项按缺省。 */
    bool load(const QString &path);
    bool save(const QString &path, QString *error) const;

private:
    LevelSetting m_levels[4];
    bool m_muted;
    int m_volume;
};

/* 声音命令的去处：程序里是发给 arp_soundplay 的通道，自检里是记录。 */
class SoundSink {
public:
    virtual ~SoundSink();
    virtual void send(const arp::soundplay::SoundCommand &command) = 0;
};

/* 发给本机的 arp_soundplay。通道不归本类所有。声音进程可能刚重启，或还停在上次的静音状态：
 * 每次重新连接时先把当前的静音状态发过去，再发命令。 */
class ChannelSoundSink : public SoundSink {
public:
    explicit ChannelSoundSink(arp::soundplay::SoundChannel *channel);
    void send(const arp::soundplay::SoundCommand &command) override;

private:
    arp::soundplay::SoundChannel *m_channel;
    bool m_muted;
    int m_volume;
};

/* 不出声：自检和截图时用，不去连本机可能正在运行的声音进程。 */
class NullSoundSink : public SoundSink {
public:
    void send(const arp::soundplay::SoundCommand &command) override;
};

/*
 * 按告警决定响声和弹窗：新来的未确认告警里级别最高的那一级，开了声音就响（比正在响的低就不打断）；
 * 正在响的那一级全部确认后停下；开了自动弹出就要求弹出告警窗。静音时停下，之后不再发
 * play，取消静音也不补响。
 */
class AlarmSoundController : public QObject {
    Q_OBJECT
public:
    AlarmSoundController(AlarmModel *model, AlarmSoundSettings *settings, SoundSink *sink,
                         QObject *parent = nullptr);

    /* 换声音命令的去处（自检换成记录）。不归本类所有，换过去时先把静音状态发一遍。 */
    void setSink(SoundSink *sink);
    void eventsArrived(const QList<AlarmEvent> &events);
    void setMuted(bool muted);
    bool isMuted() const;
    /* 同步告警音量（0..100）到音频进程，立即生效。 */
    void setVolume(int percent);
    int volume() const;
    /* 清音（画面控件）：停下正在响的声音，不改静音设置；之后新来的告警照常响。 */
    void silence();
    /* 试音（画面控件的事故试音、报警试音）：这一级按设置的声音响一遍；静音时声音进程不响。 */
    void testSound(SoundLevel level);
    /* 正在响的级别；预告响完 3 遍后仍算在响，直到确认。 */
    SoundLevel playingLevel() const;
    /* 有没有开了自动弹出的级别还有未确认的告警。 */
    bool wantsPopup() const;
    /* 有没有闪烁的分类还有未确认的告警（任务栏告警灯和告警窗页签的灯跟着闪）。 */
    bool wantsFlash() const;

signals:
    void popupRequested();

private:
    void onCountsChanged();
    int unacked(SoundLevel level) const;

    AlarmModel *m_model;
    AlarmSoundSettings *m_settings;
    SoundSink *m_sink;
    SoundLevel m_playing;
    QTimer m_finiteTimer;
};

}  // namespace client
}  // namespace arp

#endif
