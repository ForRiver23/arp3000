#include "arp/soundplay/sound_backend.h"

#if defined(_WIN32)
#include <windows.h>
#include <mmsystem.h>

#include <atomic>
#include <mutex>
#include <thread>
#else
#include <QLibrary>

#include <atomic>
#include <mutex>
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

DWORD winMmVolumeWord(int volumePercent) {
    const int clamped = qBound(0, volumePercent, 100);
    const WORD level = static_cast<WORD>(qRound(clamped * 65535.0 / 100.0));
    return MAKELONG(level, level);
}

/* Windows：使用 winmm waveOut 打开标准系统音频会话，接入 Windows 音量合成器并支持实时调音量。 */
class WinMmBackend : public SoundBackend {
public:
    WinMmBackend() : m_stop(false), m_volume(100), m_handle(nullptr), m_event(nullptr) {}
    ~WinMmBackend() override { stop(); }

    QString name() const override { return QStringLiteral("winmm"); }

    void setVolume(int volumePercent) override {
        const int clamped = qBound(0, volumePercent, 100);
        m_volume.store(clamped);
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_handle != nullptr) {
            waveOutSetVolume(m_handle, winMmVolumeWord(clamped));
        }
    }

    bool start(const SoundClip &clip, QString *error) override {
        stop();
        if (clip.bytesPerFrame() <= 0 || clip.channels <= 0 || clip.sampleRate <= 0 ||
            clip.pcm.isEmpty()) {
            setError(error, QStringLiteral("音频参数无效"));
            return false;
        }
        WAVEFORMATEX fmt;
        ZeroMemory(&fmt, sizeof(fmt));
        fmt.wFormatTag = WAVE_FORMAT_PCM;
        fmt.nChannels = static_cast<WORD>(clip.channels);
        fmt.nSamplesPerSec = static_cast<DWORD>(clip.sampleRate);
        fmt.wBitsPerSample = static_cast<WORD>(clip.bitsPerSample);
        fmt.nBlockAlign = static_cast<WORD>(clip.bytesPerFrame());
        fmt.nAvgBytesPerSec = fmt.nSamplesPerSec * fmt.nBlockAlign;

        HANDLE doneEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (doneEvent == nullptr) {
            setError(error, QStringLiteral("无法创建音频同步事件"));
            return false;
        }
        HWAVEOUT hwo = nullptr;
        const MMRESULT rc = waveOutOpen(&hwo, WAVE_MAPPER, &fmt,
                                        reinterpret_cast<DWORD_PTR>(doneEvent), 0, CALLBACK_EVENT);
        if (rc != MMSYSERR_NOERROR) {
            CloseHandle(doneEvent);
            setError(error, QStringLiteral("无法打开系统音频设备（waveOutOpen 错误 %1）").arg(rc));
            return false;
        }
        waveOutSetVolume(hwo, winMmVolumeWord(m_volume.load()));
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_handle = hwo;
            m_event = doneEvent;
        }
        m_stop.store(false);
        const QByteArray pcm = clip.pcm;
        m_worker = std::thread([this, hwo, doneEvent, pcm]() { play(hwo, doneEvent, pcm); });
        return true;
    }

    void stop() override {
        m_stop.store(true);
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_handle != nullptr) {
                waveOutReset(m_handle);
            }
            if (m_event != nullptr) {
                SetEvent(m_event);
            }
        }
        if (m_worker.joinable()) {
            m_worker.join();
        }
    }

private:
    void play(HWAVEOUT hwo, HANDLE doneEvent, const QByteArray &pcm) {
        WAVEHDR hdr;
        ZeroMemory(&hdr, sizeof(hdr));
        hdr.lpData = const_cast<LPSTR>(pcm.constData());
        hdr.dwBufferLength = static_cast<DWORD>(pcm.size());
        if (waveOutPrepareHeader(hwo, &hdr, sizeof(hdr)) == MMSYSERR_NOERROR) {
            if (waveOutWrite(hwo, &hdr, sizeof(hdr)) == MMSYSERR_NOERROR) {
                while (!m_stop.load() && (hdr.dwFlags & WHDR_DONE) == 0) {
                    WaitForSingleObject(doneEvent, 50);
                }
            }
            if (m_stop.load()) {
                waveOutReset(hwo);
            }
            waveOutUnprepareHeader(hwo, &hdr, sizeof(hdr));
        }
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_handle == hwo) {
                m_handle = nullptr;
            }
            if (m_event == doneEvent) {
                m_event = nullptr;
            }
        }
        waveOutClose(hwo);
        CloseHandle(doneEvent);
    }

    std::atomic<bool> m_stop;
    std::atomic<int> m_volume;
    std::mutex m_mutex;
    HWAVEOUT m_handle;
    HANDLE m_event;
    std::thread m_worker;
};

