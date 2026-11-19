#include "arp/ui/csv_text.h"

namespace arp {
namespace ui {

QString csvField(const QString &text)
{
    if (!text.contains(QLatin1Char(',')) && !text.contains(QLatin1Char('"'))
        && !text.contains(QLatin1Char('\n')) && !text.contains(QLatin1Char('\r'))) {
        return text;
    }
    QString quoted = text;
    quoted.replace(QLatin1Char('"'), QLatin1String("\"\""));
    return QLatin1Char('"') + quoted + QLatin1Char('"');
}

QString csvLine(const QStringList &fields)
{
    QStringList escaped;
    for (int i = 0; i < fields.size(); ++i) {
        escaped.append(csvField(fields.at(i)));
    }
    return escaped.join(QLatin1Char(','));
}

bool splitCsvLine(const QString &line, QStringList *fields)
{
    fields->clear();
    QString current;
    bool quoted = false;
    for (int i = 0; i < line.size(); ++i) {
        const QChar ch = line.at(i);
        if (quoted) {
            if (ch == QLatin1Char('"')) {
                if (i + 1 < line.size() && line.at(i + 1) == QLatin1Char('"')) {
                    current.append(ch);
                    ++i;
                } else {
                    quoted = false;
                }
            } else {
                current.append(ch);
            }
        } else if (ch == QLatin1Char('"')) {
            quoted = true;
        } else if (ch == QLatin1Char(',')) {
            fields->append(current);
            current.clear();
        } else {
            current.append(ch);
        }
    }
    fields->append(current);
    return !quoted;
}

} // namespace ui
} // namespace arp
