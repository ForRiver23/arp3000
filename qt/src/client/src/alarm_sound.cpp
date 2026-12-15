#include "alarm_sound.h"

#include "arp/soundplay/sound_channel.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSettings>

namespace arp {
namespace client {

namespace {

int indexOf(SoundLevel level) { return qBound(0, static_cast<int>(level), 3); }

}  // namespace

SoundLevel soundLevelOf(AlarmCategory category) {
    switch (category) {
        case AlarmCategory::Accident:
            return SoundLevel::Accident;
        case AlarmCategory::Forecast:
        case AlarmCategory::OverLimit:
            return SoundLevel::Forecast;
        case AlarmCategory::Notice:
        case AlarmCategory::Cos:
            return SoundLevel::Notice;
        default:
            break;
    }
    return SoundLevel::None;
}

QList<AlarmCategory> categoriesOf(SoundLevel level) {
    QList<AlarmCategory> categories;
    for (int i = 0; i < kAlarmCategoryCount; ++i) {
        const AlarmCategory category = alarmCategoryAt(i);
        if (category != AlarmCategory::Overview && soundLevelOf(category) == level) {
            categories << category;
        }
    }
    return categories;
}

bool flashes(AlarmCategory category) { return soundLevelOf(category) != SoundLevel::None; }

QString soundLevelTitle(SoundLevel level) {
    switch (level) {
        case SoundLevel::Accident:
            return QCoreApplication::translate("arp::client::AlarmSound", "事故");
        case SoundLevel::Forecast:
            return QCoreApplication::translate("arp::client::AlarmSound", "预告、越限");
        case SoundLevel::Notice:
            return QCoreApplication::translate("arp::client::AlarmSound", "告知、变位");
        case SoundLevel::None:
            break;
    }
    return QString();
}

AlarmSoundSettings::AlarmSoundSettings() : m_muted(false), m_volume(kDefaultVolume) {
    const QList<SoundLevel> all = levels();
    for (int i = 0; i < all.size(); ++i) {
        m_levels[indexOf(all.at(i))] = defaults(all.at(i));
    }
}

LevelSetting AlarmSoundSettings::defaults(SoundLevel level) {
    LevelSetting setting;
    if (level == SoundLevel::Accident) {
        setting.sound = true;
        setting.repeat = 0;
        setting.popup = true;
    } else if (level == SoundLevel::Forecast) {
        setting.sound = true;
        setting.repeat = 3;
    }
    return setting;
}

QList<SoundLevel> AlarmSoundSettings::levels() {
    return QList<SoundLevel>() << SoundLevel::Accident << SoundLevel::Forecast
                               << SoundLevel::Notice;
}

QString AlarmSoundSettings::defaultPath() {
    const QDir bin(QCoreApplication::applicationDirPath());
    return QDir::cleanPath(bin.absoluteFilePath(QStringLiteral("../conf/alarm_sound.ini")));
}

LevelSetting AlarmSoundSettings::level(SoundLevel level) const { return m_levels[indexOf(level)]; }

void AlarmSoundSettings::setLevel(SoundLevel level, const LevelSetting &setting) {
    m_levels[indexOf(level)] = setting;
}

bool AlarmSoundSettings::muted() const { return m_muted; }

void AlarmSoundSettings::setMuted(bool muted) { m_muted = muted; }

int AlarmSoundSettings::volume() const { return m_volume; }

void AlarmSoundSettings::setVolume(int percent) { m_volume = qBound(0, percent, 100); }

bool AlarmSoundSettings::load(const QString &path) {
    if (!QFileInfo::exists(path)) {
        return true;
    }
    QSettings ini(path, QSettings::IniFormat);
    ini.setIniCodec("UTF-8");
    const QList<SoundLevel> all = levels();
    for (int i = 0; i < all.size(); ++i) {
        const LevelSetting fallback = defaults(all.at(i));
        ini.beginGroup(arp::soundplay::soundLevelKey(all.at(i)));
        LevelSetting setting;
        setting.sound = ini.value(QStringLiteral("sound"), fallback.sound).toBool();
        setting.file = ini.value(QStringLiteral("file"), fallback.file).toString();
        bool ok = false;
        setting.repeat = ini.value(QStringLiteral("repeat"), fallback.repeat).toInt(&ok);
        if (!ok || setting.repeat < 0) {
            setting.repeat = fallback.repeat;
        }
        setting.popup = ini.value(QStringLiteral("popup"), fallback.popup).toBool();
        ini.endGroup();
        m_levels[indexOf(all.at(i))] = setting;
    }
    m_muted = ini.value(QStringLiteral("general/muted"), false).toBool();
    bool volOk = false;
    const int vol = ini.value(QStringLiteral("general/volume"), kDefaultVolume).toInt(&volOk);
    m_volume = volOk ? qBound(0, vol, 100) : kDefaultVolume;
    return ini.status() == QSettings::NoError;
}

bool AlarmSoundSettings::save(const QString &path, QString *error) const {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSettings ini(path, QSettings::IniFormat);
    ini.setIniCodec("UTF-8");
    const QList<SoundLevel> all = levels();
    for (int i = 0; i < all.size(); ++i) {
        const LevelSetting &setting = m_levels[indexOf(all.at(i))];
        ini.beginGroup(arp::soundplay::soundLevelKey(all.at(i)));
        ini.setValue(QStringLiteral("sound"), setting.sound);
        ini.setValue(QStringLiteral("file"), setting.file);
        ini.setValue(QStringLiteral("repeat"), setting.repeat);
        ini.setValue(QStringLiteral("popup"), setting.popup);
        ini.endGroup();
    }
    ini.setValue(QStringLiteral("general/muted"), m_muted);
    ini.setValue(QStringLiteral("general/volume"), m_volume);
    ini.sync();
    if (ini.status() != QSettings::NoError) {
        if (error != nullptr) {
            *error = QCoreApplication::translate("arp::client::AlarmSound", "写不进 %1").arg(path);
        }
        return false;
    }
    return true;
}

SoundSink::~SoundSink() {}

ChannelSoundSink::ChannelSoundSink(arp::soundplay::SoundChannel *channel)
    : m_channel(channel), m_muted(false), m_volume(AlarmSoundSettings::kDefaultVolume) {}

void ChannelSoundSink::send(const arp::soundplay::SoundCommand &command) {
    if (command.kind == arp::soundplay::SoundCommand::Mute) {
        m_muted = command.muted;
    } else if (command.kind == arp::soundplay::SoundCommand::Volume) {
        m_volume = qBound(0, command.volumePercent, 100);
    } else if (!m_channel->isConnected()) {
        m_channel->send(arp::soundplay::SoundCommand::mute(m_muted));
        m_channel->send(arp::soundplay::SoundCommand::volume(m_volume));
    }
    m_channel->send(command);
}

void NullSoundSink::send(const arp::soundplay::SoundCommand &command) { Q_UNUSED(command); }

AlarmSoundController::AlarmSoundController(AlarmModel *model, AlarmSoundSettings *settings,
                                           SoundSink *sink, QObject *parent)
    : QObject(parent),
      m_model(model),
      m_settings(settings),
      m_sink(sink),
      m_playing(SoundLevel::None) {
    m_finiteTimer.setSingleShot(true);
    connect(&m_finiteTimer, &QTimer::timeout, this, [this]() { m_playing = SoundLevel::None; });
    connect(m_model, &AlarmModel::countsChanged, this, [this]() { onCountsChanged(); });
    m_sink->send(arp::soundplay::SoundCommand::mute(m_settings->muted()));
    m_sink->send(arp::soundplay::SoundCommand::volume(m_settings->volume()));
}

void AlarmSoundController::setSink(SoundSink *sink) {
    m_sink = sink;
    m_sink->send(arp::soundplay::SoundCommand::mute(m_settings->muted()));
    m_sink->send(arp::soundplay::SoundCommand::volume(m_settings->volume()));
}

int AlarmSoundController::unacked(SoundLevel level) const {
    int count = 0;
    const QList<AlarmCategory> categories = categoriesOf(level);
    for (int i = 0; i < categories.size(); ++i) {
        count += m_model->unackedCount(categories.at(i));
    }
    return count;
}

void AlarmSoundController::eventsArrived(const QList<AlarmEvent> &events) {
    SoundLevel highest = SoundLevel::None;
    bool popup = false;
    for (int i = 0; i < events.size(); ++i) {
        if (events.at(i).acked) {
            continue;
        }
        const SoundLevel level = soundLevelOf(events.at(i).category);
        if (level == SoundLevel::None) {
            continue;
        }
        const LevelSetting setting = m_settings->level(level);
        popup = popup || setting.popup;
        if (setting.sound && static_cast<int>(level) > static_cast<int>(highest)) {
            highest = level;
        }
    }
    // 比正在响的低就不打断（事故响着时来了预告，事故接着响）。
    if (highest != SoundLevel::None && !m_settings->muted() &&
        static_cast<int>(highest) >= static_cast<int>(m_playing)) {
        const LevelSetting setting = m_settings->level(highest);
        m_sink->send(arp::soundplay::SoundCommand::play(highest, setting.repeat, setting.file));
        m_playing = highest;
        if (setting.repeat > 0) {
            m_finiteTimer.start(qBound(1000, setting.repeat * 1000, 60000));
        } else {
            m_finiteTimer.stop();
        }
    }
    if (popup) {
        emit popupRequested();
    }
}

/* 正在响的那一级全部确认（在告警窗确认，或点画面上的图元确认）后停下。 */
void AlarmSoundController::onCountsChanged() {
    if (m_playing != SoundLevel::None && unacked(m_playing) == 0) {
        m_finiteTimer.stop();
        m_sink->send(arp::soundplay::SoundCommand::stop());
        m_playing = SoundLevel::None;
    }
}

void AlarmSoundController::setMuted(bool muted) {
    m_settings->setMuted(muted);
    m_sink->send(arp::soundplay::SoundCommand::mute(muted));
    if (muted) {
        m_finiteTimer.stop();
        m_playing = SoundLevel::None;
    }
}

bool AlarmSoundController::isMuted() const { return m_settings->muted(); }

void AlarmSoundController::setVolume(int percent) {
    m_settings->setVolume(percent);
    m_sink->send(arp::soundplay::SoundCommand::volume(m_settings->volume()));
}

int AlarmSoundController::volume() const { return m_settings->volume(); }

void AlarmSoundController::silence() {
    m_finiteTimer.stop();
    m_sink->send(arp::soundplay::SoundCommand::stop());
    m_playing = SoundLevel::None;
}

void AlarmSoundController::testSound(SoundLevel level) {
    const LevelSetting setting = m_settings->level(level);
    m_sink->send(arp::soundplay::SoundCommand::play(level, 1, setting.file));
}

SoundLevel AlarmSoundController::playingLevel() const { return m_playing; }

bool AlarmSoundController::wantsPopup() const {
    const QList<SoundLevel> all = AlarmSoundSettings::levels();
    for (int i = 0; i < all.size(); ++i) {
        if (m_settings->level(all.at(i)).popup && unacked(all.at(i)) > 0) {
            return true;
        }
    }
    return false;
}

bool AlarmSoundController::wantsFlash() const {
    const QList<SoundLevel> all = AlarmSoundSettings::levels();
    for (int i = 0; i < all.size(); ++i) {
        if (unacked(all.at(i)) > 0) {
            return true;
        }
    }
    return false;
}

}  // namespace client
}  // namespace arp
