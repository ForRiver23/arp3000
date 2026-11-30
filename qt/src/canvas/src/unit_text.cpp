#include "arp/canvas/unit_text.h"

namespace arp {
namespace canvas {

QString displayUnitText(const QString &text)
{
    const QChar celsius(0x2103);
    const QChar fahrenheit(0x2109);
    if (!text.contains(celsius) && !text.contains(fahrenheit)) {
        return text;
    }
    QString shown = text;
    shown.replace(celsius, QString(QChar(0x00B0)) + QLatin1Char('C'));
    shown.replace(fahrenheit, QString(QChar(0x00B0)) + QLatin1Char('F'));
    return shown;
}

} // namespace canvas
} // namespace arp
