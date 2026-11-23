#include "arp/canvas/decision_policy_codec.h"

namespace arp {
namespace canvas {

namespace {

#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
const Qt::SplitBehavior kSkipEmptyParts = Qt::SkipEmptyParts;
#else
const QString::SplitBehavior kSkipEmptyParts = QString::SkipEmptyParts;
#endif

QString formatState(int state, const DecisionStateEffect &effect)
{
    const QString color = effect.fillColor.isValid()
        ? effect.fillColor.name(QColor::HexRgb).mid(1)
        : QString::fromLatin1("none");
    QString text = QString::fromLatin1("%1|v=%2,c=%3,b=%4,l=%5,f=%6")
                       .arg(state)
                       .arg(effect.visible ? 1 : 0)
                       .arg(color)
                       .arg(effect.blink ? 1 : 0)
                       .arg(effect.lampOn ? 1 : 0)
                       .arg(effect.morphFileId);
    if (effect.strokeColor.isValid()) {
        text += QStringLiteral(",s=") + effect.strokeColor.name(QColor::HexRgb).mid(1);
    }
    return text;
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
    const QStringList chunks = remark.split(QLatin1Char(';'), kSkipEmptyParts);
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
        const QStringList fields = headTail.at(1).split(QLatin1Char(','), kSkipEmptyParts);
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
            } else if (fields.at(f).startsWith(QLatin1String("s="))) {
                effect.strokeColor = QColor(QString::fromLatin1("#") + fields.at(f).mid(2));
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

QString DecisionPolicyCodec::encodeRemarkV2(const QList<DecisionStateEffect> &states)
{
    QString out = QStringLiteral("v2");
    for (int i = 0; i < states.size() && i < 4; ++i) {
        out += QLatin1Char(';') + formatState(i, states.at(i));
    }
    return out;
}

QList<DecisionStateEffect> DecisionPolicyCodec::decodeRemarkV2(const QString &remark)
{
    QList<DecisionStateEffect> states;
    for (int state = 0; state < 4; ++state) {
        DecisionStateEffect effect;
        if (!decodeRemark(remark, state, &effect)) {
            /* 缺的状态：2 不定闪烁；3 品质无效灰色。 */
            if (state == 2) {
                effect.blink = true;
            } else if (state == 3) {
                effect.fillColor = QColor(138, 144, 153);
            }
        }
        states.append(effect);
    }
    return states;
}

QString DecisionPolicyCodec::sqlEscapeRemark(const QString &remark)
{
    QString escaped = remark;
    return escaped.replace(QLatin1Char('\''), QLatin1String("''"));
}

} // namespace canvas
} // namespace arp
