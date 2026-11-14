#include "arp/config/comm_mount.h"

#include <QtCore/QRegularExpression>
#include <QtCore/QStringList>

namespace arp {
namespace config {

namespace {

const QChar kSeparator(QLatin1Char(';'));

/* 一段是不是「键=值」，是的话取出键（去掉两边空白）。 */
bool keyOfToken(const QString &token, QString *key) {
    static const QRegularExpression pattern(QStringLiteral("^\\s*([A-Z0-9_]+)\\s*="));
    const QRegularExpressionMatch match = pattern.match(token);
    if (!match.hasMatch()) {
        return false;
    }
    *key = match.captured(1);
    return true;
}

} // namespace

int portIndexOfUnit(const UnitMount &unit, const QVector<PortMount> &ports) {
    if (unit.hasPortLogicId) {
        for (int i = 0; i < ports.size(); ++i) {
            if (ports.at(i).PORTLOGICID == unit.PORTLOGICID) {
                return i;
            }
        }
    }
    if (!unit.hasSectId || !unit.hasMainPortInSectId) {
        return -1;
    }
    for (int i = 0; i < ports.size(); ++i) {
        const PortMount &port = ports.at(i);
        if (port.NODEALIAID == unit.NODEALIAID && port.SECTID == unit.SECTID
            && port.PORTINSECTID == unit.MAINPORTINSECTID) {
            return i;
        }
    }
    return -1;
}

QHash<QString, QString> resInfoValues(const QString &text) {
    QHash<QString, QString> values;
    const QStringList tokens = text.split(kSeparator);
    for (int i = 0; i < tokens.size(); ++i) {
        QString key;
        if (keyOfToken(tokens.at(i), &key) && !values.contains(key)) {
            values.insert(key, tokens.at(i).section(QLatin1Char('='), 1).trimmed());
        }
    }
    return values;
}

QString setResInfoValue(const QString &text, const QString &key, const QString &value) {
    QStringList tokens = text.isEmpty() ? QStringList() : text.split(kSeparator);
    const QString item = key + QLatin1Char('=') + value.trimmed();
    for (int i = 0; i < tokens.size(); ++i) {
        QString tokenKey;
        if (keyOfToken(tokens.at(i), &tokenKey) && tokenKey == key) {
            if (value.trimmed().isEmpty()) {
                tokens.removeAt(i);
            } else {
                tokens[i] = item;
            }
            return tokens.join(kSeparator);
        }
    }
    if (!value.trimmed().isEmpty()) {
        tokens.append(item);
    }
    return tokens.join(kSeparator);
}

bool resInfoFits(const QString &text) {
    return text.toUtf8().size() <= kResInfoMaxBytes;
}

} // namespace config
} // namespace arp
