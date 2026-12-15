#include "arp/soundplay/sound_clip.h"

#include <QDataStream>
#include <QFile>
#include <QtEndian>

#include <cmath>

namespace arp {
namespace soundplay {

namespace {

const int kToneRate = 16000;
const double kTwoPi = 6.283185307179586;
const qint64 kMaxWavBytes = 32LL * 1024LL * 1024LL;

void setWavError(QString *error, const QString &text) {
    if (error != nullptr) {
        *error = text;
    }
}

quint32 readU32(const QByteArray &bytes, int at) {
    return qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(bytes.constData() + at));
}

quint16 readU16(const QByteArray &bytes, int at) {
    return qFromLittleEndian<quint16>(reinterpret_cast<const uchar *>(bytes.constData() + at));
}

void appendU32(QByteArray *bytes, quint32 value) {
    uchar raw[4];
    qToLittleEndian(value, raw);
    bytes->append(reinterpret_cast<const char *>(raw), 4);
}

void appendU16(QByteArray *bytes, quint16 value) {
    uchar raw[2];
    qToLittleEndian(value, raw);
    bytes->append(reinterpret_cast<const char *>(raw), 2);
}

/* 一段正弦（frequency 为 0 时是静音），两头各 5 ms 渐入渐出，免得咔哒声。 */
void appendTone(QByteArray *pcm, double frequency, int ms) {
    const int samples = kToneRate * ms / 1000;
    const int fade = kToneRate * 5 / 1000;
    for (int i = 0; i < samples; ++i) {
        double gain = 0.4;
        if (i < fade) {
            gain *= double(i) / fade;
        } else if (samples - i < fade) {
            gain *= double(samples - i) / fade;
        }
        const double value =
            frequency > 0.0 ? std::sin(kTwoPi * frequency * i / kToneRate) * gain : 0.0;
        const qint16 sample = static_cast<qint16>(value * 32767.0);
        uchar raw[2];
        qToLittleEndian(sample, raw);
        pcm->append(reinterpret_cast<const char *>(raw), 2);
    }
}

QByteArray wavOf(const SoundClip &clip) {
    QByteArray wav;
    wav.append("RIFF");
    appendU32(&wav, 36 + clip.pcm.size());
    wav.append("WAVEfmt ");
    appendU32(&wav, 16);
    appendU16(&wav, 1);
    appendU16(&wav, quint16(clip.channels));
    appendU32(&wav, quint32(clip.sampleRate));
    appendU32(&wav, quint32(clip.sampleRate * clip.bytesPerFrame()));
    appendU16(&wav, quint16(clip.bytesPerFrame()));
    appendU16(&wav, quint16(clip.bitsPerSample));
    wav.append("data");
    appendU32(&wav, clip.pcm.size());
    wav.append(clip.pcm);
    return wav;
}

}  // namespace

bool SoundClip::isValid() const {
    return sampleRate > 0 && channels > 0 && bitsPerSample > 0 && !pcm.isEmpty();
}

int SoundClip::bytesPerFrame() const { return channels * bitsPerSample / 8; }

int SoundClip::durationMs() const {
    const qint64 rate = qint64(sampleRate) * bytesPerFrame();
    return rate <= 0 ? 0 : int(qint64(pcm.size()) * 1000 / rate);
}

SoundClip SoundClip::scaled(int volumePercent) const {
    const int clamped = qBound(0, volumePercent, 100);
    if (!isValid() || clamped >= 100) {
        return *this;
    }
    SoundClip out = *this;
    const double factor = clamped / 100.0;
    if (bitsPerSample == 16) {
        const int count = pcm.size() / 2;
        QByteArray buf(count * 2, 0);
        for (int i = 0; i < count; ++i) {
            const qint16 s = qFromLittleEndian<qint16>(
                reinterpret_cast<const uchar *>(pcm.constData() + i * 2));
            const int v = qBound(-32768, qRound(s * factor), 32767);
            qToLittleEndian<qint16>(static_cast<qint16>(v),
                                    reinterpret_cast<uchar *>(buf.data() + i * 2));
        }
        out.pcm = buf;
    } else if (bitsPerSample == 8) {
        QByteArray buf(pcm.size(), 0);
        for (int i = 0; i < pcm.size(); ++i) {
            const int centered = static_cast<unsigned char>(pcm.at(i)) - 128;
            const int v = qBound(0, 128 + qRound(centered * factor), 255);
            buf[i] = static_cast<char>(static_cast<unsigned char>(v));
        }
        out.pcm = buf;
    }
    out.wav = wavOf(out);
    return out;
}

bool SoundClip::parseWav(const QByteArray &bytes, SoundClip *clip, QString *error) {
    if (clip == nullptr) {
        setWavError(error, QStringLiteral("目标对象为空"));
        return false;
    }
    if (bytes.size() > kMaxWavBytes) {
        setWavError(error, QStringLiteral("WAV 文件超出大小上限"));
        return false;
    }
    if (bytes.size() < 12 || !bytes.startsWith("RIFF") || bytes.mid(8, 4) != "WAVE") {
        setWavError(error, QStringLiteral("不是 WAV 文件"));
        return false;
    }
    SoundClip parsed;
    bool haveFormat = false;
    int at = 12;
    while (at + 8 <= bytes.size()) {
        const QByteArray id = bytes.mid(at, 4);
        const quint32 size = readU32(bytes, at + 4);
        const int body = at + 8;
        if (quint64(body) + size > quint64(bytes.size())) {
            break;
        }
        if (id == "fmt " && size >= 16) {
            if (readU16(bytes, body) != 1) {
                setWavError(error, QStringLiteral("只支持未压缩的 PCM WAV"));
                return false;
            }
            parsed.channels = readU16(bytes, body + 2);
            parsed.sampleRate = int(readU32(bytes, body + 4));
            parsed.bitsPerSample = readU16(bytes, body + 14);
            haveFormat = true;
        } else if (id == "data") {
            parsed.pcm = bytes.mid(body, int(size));
        }
        at = body + int(size) + int(size % 2);
    }
    if (!haveFormat || parsed.pcm.isEmpty()) {
        setWavError(error, QStringLiteral("WAV 文件缺少格式或数据段"));
        return false;
    }
    if ((parsed.bitsPerSample != 8 && parsed.bitsPerSample != 16) || parsed.channels < 1 ||
        parsed.channels > 2 || parsed.sampleRate <= 0) {
        setWavError(error, QStringLiteral("只支持 8 位或 16 位、单声道或立体声的 WAV"));
        return false;
    }
    parsed.wav = bytes;
    *clip = parsed;
    return true;
}

bool SoundClip::loadWav(const QString &path, SoundClip *clip, QString *error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        setWavError(error, QStringLiteral("打不开 %1：%2").arg(path, file.errorString()));
        return false;
    }
    if (file.size() > kMaxWavBytes) {
        setWavError(error, QStringLiteral("%1：WAV 文件超出大小上限").arg(path));
        return false;
    }
    QString parseErr;
    if (!parseWav(file.readAll(), clip, &parseErr)) {
        setWavError(error, path + QStringLiteral("：") + parseErr);
        return false;
    }
    clip->source = path;
    return true;
}

SoundClip SoundClip::tone(SoundLevel level) {
    SoundClip clip;
    clip.sampleRate = kToneRate;
    clip.channels = 1;
    clip.bitsPerSample = 16;
    switch (level) {
        case SoundLevel::Accident:
            for (int i = 0; i < 2; ++i) {
                appendTone(&clip.pcm, 880.0, 250);
                appendTone(&clip.pcm, 660.0, 250);
            }
            break;
        case SoundLevel::Forecast:
            appendTone(&clip.pcm, 1000.0, 200);
            appendTone(&clip.pcm, 0.0, 100);
            appendTone(&clip.pcm, 1000.0, 200);
            break;
        case SoundLevel::Notice:
        case SoundLevel::None:
            appendTone(&clip.pcm, 600.0, 150);
            break;
    }
    clip.wav = wavOf(clip);
    clip.source = QStringLiteral("内置") + soundLevelKey(level);
    return clip;
}

}  // namespace soundplay
}  // namespace arp
