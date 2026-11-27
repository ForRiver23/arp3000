#ifndef ARP_SOUNDPLAY_SOUND_CLIP_H
#define ARP_SOUNDPLAY_SOUND_CLIP_H

#include "arp/soundplay/sound_command.h"

#include <QByteArray>
#include <QString>

namespace arp {
namespace soundplay {

/* 一段要放的声音：PCM 采样（小端、交错）和整份 WAV 文件（Windows 的 PlaySound 直接放内存里的
 * WAV）。 */
struct ARP_SOUNDPLAY_CORE_EXPORT SoundClip {
    int sampleRate = 0;
    int channels = 0;
    int bitsPerSample = 0;
    QByteArray pcm;
    QByteArray wav;
    QString source;  // 文件名，内置提示音为「内置」加级别

    bool isValid() const;
    int durationMs() const;
    int bytesPerFrame() const;
    /* 按音量百分比（0..100）缩放 PCM 采样并重新生成 WAV，便于跨平台一致调节响度。 */
    SoundClip scaled(int volumePercent) const;

    /* 读 WAV 文件：只认未压缩 PCM，8 位或 16 位，1 或 2 声道。 */
    static bool loadWav(const QString &path, SoundClip *clip, QString *error);
    /* 从 WAV 的字节读（loadWav 用它，自检也用）。 */
    static bool parseWav(const QByteArray &bytes, SoundClip *clip, QString *error);
    /* 内置提示音（没配声音文件、文件读不了时用）：事故是高低交替的两声一组，预告是两声短促的高音，
     * 告知是一声低音。16 kHz、16 位、单声道。 */
    static SoundClip tone(SoundLevel level);
};

}  // namespace soundplay
}  // namespace arp

#endif