#else

/* Linux：运行时加载 libasound.so.2（不需要编译期的 ALSA 头文件），在线程里写 PCM。
 * 下面的常量取 ALSA 头文件里的值：SND_PCM_STREAM_PLAYBACK 0、SND_PCM_FORMAT_U8 1、
 * SND_PCM_FORMAT_S16_LE 2、SND_PCM_ACCESS_RW_INTERLEAVED 3。 */
struct SndPcm;
typedef int (*PcmOpen)(SndPcm **, const char *, int, int);
typedef int (*PcmNonblock)(SndPcm *, int);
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
const int kOpenNonblock = 1;  // SND_PCM_NONBLOCK：避免声卡/守护进程卡死时阻塞主线程
const int kFormatU8 = 1;
const int kFormatS16Le = 2;
const int kAccessRwInterleaved = 3;

class AlsaBackend : public SoundBackend {
public:
    AlsaBackend()
        : m_library(QStringLiteral("asound"), 2),
          m_activePcm(nullptr),
          m_stop(false),
          m_volume(100) {}
    ~AlsaBackend() override { stop(); }

    QString name() const override { return QStringLiteral("alsa"); }

    void setVolume(int volumePercent) override {
        m_volume.store(qBound(0, volumePercent, 100));
    }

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
        const char *const devices[] = {"default", "pipewire", "pulse", "plughw:0,0"};
        int rc = -1;
        for (size_t i = 0; i < sizeof(devices) / sizeof(devices[0]); ++i) {
            rc = m_open(&pcm, devices[i], kStreamPlayback, kOpenNonblock);
            if (rc >= 0 && pcm != nullptr) {
                break;
            }
            pcm = nullptr;
        }
        if (rc < 0 || pcm == nullptr) {
            setError(error, QStringLiteral("打不开声卡：") + QString::fromUtf8(m_strerror(rc)));
            return false;
        }
        if (m_nonblock != nullptr) {
            m_nonblock(pcm, 0);
        }
        rc = m_setParams(pcm, clip.bitsPerSample == 8 ? kFormatU8 : kFormatS16Le,
                         kAccessRwInterleaved, unsigned(clip.channels), unsigned(clip.sampleRate),
                         1, 200000);
        if (rc < 0) {
            setError(error, QStringLiteral("声卡不支持这个格式：") + QString::fromUtf8(m_strerror(rc)));
            m_close(pcm);
            return false;
        }
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_activePcm = pcm;
        }
        m_stop.store(false);
        const SoundClip scaledClip = clip.scaled(m_volume.load());
        m_worker = std::thread([this, pcm, scaledClip]() { play(pcm, scaledClip); });
        return true;
    }

    void stop() override {
        m_stop.store(true);
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_activePcm != nullptr && m_drop != nullptr) {
                m_drop(m_activePcm);
            }
        }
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
        m_nonblock = reinterpret_cast<PcmNonblock>(m_library.resolve("snd_pcm_nonblock"));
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
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                if (m_activePcm == pcm) {
                    m_activePcm = nullptr;
                }
            }
            m_close(pcm);
            return;
        }
        const int chunkFrames = 1024;
        int offset = 0;
        while (!m_stop.load() && offset < clip.pcm.size()) {
            const int frames = qMin(chunkFrames, (clip.pcm.size() - offset) / frameBytes);
            if (frames <= 0) {
                break;
            }
            long written =
                m_writei(pcm, clip.pcm.constData() + offset, static_cast<unsigned long>(frames));
            if (written < 0) {
                if (m_stop.load()) {
                    break;
                }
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
        if (m_stop.load()) {
            m_drop(pcm);
        } else {
            m_drain(pcm);
        }
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_activePcm == pcm) {
                m_activePcm = nullptr;
            }
        }
        m_close(pcm);
    }

    QLibrary m_library;
    PcmOpen m_open = nullptr;
    PcmNonblock m_nonblock = nullptr;
    PcmSetParams m_setParams = nullptr;
    PcmWritei m_writei = nullptr;
    PcmSimple m_drain = nullptr;
    PcmSimple m_drop = nullptr;
    PcmSimple m_close = nullptr;
    PcmRecover m_recover = nullptr;
    StrError m_strerror = nullptr;
    std::mutex m_mutex;
    SndPcm *m_activePcm;
    std::atomic<bool> m_stop;
    std::atomic<int> m_volume;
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
