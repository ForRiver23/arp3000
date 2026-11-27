#include "arp/soundplay/sound_backend.h"

#include <QFile>
#include <QTextStream>

namespace arp {
namespace soundplay {

SoundBackend::~SoundBackend() {}

void SoundBackend::setVolume(int volumePercent) { Q_UNUSED(volumePercent); }

QString NullBackend::name() const { return QStringLiteral("none"); }

bool NullBackend::start(const SoundClip &clip, QString *error) {
    Q_UNUSED(clip);
    Q_UNUSED(error);
    return true;
}

void NullBackend::stop() {}

RecordingBackend::RecordingBackend(const QString &file) : m_file(file), m_volume(100) {}

QString RecordingBackend::name() const { return QStringLiteral("record"); }

bool RecordingBackend::start(const SoundClip &clip, QString *error) {
    Q_UNUSED(error);
    record(QStringLiteral("start ") + clip.source);
    return true;
}

void RecordingBackend::stop() { record(QStringLiteral("stop")); }

void RecordingBackend::setVolume(int volumePercent) {
    const int clamped = qBound(0, volumePercent, 100);
    if (m_volume != clamped) {
        m_volume = clamped;
        record(QStringLiteral("volume %1").arg(clamped));
    }
}

QStringList RecordingBackend::events() const { return m_events; }

int RecordingBackend::volume() const { return m_volume; }

int RecordingBackend::startCount() const {
    int count = 0;
    for (int i = 0; i < m_events.size(); ++i) {
        count += m_events.at(i).startsWith(QLatin1String("start ")) ? 1 : 0;
    }
    return count;
}

void RecordingBackend::record(const QString &line) {
    m_events.append(line);
    if (m_file.isEmpty()) {
        return;
    }
    QFile file(m_file);
    if (file.open(QIODevice::Append | QIODevice::Text)) {
        QTextStream out(&file);
        out.setCodec("UTF-8");
        out << line << QLatin1Char('\n');
    }
}

}  // namespace soundplay
}  // namespace arp
