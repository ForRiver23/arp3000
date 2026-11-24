#include "arp/soundplay/sound_backend.h"

#if defined(_WIN32)
#include <windows.h>
#include <mmsystem.h>
#else
#include <QLibrary>

#include <atomic>
#include <thread>
#endif

namespace arp {
namespace soundplay {

namespace {

void setError(QString *error, const QString &text) {
    if (error != nullptr) {
        *error = text;
    }
}

#if defined(_WIN32)

/* Windows：winmm 的 PlaySound 直接放内存里的 WAV，异步，不等放完。 */
class WinMmBackend : public SoundBackend {
public:
    ~WinMmBackend() override { stop(); }

    QString name() const override { return QStringLiteral("winmm"); }

    bool start(const SoundClip &clip, QString *error) override {
        stop();
        // PlaySound 放的时候还要读这块内存，留一份副本直到下次 start 或 stop。
        m_wav = clip.wav;
        if (!PlaySoundW(reinterpret_cast<LPCWSTR>(m_wav.constData()), nullptr,
                        SND_MEMORY | SND_ASYNC | SND_NODEFAULT)) {
            setError(error, QStringLiteral("PlaySound 放不了（没有声卡或声卡被占用）"));
            return false;
        }
        return true;
    }

    void stop() override { PlaySoundW(nullptr, nullptr, 0); }

private:
    QByteArray m_wav;
};

#else

/* Linux：运行时加载 libasound.so.2（不需要编译期的 ALSA 头文件），在线程里写 PCM。
 * 下面的常量取 ALSA 头文件里的值：SND_PCM_STREAM_PLAYBACK 0、SND_PCM_FORMAT_U8 1、
 * SND_PCM_FORMAT_S16_LE 2、SND_PCM_ACCESS_RW_INTERLEAVED 3。 */
struct SndPcm;
typedef int (*PcmOpen)(SndPcm **, const char *, int, int);
typedef int (*PcmSetParams)(SndPcm *, int, int, unsigned int, unsigned int, int, unsigned int);
typedef long (*PcmWritei)(SndPcm *, const void *, unsigned long);
typedef int (*PcmSimple)(SndPcm *);
typedef int (*PcmRecover)(SndPcm *, int, int);
typedef const char *(*StrError)(int);
typedef void (*ErrorHandler)(const char *, int, const char *, int, const char *, ...);
typedef int (*SetErrorHandler)(ErrorHandler);

/* ALSA 自己会往 stderr 打一串「ALSA lib …」；我们自己记一条就够了。 */
void quietAlsa(const char *, int, const char *, int, const char *, ...) {}

const int kStreamPlayback = 0;
const int kFormatU8 = 1;
const int kFormatS16Le = 2;
const int kAccessRwInterleaved = 3;

class AlsaBackend : public SoundBackend {
public:
    AlsaBackend() : m_library(QStringLiteral("asound"), 2), m_stop(false) {}
    ~AlsaBackend() override { stop(); }

    QString name() const override { return QStringLiteral("alsa"); }

    bool start(const SoundClip &clip, QString *error) override {
        stop();
        if (clip.bytesPerFrame() <= 0 || clip.channels <= 0 || clip.sampleRate <= 0) {
            setError(error, QStringLiteral("音频参数无效"));
            return false;
        }
        if (!resolve(error)) {
            return false;
        }
        SndPcm *pcm = nullptr;
        int rc = m_open(&pcm, "default", kStreamPlayback, 0);
        if (rc < 0) {
            setError(error, QStringLiteral("打不开声卡：") + QString::fromUtf8(m_strerror(rc)));
            return false;
        }
        rc = m_setParams(pcm, clip.bitsPerSample == 8 ? kFormatU8 : kFormatS16Le,
                         kAccessRwInterleaved, unsigned(clip.channels), unsigned(clip.sampleRate),
                         1, 200000);
        if (rc < 0) {
            setError(error, QStringLiteral("声卡不支持这个格式：") + QString::fromUtf8(m_strerror(rc)));
            m_close(pcm);
            return false;
        }
        m_stop = false;
        const SoundClip copy = clip;
        m_worker = std::thread([this, pcm, copy]() { play(pcm, copy); });
        return true;
    }

