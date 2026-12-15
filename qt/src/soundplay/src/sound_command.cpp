#include "arp/soundplay/sound_command.h"

#include <QList>

namespace arp {
namespace soundplay {

QString soundLevelKey(SoundLevel level) {
    switch (level) {
        case SoundLevel::Accident:
            return QStringLiteral("accident");
        case SoundLevel::Forecast:
            return QStringLiteral("forecast");
        case SoundLevel::Notice:
            return QStringLiteral("notice");
        case SoundLevel::None:
            break;
    }
    return QStringLiteral("none");
}

bool soundLevelFromKey(const QString &key, SoundLevel *level) {
    const SoundLevel all[] = {SoundLevel::None, SoundLevel::Notice, SoundLevel::Forecast,
                              SoundLevel::Accident};
    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); ++i) {
        if (soundLevelKey(all[i]) == key) {
            *level = all[i];
            return true;
        }
    }
    return false;
}

SoundCommand SoundCommand::play(SoundLevel level, int repeat, const QString &file) {
    SoundCommand command;
    command.kind = Play;
    command.level = level;
    command.repeat = repeat < 0 ? 0 : repeat;
    QString clean = file;
    clean.remove(QLatin1Char('\r'));
    clean.remove(QLatin1Char('\n'));
    command.file = clean;
    return command;
}

SoundCommand SoundCommand::stop() {
    SoundCommand command;
    command.kind = Stop;
    return command;
}

SoundCommand SoundCommand::mute(bool on) {
    SoundCommand command;
    command.kind = Mute;
    command.muted = on;
    return command;
}

SoundCommand SoundCommand::volume(int percent) {
    SoundCommand command;
    command.kind = Volume;
    command.volumePercent = qBound(0, percent, 100);
    return command;
}

SoundCommand SoundCommand::ping() {
    SoundCommand command;
    command.kind = Ping;
    return command;
}

QByteArray SoundCommand::encode() const {
    switch (kind) {
        case Play: {
            QByteArray line =
                "play " + soundLevelKey(level).toUtf8() + ' ' + QByteArray::number(repeat);
            if (!file.isEmpty()) {
                // 文件名放在最后，里面可以有空格；剥除换行符防止单行协议命令注入。
                QString clean = file;
                clean.remove(QLatin1Char('\r'));
                clean.remove(QLatin1Char('\n'));
                if (!clean.isEmpty()) {
                    line += ' ' + clean.toUtf8();
                }
            }
            return line + '\n';
        }
        case Stop:
            return "stop\n";
        case Mute:
            return muted ? "mute on\n" : "mute off\n";
        case Volume:
            return "volume " + QByteArray::number(qBound(0, volumePercent, 100)) + '\n';
        case Ping:
            return "ping\n";
        case Invalid:
            break;
    }
    return QByteArray();
}

SoundCommand SoundCommand::decode(const QByteArray &line) {
    const QString text = QString::fromUtf8(line).trimmed();
    SoundCommand command;
    if (text == QLatin1String("stop")) {
        return stop();
    }
    if (text == QLatin1String("ping")) {
        return ping();
    }
    if (text == QLatin1String("mute on") || text == QLatin1String("mute off")) {
        return mute(text.endsWith(QLatin1String("on")));
    }
    if (text.startsWith(QLatin1String("volume "))) {
        bool ok = false;
        const int percent = text.mid(7).trimmed().toInt(&ok);
        if (ok && percent >= 0 && percent <= 100) {
            return volume(percent);
        }
        return command;
    }
    if (!text.startsWith(QLatin1String("play "))) {
        return command;
    }
    const QString rest = text.mid(5);
    const QString levelKey = rest.section(QLatin1Char(' '), 0, 0);
    bool ok = false;
    const int repeat = rest.section(QLatin1Char(' '), 1, 1).toInt(&ok);
    SoundLevel level = SoundLevel::None;
    if (!ok || repeat < 0 || !soundLevelFromKey(levelKey, &level)) {
        return command;
    }
    return play(level, repeat, rest.section(QLatin1Char(' '), 2));
}

QString soundSocketName(const QString &instance) {
    return QStringLiteral("arp_soundplay_") +
           (instance.isEmpty() ? QStringLiteral("main") : instance);
}

}  // namespace soundplay
}  // namespace arp
