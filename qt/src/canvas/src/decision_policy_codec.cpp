#include "arp_canvas/decision_policy_codec.h"

namespace arp {
namespace canvas {

namespace {

QString formatState(int state, const DecisionStateEffect &effect)
{
    const QString color = effect.fillColor.isValid()
        ? effect.fillColor.name(QColor::HexRgb).mid(1)
        : QString::fromLatin1("none");
    return QString::fromLatin1("%1|v=%2,c=%3,b=%4,l=%5,f=%6")
        .arg(state)
        .arg(effect.visible ? 1 : 0)
        .arg(color)
        .arg(effect.blink ? 1 : 0)
        .arg(effect.lampOn ? 1 : 0)
        .arg(effect.morphFileId);
}

bool parseIntField(const QString &token, const QString &key, int *value)
{
    if (!token.startsWith(key)) {
        return false;
    }
    const QStringList parts = token.split('=');
    if (parts.size() != 2) {
        return false;
    }
    bool ok = false;
    const int parsed = parts.at(1).toInt(&ok);
    if (!ok) {
        return false;
    }
    *value = parsed;
    return true;
}

bool parseLongField(const QString &token, const QString &key, qint64 *value)
{
    if (!token.startsWith(key)) {
        return false;
    }
    const QStringList parts = token.split('=');
    if (parts.size() != 2) {
        return false;
    }
    bool ok = false;
    const qint64 parsed = parts.at(1).toLongLong(&ok);
    if (!ok) {
        return false;
    }
    *value = parsed;
    return true;
}

} // namespace

QString DecisionPolicyCodec::encodeRemark(const DecisionStateEffect &state0, const DecisionStateEffect &state1)
{
    return formatState(0, state0) + QLatin1Char(';') + formatState(1, state1);
}

bool DecisionPolicyCodec::decodeRemark(const QString &remark, int state, DecisionStateEffect *out)
{
    if (out == 0 || remark.isEmpty()) {
        return false;
    }
    const QStringList chunks = remark.split(QLatin1Char(';'), QString::SkipEmptyParts);
    for (int i = 0; i < chunks.size(); ++i) {
        const QStringList headTail = chunks.at(i).split(QLatin1Char('|'));
        if (headTail.size() != 2) {
            continue;
        }
        bool ok = false;
        const int chunkState = headTail.at(0).toInt(&ok);
        if (!ok || chunkState != state) {
            continue;
        }
        DecisionStateEffect effect;
        const QStringList fields = headTail.at(1).split(QLatin1Char(','), QString::SkipEmptyParts);
        for (int f = 0; f < fields.size(); ++f) {
            int iv = 0;
            qint64 lv = 0;
            if (parseIntField(fields.at(f), QString::fromLatin1("v"), &iv)) {
                effect.visible = iv != 0;
            } else if (parseIntField(fields.at(f), QString::fromLatin1("b"), &iv)) {
                effect.blink = iv != 0;
            } else if (parseIntField(fields.at(f), QString::fromLatin1("l"), &iv)) {
                effect.lampOn = iv != 0;
            } else if (parseLongField(fields.at(f), QString::fromLatin1("f"), &lv)) {
                effect.morphFileId = lv;
            } else if (fields.at(f).startsWith(QLatin1String("c="))) {
                const QString hex = fields.at(f).mid(2);
                if (hex == QLatin1String("none")) {
                    effect.fillColor = QColor();
                } else {
                    effect.fillColor = QColor(QString::fromLatin1("#") + hex);
                }
            }
        }
        *out = effect;
        return true;
    }
    return false;
}

QString DecisionPolicyCodec::sqlEscapeRemark(const QString &remark)
{
    QString escaped = remark;
    return escaped.replace(QLatin1Char('\''), QLatin1String("''"));
}

} // namespace canvas
} // namespace arp
