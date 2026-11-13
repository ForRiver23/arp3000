#include "realtime_style.h"

#include <QApplication>
#include <QFont>
#include <QHeaderView>
#include <QPalette>
#include <QPushButton>
#include <QTableView>
#include <QWidget>

namespace arp {

QColor realtimeAlarmBackground()
{
    return QColor(253, 226, 226);
}

QColor realtimeAlarmForeground()
{
    return QColor(155, 28, 28);
}

QColor realtimeLowAlarmBackground()
{
    return QColor(255, 236, 204);
}

QColor realtimeLowAlarmForeground()
{
    return QColor(122, 78, 0);
}

QPalette lightPaperPalette()
{
    QPalette palette;
    const QColor white(255, 255, 255);
    const QColor black(0, 0, 0);
    const QColor line(220, 220, 220);
    const QColor disabledText(128, 128, 128);
    const QPalette::ColorRole roles[] = {
        QPalette::Window,
        QPalette::WindowText,
        QPalette::Base,
        QPalette::AlternateBase,
        QPalette::Text,
        QPalette::Button,
        QPalette::ButtonText,
        QPalette::BrightText,
        QPalette::Highlight,
        QPalette::HighlightedText,
        QPalette::ToolTipBase,
        QPalette::ToolTipText,
        QPalette::PlaceholderText,
        QPalette::Light,
        QPalette::Midlight,
        QPalette::Mid,
        QPalette::Dark,
        QPalette::Shadow
    };
    const QColor colors[] = {
        white,
        black,
        white,
        QColor(245, 245, 245),
        black,
        white,
        black,
        black,
        line,
        black,
        white,
        black,
        QColor(120, 120, 120),
        white,
        QColor(245, 245, 245),
        line,
        QColor(180, 180, 180),
        QColor(160, 160, 160)
    };
    const int count = int(sizeof(roles) / sizeof(roles[0]));
    for (int i = 0; i < count; ++i) {
        palette.setColor(roles[i], colors[i]);
        palette.setColor(QPalette::Disabled, roles[i], colors[i]);
    }
    palette.setColor(QPalette::Disabled, QPalette::WindowText, disabledText);
    palette.setColor(QPalette::Disabled, QPalette::Text, disabledText);
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, disabledText);
    return palette;
}

void applyRealtimeChrome(QApplication *application)
{
    application->setStyle(QStringLiteral("Fusion"));
    QFont font(QStringLiteral("WenQuanYi Micro Hei"));
    font.setPointSize(10);
    font.setStyleHint(QFont::SansSerif);
    application->setFont(font);
    application->setPalette(lightPaperPalette());
}

void applyRealtimePaper(QWidget *root)
{
    if (root == 0) {
        return;
    }
    const QPalette paper = lightPaperPalette();
    root->setAutoFillBackground(true);
    root->setPalette(paper);
    const QList<QWidget *> widgets = root->findChildren<QWidget *>();
    for (int i = 0; i < widgets.size(); ++i) {
        QWidget *widget = widgets.at(i);
        widget->setPalette(paper);
        if (qobject_cast<QTableView *>(widget) != 0) {
            styleRealtimeTable(qobject_cast<QTableView *>(widget));
        }
        if (qobject_cast<QPushButton *>(widget) != 0) {
            QPushButton *button = qobject_cast<QPushButton *>(widget);
            if (button->objectName() == QLatin1String("executeButton")) {
                styleRealtimeButton(button, RealtimeButtonRole::Execute);
            } else if (button->objectName() == QLatin1String("cancelButton")) {
                styleRealtimeButton(button, RealtimeButtonRole::Cancel);
            } else if (button->objectName() == QLatin1String("selectButton")) {
                styleRealtimeButton(button, RealtimeButtonRole::Select);
            }
        }
    }
}

void styleRealtimeTable(QTableView *view)
{
    if (view == 0) {
        return;
    }
    QPalette body = lightPaperPalette();
    view->setPalette(body);
    view->horizontalHeader()->setPalette(body);
    if (view->verticalHeader() != 0) {
        view->verticalHeader()->setPalette(body);
    }
}

void styleRealtimeButton(QPushButton *button, RealtimeButtonRole role)
{
    if (button == 0) {
        return;
    }
    QPalette palette = button->palette();
    QFont font = button->font();
    palette.setColor(QPalette::Button, QColor(255, 255, 255));
    palette.setColor(QPalette::ButtonText, QColor(0, 0, 0));
    palette.setColor(QPalette::Window, QColor(255, 255, 255));
    palette.setColor(QPalette::WindowText, QColor(0, 0, 0));
    switch (role) {
    case RealtimeButtonRole::Select:
    case RealtimeButtonRole::Execute:
        font.setBold(true);
        break;
    case RealtimeButtonRole::Cancel:
        font.setBold(false);
        break;
    }
    button->setPalette(palette);
    button->setFont(font);
}

} // namespace arp
