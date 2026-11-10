#ifndef ARP_RUN_PALETTE_H
#define ARP_RUN_PALETTE_H

#include <QApplication>
#include <QColor>
#include <QFont>
#include <QFontDatabase>
#include <QPalette>
#include <QStyle>
#include <QStyleFactory>
#include <QWidget>

/* Native Fusion + QPalette only. No QSS, no setStyleSheet. */
namespace run_palette {

inline QColor paper() { return QColor(239, 237, 230); }
inline QColor surface() { return QColor(247, 245, 240); }
inline QColor altRow() { return QColor(237, 233, 225); }
inline QColor ink() { return QColor(44, 42, 38); }
inline QColor muted() { return QColor(92, 88, 80); }
inline QColor alarmBg() { return QColor(244, 214, 212); }
inline QColor alarmFg() { return QColor(142, 28, 28); }
inline QColor lowBg() { return QColor(243, 226, 196); }
inline QColor lowFg() { return QColor(122, 74, 0); }
inline QColor maintBg() { return QColor(213, 220, 227); }
inline QColor maintFg() { return QColor(61, 82, 102); }
inline int gap() { return 4; }

inline QString fontFamily()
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

inline void apply(QApplication *app)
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

inline void tone(QWidget *widget, const QColor &bg, const QColor &fg, bool on)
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
    widget->setPalette(palette);
    widget->update();
}

} // namespace run_palette

#endif
