#include "palette.h"

#include <QApplication>
#include <QFont>
#include <QFontDatabase>
#include <QPalette>
#include <QStringList>
#include <QStyle>
#include <QStyleFactory>
#include <QWidget>

namespace arp {
namespace client {

QColor Palette::paper()
{
    return QColor(239, 237, 230);
}

QColor Palette::surface()
{
    return QColor(247, 245, 240);
}

QColor Palette::altRow()
{
    return QColor(237, 233, 225);
}

QColor Palette::ink()
{
    return QColor(44, 42, 38);
}

QColor Palette::alarmBg()
{
    return QColor(244, 214, 212);
}

QColor Palette::alarmFg()
{
    return QColor(142, 28, 28);
}

QColor Palette::lowBg()
{
    return QColor(243, 226, 196);
}

QColor Palette::lowFg()
{
    return QColor(122, 74, 0);
}

QColor Palette::maintBg()
{
    return QColor(213, 220, 227);
}

QColor Palette::maintFg()
{
    return QColor(61, 82, 102);
}

int Palette::gap()
{
    return 4;
}

QString Palette::fontFamily()
{
    const QStringList preferred = QStringList()
        << QString::fromLatin1("WenQuanYi Micro Hei")
        << QString::fromLatin1("Noto Sans CJK SC")
        << QString::fromLatin1("Droid Sans Fallback");
    const QStringList have = QFontDatabase().families();
    for (int i = 0; i < preferred.size(); ++i) {
        if (have.contains(preferred.at(i))) {
            return preferred.at(i);
        }
    }
    return QString::fromLatin1("Sans Serif");
}

void Palette::apply(QApplication *app)
{
    if (app == 0) {
        return;
    }
    QStyle *fusion = QStyleFactory::create(QString::fromLatin1("Fusion"));
    if (fusion != 0) {
        app->setStyle(fusion);
    }
    QFont font(fontFamily());
    font.setPointSize(10);
    font.setStyleHint(QFont::SansSerif, QFont::PreferAntialias);
    app->setFont(font);

    QPalette palette = app->palette();
    palette.setColor(QPalette::Window, paper());
    palette.setColor(QPalette::WindowText, ink());
    palette.setColor(QPalette::Base, surface());
    palette.setColor(QPalette::AlternateBase, altRow());
    palette.setColor(QPalette::Text, ink());
    palette.setColor(QPalette::Button, surface());
    palette.setColor(QPalette::ButtonText, ink());
    palette.setColor(QPalette::ToolTipBase, surface());
    palette.setColor(QPalette::ToolTipText, ink());
    palette.setColor(QPalette::Highlight, QColor(216, 211, 198));
    palette.setColor(QPalette::HighlightedText, ink());
    app->setPalette(palette);
}

void Palette::tone(QWidget *widget, const QColor &bg, const QColor &fg, bool on)
{
    if (widget == 0) {
        return;
    }
    if (!on) {
        widget->setAutoFillBackground(false);
        widget->setPalette(QApplication::palette());
        widget->update();
        return;
    }
    widget->setAutoFillBackground(true);
    QPalette palette = QApplication::palette();
    palette.setColor(QPalette::Window, bg);
    palette.setColor(QPalette::WindowText, fg);
    // 底栏「告警」是可点击的扁平按钮，文字走 ButtonText，底色走 Window（autoFillBackground）。
    palette.setColor(QPalette::Button, bg);
    palette.setColor(QPalette::ButtonText, fg);
    widget->setPalette(palette);
    widget->update();
}

} // namespace client
} // namespace arp
