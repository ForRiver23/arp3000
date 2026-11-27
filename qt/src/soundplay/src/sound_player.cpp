#include "arp/soundplay/sound_player.h"

#include <QTextStream>

namespace arp {
namespace soundplay {

SoundPlayer::SoundPlayer(SoundBackend *backend, QObject *parent)
    : QObject(parent),
      m_backend(backend),
      m_level(SoundLevel::None),
      m_repeat(0),
      m_played(0),
      m_gapMs(400),
      m_fixedMs(0),
      m_volume(100),
      m_playing(false),
      m_muted(false),
      m_backendFailed(false) {
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, [this]() {
        if (!m_playing) {
            return;
        }
        if (m_repeat > 0 && m_played >= m_repeat) {
            m_playing = false;
            m_level = SoundLevel::None;
            return;
        }
        startOnce();
    });
}

void SoundPlayer::setGapMs(int ms) { m_gapMs = qMax(0, ms); }

void SoundPlayer::setFixedDurationMs(int ms) { m_fixedMs = qMax(0, ms); }

void SoundPlayer::setLogger(const std::function<void(const QString &)> &logger) {
    m_logger = logger;
}

bool SoundPlayer::isPlaying() const { return m_playing; }

bool SoundPlayer::isMuted() const { return m_muted; }

int SoundPlayer::volume() const { return m_volume; }

SoundLevel SoundPlayer::level() const { return m_level; }

int SoundPlayer::playedCount() const { return m_played; }

void SoundPlayer::execute(const SoundCommand &command) {
    switch (command.kind) {
        case SoundCommand::Play: {
            if (m_muted) {
                log(QStringLiteral("静音中，不放 %1").arg(soundLevelKey(command.level)));
                return;
            }
            halt();
            SoundClip clip;
            QString error;
            if (command.file.isEmpty()) {
                clip = SoundClip::tone(command.level);
            } else if (!SoundClip::loadWav(command.file, &clip, &error)) {
                log(error + QStringLiteral("，改放内置提示音"));
                clip = SoundClip::tone(command.level);
            }
            m_clip = clip;
            m_level = command.level;
            m_repeat = command.repeat;
            m_played = 0;
            m_playing = true;
            startOnce();
            return;
        }
        case SoundCommand::Stop:
            halt();
            return;
        case SoundCommand::Mute:
            m_muted = command.muted;
            if (m_muted) {
                halt();
            }
            return;
        case SoundCommand::Volume:
            m_volume = qBound(0, command.volumePercent, 100);
            m_backend->setVolume(m_volume);
            return;
        case SoundCommand::Ping:
        case SoundCommand::Invalid:
            return;
    }
}

void SoundPlayer::startOnce() {
    m_backend->setVolume(m_volume);
    QString error;
    if (!m_backend->start(m_clip, &error)) {
        // 没有声卡时同一个原因只记一次，照常按时长排，有了声卡（比如热插拔）下一遍就响。
        if (!m_backendFailed) {
            log(error);
        }
        m_backendFailed = true;
    } else {
        m_backendFailed = false;
    }
    ++m_played;
    const int duration = m_fixedMs > 0 ? m_fixedMs : m_clip.durationMs();
    m_timer.start(duration + m_gapMs);
}

void SoundPlayer::halt() {
    const bool was = m_playing;
    m_timer.stop();
    m_playing = false;
    m_level = SoundLevel::None;
    if (was) {
        m_backend->stop();
    }
}

void SoundPlayer::log(const QString &text) {
    if (m_logger) {
        m_logger(text);
        return;
    }
    QTextStream err(stderr);
    err.setCodec("UTF-8");
    err << QStringLiteral("arp_soundplay: ") << text << QStringLiteral("\n");
}

}  // namespace soundplay
}  // namespace arp
