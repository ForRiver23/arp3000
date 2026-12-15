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
    return QColor(34, 86, 148);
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
    return QColor(217, 234, 252);
}

QColor Palette::classicSelection()
{
    return QColor(42, 102, 168);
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

QColor Palette::paperSuccess()
{
    return QColor(21, 128, 61);
}

QColor Palette::paperMuted()
{
    // 冷静石板灰：兼顾可读性与单色线条控件的灰阶约束（|R-G|、|G-B| 均不超过 10，灰度低于 128）。
    return QColor(102, 110, 120);
}

QPalette Palette::paperPalette()
{
    QPalette palette;
    const QColor white(255, 255, 255);
    const QColor black(0, 0, 0);
    // 建筑工程浅石板纸面体系：各中性灰通道差保持 <= 10，整体清透克制，与数据区纯白形成清晰层次。
    const QColor face(244, 246, 249);
    const QColor buttonFace(248, 249, 251);
    const QColor disabledText(148, 155, 165);

    struct Entry {
        QPalette::ColorRole role;
        QColor active;
    };
    const Entry entries[] = {
        {QPalette::Window, face},
        {QPalette::WindowText, black},
        {QPalette::Base, white},
        {QPalette::AlternateBase, QColor(246, 248, 251)},
        {QPalette::Text, black},
        {QPalette::Button, buttonFace},
        {QPalette::ButtonText, black},
        {QPalette::BrightText, white},
        {QPalette::Highlight, paperHighlight()},
        {QPalette::HighlightedText, black},
        // 提示框白底（同菜单），不用 Windows 经典的淡黄
        // （用户 2026-11-26「图标统一风格重新设计」）。
        {QPalette::ToolTipBase, white},
        {QPalette::ToolTipText, black},
        {QPalette::PlaceholderText, paperMuted()},
        {QPalette::Link, QColor(29, 95, 167)},
        {QPalette::LinkVisited, QColor(109, 64, 158)},
        {QPalette::Light, white},
        {QPalette::Midlight, QColor(232, 236, 242)},
        {QPalette::Mid, QColor(206, 212, 221)},
        {QPalette::Dark, QColor(156, 163, 173)},
        {QPalette::Shadow, QColor(102, 110, 120)},
    };
    const int count = int(sizeof(entries) / sizeof(entries[0]));
    for (int i = 0; i < count; ++i) {
        palette.setColor(QPalette::Active, entries[i].role, entries[i].active);
        palette.setColor(QPalette::Inactive, entries[i].role, entries[i].active);
        palette.setColor(QPalette::Disabled, entries[i].role, entries[i].active);
    }
    palette.setColor(QPalette::Inactive, QPalette::Highlight, QColor(227, 232, 239));
    palette.setColor(QPalette::Disabled, QPalette::Highlight, QColor(227, 232, 239));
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
    return QColor(18, 25, 36);
}

QColor Palette::iconInk()
{
    return QColor(0x30, 0x30, 0x30);
}

QColor Palette::iconInkFor(const QPalette &palette)
{
    return isPaper(palette) ? iconInk() : text();
}

QColor Palette::clockInk()
{
    return QColor(52, 211, 153);
}

} // namespace ui
} // namespace arp
