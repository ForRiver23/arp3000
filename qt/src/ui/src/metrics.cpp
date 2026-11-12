#include "arp/ui/metrics.h"

#include <QApplication>
#include <QFont>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QStringList>

namespace arp {
namespace ui {

QString Metrics::fontFamily()
{
    const QStringList preferred = QStringList()
        << QStringLiteral("Microsoft YaHei UI")
        << QStringLiteral("Microsoft YaHei")
        << QStringLiteral("WenQuanYi Micro Hei")
        << QStringLiteral("Noto Sans CJK SC");
    const QStringList installed = QFontDatabase().families();
    for (int i = 0; i < preferred.size(); ++i) {
        if (installed.contains(preferred.at(i))) {
            return preferred.at(i);
        }
    }
    return QStringLiteral("Sans Serif");
}

int Metrics::bodyPointSize()
{
    return 10;
}

int Metrics::smallPointSize()
{
    return 9;
}

int Metrics::titlePointSize()
{
    return 13;
}

int Metrics::gap()
{
    return 4;
}

QFont Metrics::font(int pointSize, bool bold)
{
    QFont font = QApplication::font();
    font.setPointSize(pointSize);
    font.setBold(bold);
    return font;
}

int Metrics::rowHeight(const QFontMetrics &metrics)
{
    return metrics.height() + 6;
}

void Metrics::applyFont(QApplication *app)
{
    if (app == nullptr) {
        return;
    }
    QFont font(fontFamily());
    font.setPointSize(bodyPointSize());
    font.setStyleHint(QFont::SansSerif, QFont::PreferAntialias);
    app->setFont(font);
}

} // namespace ui
} // namespace arp