    void stop() override {
        m_stop = true;
        if (m_worker.joinable()) {
            m_worker.join();
        }
    }

private:
    bool resolve(QString *error) {
        if (m_open != nullptr) {
            return true;
        }
        if (!m_library.load()) {
            setError(error, QStringLiteral("找不到 ALSA（libasound.so.2）：") + m_library.errorString());
            return false;
        }
        m_open = reinterpret_cast<PcmOpen>(m_library.resolve("snd_pcm_open"));
        m_setParams = reinterpret_cast<PcmSetParams>(m_library.resolve("snd_pcm_set_params"));
        m_writei = reinterpret_cast<PcmWritei>(m_library.resolve("snd_pcm_writei"));
        m_drain = reinterpret_cast<PcmSimple>(m_library.resolve("snd_pcm_drain"));
        m_drop = reinterpret_cast<PcmSimple>(m_library.resolve("snd_pcm_drop"));
        m_close = reinterpret_cast<PcmSimple>(m_library.resolve("snd_pcm_close"));
        m_recover = reinterpret_cast<PcmRecover>(m_library.resolve("snd_pcm_recover"));
        m_strerror = reinterpret_cast<StrError>(m_library.resolve("snd_strerror"));
        SetErrorHandler setHandler =
            reinterpret_cast<SetErrorHandler>(m_library.resolve("snd_lib_error_set_handler"));
        if (setHandler != nullptr) {
            setHandler(&quietAlsa);
        }
        if (m_open == nullptr || m_setParams == nullptr || m_writei == nullptr ||
            m_drain == nullptr || m_drop == nullptr || m_close == nullptr || m_recover == nullptr ||
            m_strerror == nullptr) {
            m_open = nullptr;
            setError(error, QStringLiteral("ALSA 库缺少需要的函数"));
            return false;
        }
        return true;
    }

    /* 分小块写，每块之间看一眼停止标志，停得及时。 */
    void play(SndPcm *pcm, const SoundClip &clip) {
        const int frameBytes = clip.bytesPerFrame();
        if (frameBytes <= 0) {
            m_close(pcm);
            return;
        }
        const int chunkFrames = 1024;
        int offset = 0;
        while (!m_stop && offset < clip.pcm.size()) {
            const int frames = qMin(chunkFrames, (clip.pcm.size() - offset) / frameBytes);
            if (frames <= 0) {
                break;
            }
            long written =
                m_writei(pcm, clip.pcm.constData() + offset, static_cast<unsigned long>(frames));
            if (written < 0) {
                written = m_recover(pcm, int(written), 1);
                if (written < 0) {
                    break;
                }
                continue;
            }
            if (written == 0) {
                break;
            }
            offset += int(written) * frameBytes;
        }
        if (m_stop) {
            m_drop(pcm);
        } else {
            m_drain(pcm);
        }
        m_close(pcm);
    }

    QLibrary m_library;
    PcmOpen m_open = nullptr;
    PcmSetParams m_setParams = nullptr;
    PcmWritei m_writei = nullptr;
    PcmSimple m_drain = nullptr;
    PcmSimple m_drop = nullptr;
    PcmSimple m_close = nullptr;
    PcmRecover m_recover = nullptr;
    StrError m_strerror = nullptr;
    std::atomic<bool> m_stop;
    std::thread m_worker;
};

#endif

}  // namespace

SoundBackend *createSystemBackend() {
#if defined(_WIN32)
    return new WinMmBackend;
#else
    return new AlsaBackend;
#endif
}

}  // namespace soundplay
}  // namespace arp
