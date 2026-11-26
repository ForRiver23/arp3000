#include "arp/ui/palette.h"

#include "arp/ui/metrics.h"
#include "arp/ui/style.h"

#include <QApplication>
#include <QToolTip>

namespace arp {
namespace ui {

QColor Palette::window()
{
    return QColor(29, 35, 43);
}

QColor Palette::base()
{
    return QColor(20, 26, 33);
}

QColor Palette::text()
{
    return QColor(216, 224, 234);
}

QColor Palette::button()
{
    return QColor(38, 48, 57);
}

QColor Palette::highlight()
{
    return QColor(45, 95, 143);
}

QColor Palette::muted()
{
    return QColor(125, 138, 153);
}

QColor Palette::accent()
{
    return QColor(45, 95, 143);
}

QPalette Palette::monitorPalette()
{
    QPalette palette;
    const QColor disabledText(93, 105, 119);
    const QColor alternate(26, 33, 41);
    const QColor light(51, 64, 76);
    const QColor dark(13, 17, 23);
    const QColor shadow(5, 7, 10);

    struct Entry {
        QPalette::ColorRole role;
        QColor active;
    };
    const Entry entries[] = {
        {QPalette::Window, window()},
        {QPalette::WindowText, text()},
        {QPalette::Base, base()},
        {QPalette::AlternateBase, alternate},
        {QPalette::Text, text()},
        {QPalette::Button, button()},
        {QPalette::ButtonText, text()},
        {QPalette::BrightText, QColor(255, 255, 255)},
        {QPalette::Highlight, highlight()},
        {QPalette::HighlightedText, QColor(255, 255, 255)},
        {QPalette::ToolTipBase, button()},
        {QPalette::ToolTipText, text()},
        {QPalette::PlaceholderText, muted()},
        {QPalette::Link, QColor(111, 182, 255)},
        {QPalette::LinkVisited, QColor(165, 143, 255)},
        {QPalette::Light, light},
        {QPalette::Midlight, QColor(42, 52, 64)},
        {QPalette::Mid, QColor(58, 70, 84)},
        {QPalette::Dark, dark},
        {QPalette::Shadow, shadow},
    };
    const int count = int(sizeof(entries) / sizeof(entries[0]));
    for (int i = 0; i < count; ++i) {
        palette.setColor(QPalette::Active, entries[i].role, entries[i].active);
        palette.setColor(QPalette::Inactive, entries[i].role, entries[i].active);
        palette.setColor(QPalette::Disabled, entries[i].role, entries[i].active);
    }
    palette.setColor(QPalette::Inactive, QPalette::Highlight, QColor(58, 78, 98));
    palette.setColor(QPalette::Disabled, QPalette::Highlight, QColor(52, 60, 70));
    palette.setColor(QPalette::Disabled, QPalette::WindowText, disabledText);
    palette.setColor(QPalette::Disabled, QPalette::Text, disabledText);
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, disabledText);
    palette.setColor(QPalette::Disabled, QPalette::HighlightedText, disabledText);
    palette.setColor(QPalette::Disabled, QPalette::Base, QColor(24, 29, 36));
    palette.setColor(QPalette::Disabled, QPalette::Button, QColor(31, 38, 46));
    return palette;
}

void Palette::apply(QApplication *app)
{
    if (app == nullptr) {
        return;
    }
    app->setStyle(new Style);
    app->setPalette(monitorPalette());
    // 提示框的调色板 Qt 另取系统的，不跟程序调色板走，这里一起设。
    QToolTip::setPalette(monitorPalette());
    Metrics::applyFont(app);
}

QColor Palette::paperHighlight()
{
    return QColor(204, 228, 247);
}

QColor Palette::classicSelection()
{
    return QColor(98, 140, 178);
}

void Palette::applyClassicSelection(QApplication *app)
{
    if (app == nullptr) {
        return;
    }
    QPalette palette = app->palette();
    const QPalette::ColorGroup groups[] = {QPalette::Active, QPalette::Inactive};
    for (size_t i = 0; i < sizeof(groups) / sizeof(groups[0]); ++i) {
        palette.setColor(groups[i], QPalette::Highlight, classicSelection());
        palette.setColor(groups[i], QPalette::HighlightedText, QColor(255, 255, 255));
    }
    app->setPalette(palette);
}

QColor Palette::paperMuted()
{
    return QColor(110, 110, 110);
}

QPalette Palette::paperPalette()
{
    QPalette palette;
    const QColor white(255, 255, 255);
    const QColor black(0, 0, 0);
    const QColor face(240, 240, 240);
    const QColor disabledText(150, 150, 150);

    struct Entry {
        QPalette::ColorRole role;
        QColor active;
    };
    const Entry entries[] = {
        {QPalette::Window, face},
        {QPalette::WindowText, black},
        {QPalette::Base, white},
        {QPalette::AlternateBase, QColor(246, 246, 246)},
        {QPalette::Text, black},
        {QPalette::Button, face},
        {QPalette::ButtonText, black},
        {QPalette::BrightText, white},
        {QPalette::Highlight, paperHighlight()},
        {QPalette::HighlightedText, black},
        // 提示框白底（同菜单），不用 Windows 经典的淡黄
        // （用户 2026-11-26「图标统一风格重新设计」）。
        {QPalette::ToolTipBase, white},
        {QPalette::ToolTipText, black},
        {QPalette::PlaceholderText, paperMuted()},
        {QPalette::Link, QColor(0, 84, 166)},
        {QPalette::LinkVisited, QColor(102, 51, 153)},
        {QPalette::Light, white},
        {QPalette::Midlight, QColor(227, 227, 227)},
        {QPalette::Mid, QColor(180, 180, 180)},
        {QPalette::Dark, QColor(160, 160, 160)},
        {QPalette::Shadow, QColor(105, 105, 105)},
    };
    const int count = int(sizeof(entries) / sizeof(entries[0]));
    for (int i = 0; i < count; ++i) {
        palette.setColor(QPalette::Active, entries[i].role, entries[i].active);
        palette.setColor(QPalette::Inactive, entries[i].role, entries[i].active);
        palette.setColor(QPalette::Disabled, entries[i].role, entries[i].active);
    }
    palette.setColor(QPalette::Inactive, QPalette::Highlight, QColor(225, 225, 225));
    palette.setColor(QPalette::Disabled, QPalette::Highlight, QColor(225, 225, 225));
    palette.setColor(QPalette::Disabled, QPalette::WindowText, disabledText);
    palette.setColor(QPalette::Disabled, QPalette::Text, disabledText);
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, disabledText);
    palette.setColor(QPalette::Disabled, QPalette::HighlightedText, disabledText);
    palette.setColor(QPalette::Disabled, QPalette::Base, face);
    return palette;
}

void Palette::applyPaper(QApplication *app)
{
    if (app == nullptr) {
        return;
    }
    app->setStyle(new Style);
    app->setPalette(paperPalette());
    // 提示框的调色板 Qt 另取系统的（Windows 上是淡黄），不跟程序调色板走，这里一起设。
    QToolTip::setPalette(paperPalette());
    Metrics::applyFont(app);
}

bool Palette::isPaper(const QPalette &palette)
{
    return palette.color(QPalette::Active, QPalette::Window).lightness() >= 128;
}

QColor Palette::clockFace()
{
    return QColor(0, 0, 0);
}

QColor Palette::clockInk()
{
    return QColor(0, 230, 0);
}

} // namespace ui
} // namespace arp
