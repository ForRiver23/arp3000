#ifndef ARP_SOUNDPLAY_SOUND_COMMAND_H
#define ARP_SOUNDPLAY_SOUND_COMMAND_H

#include "arp/soundplay/export.h"

#include <QByteArray>
#include <QString>

namespace arp {
namespace soundplay {

/* 告警声音的级别。数值越大越紧急，多级同时有声音时按最高级响。 */
enum class SoundLevel { None = 0, Notice = 1, Forecast = 2, Accident = 3 };

ARP_SOUNDPLAY_CORE_EXPORT QString soundLevelKey(SoundLevel level);
ARP_SOUNDPLAY_CORE_EXPORT bool soundLevelFromKey(const QString &key, SoundLevel *level);

/*
 * arp_client 发给 arp_soundplay 的命令，一条一行（UTF-8，LF 结尾）：
 *   play <级别> <次数> [<声音文件>]   次数 0 表示一直响到 stop；没给文件时用内置提示音
 *   stop                              停下正在响的
 *   mute on|off                       静音：停下并忽略之后的 play，直到 mute off
 *   volume <0..100>                   设置告警音量百分比（0 为无声，100 为满音量）
 *   ping                              回 pong，看进程在不在
 */
struct ARP_SOUNDPLAY_CORE_EXPORT SoundCommand {
    enum Kind { Invalid, Play, Stop, Mute, Volume, Ping };

    Kind kind = Invalid;
    SoundLevel level = SoundLevel::None;
    int repeat = 0;
    QString file;
    bool muted = false;
    int volumePercent = 100;

    static SoundCommand play(SoundLevel level, int repeat, const QString &file);
    static SoundCommand stop();
    static SoundCommand mute(bool on);
    static SoundCommand volume(int percent);
    static SoundCommand ping();

    QByteArray encode() const;
    /* 解一行（不含换行）。认不出来的返回 kind 为 Invalid。 */
    static SoundCommand decode(const QByteArray &line);
};

/* 本地套接字名：arp_soundplay_<实例名>。实例名为空时用 main。 */
ARP_SOUNDPLAY_CORE_EXPORT QString soundSocketName(const QString &instance);

}  // namespace soundplay
}  // namespace arp

#endif
