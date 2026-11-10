#include "commcfg_style.h"

#include <QApplication>
#include <QFont>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QGroupBox>
#include <QHeaderView>
#include <QLayout>
#include <QPalette>
#include <QStyle>
#include <QStyleFactory>
#include <QTableView>

namespace arp {
namespace commcfg {

namespace {

bool g_fusionApplied = false;

} // namespace

int CommCfgStyle::pointSize()
{
    return 10;
}

QString CommCfgStyle::fontFamily()
{
    QStringList preferred;
    preferred << QString::fromUtf8("WenQuanYi Micro Hei");
    preferred << QString::fromUtf8("Noto Sans CJK SC");
    preferred << QString::fromUtf8("Noto Sans CJK JP");
    preferred << QString::fromUtf8("Droid Sans Fallback");
    preferred << QString::fromUtf8("Source Han Sans SC");
    const QStringList have = QFontDatabase().families();
    for (int i = 0; i < preferred.size(); ++i) {
        if (have.contains(preferred.at(i))) {
            return preferred.at(i);
        }
    }
    return QString::fromUtf8("Sans Serif");
}

int CommCfgStyle::gap()
{
    const int height = QFontMetrics(QApplication::font()).height();
    if (height <= 1) {
        return 1;
    }
    const int space = height / 3;
    if (space < 1) {
        return 1;
    }
    return space;
}

int CommCfgStyle::fieldWidth()
{
    const QFontMetrics metrics(QApplication::font());
#if QT_VERSION >= QT_VERSION_CHECK(5, 11, 0)
    return metrics.horizontalAdvance(QString::fromLatin1("00000000000000000000"));
#else
    return metrics.width(QString::fromLatin1("00000000000000000000"));
#endif
}

QColor CommCfgStyle::background(CommCfgTone tone)
{
    if (tone == CommCfgToneNormal) {
        return QColor(0xd9, 0xef, 0xd9);
    }
    if (tone == CommCfgToneAlarm) {
        return QColor(0xf6, 0xc9, 0xc9);
    }
    if (tone == CommCfgToneMaintenance) {
        return QColor(0xf8, 0xe7, 0xb0);
    }
    return QColor();
}

QColor CommCfgStyle::foreground(CommCfgTone tone)
{
    if (tone == CommCfgToneNormal) {
        return QColor(0x14, 0x52, 0x14);
    }
    if (tone == CommCfgToneAlarm) {
        return QColor(0x6d, 0x12, 0x12);
    }
    if (tone == CommCfgToneMaintenance) {
        return QColor(0x6a, 0x52, 0x00);
    }
    return QColor();
}

QString CommCfgStyle::toneKey(CommCfgTone tone)
{
    if (tone == CommCfgToneNormal) {
        return QString::fromLatin1("normal");
    }
    if (tone == CommCfgToneAlarm) {
        return QString::fromLatin1("alarm");
    }
    if (tone == CommCfgToneMaintenance) {
        return QString::fromLatin1("maintenance");
    }
    return QString();
}

QString CommCfgStyle::styleSheet()
{
    const QFont font = QApplication::font();
    QString family = font.family();
    if (family.isEmpty()) {
        family = fontFamily();
    }
    int point = font.pointSize();
    if (point <= 0) {
        point = pointSize();
    }
    const QColor handle(180, 186, 190);
    QString sheet;
    sheet += QString::fromUtf8(
                 "QWidget { font-family: \"%1\"; font-size: %2pt; }\n")
                 .arg(family)
                 .arg(point);
    sheet += QString::fromUtf8(
                 "QSplitter::handle { background: %1; }\n")
                 .arg(handle.name());
    const CommCfgTone tones[] = {
        CommCfgToneNormal, CommCfgToneAlarm, CommCfgToneMaintenance};
    for (int i = 0; i < 3; ++i) {
        const CommCfgTone tone = tones[i];
        sheet += QString::fromUtf8(
                     "QLabel[tone=\"%1\"] { background-color: %2; color: %3; }\n")
                     .arg(toneKey(tone), background(tone).name(), foreground(tone).name());
    }
    sheet += QString::fromUtf8(
        "QLineEdit[readOnly=\"true\"][role=\"address\"] { color: palette(mid); }\n");
    return sheet;
}

bool CommCfgStyle::fusionApplied()
{
    return g_fusionApplied;
}

void CommCfgStyle::apply(QApplication *app)
{
    if (!app) {
        return;
    }
    QStyle *fusion = QStyleFactory::create(QString::fromLatin1("Fusion"));
    if (fusion) {
        app->setStyle(fusion);
        g_fusionApplied = true;
    }
    QFont font(fontFamily());
    font.setPointSize(pointSize());
    font.setStyleHint(QFont::SansSerif, QFont::PreferAntialias);
    app->setFont(font);
    QPalette palette = app->palette();
    palette.setColor(QPalette::AlternateBase, QColor(245, 247, 248));
    app->setPalette(palette);
    app->setStyleSheet(styleSheet());
}

void CommCfgStyle::polish(QLayout *layout)
{
    if (!layout) {
        return;
    }
    const int space = 1;
    layout->setSpacing(space);
    layout->setContentsMargins(space, space, space, space);
}

void CommCfgStyle::tightenGroup(QGroupBox *box)
{
    if (!box) {
        return;
    }
    if (box->layout()) {
        box->layout()->setSpacing(1);
        box->layout()->setContentsMargins(2, 1, 2, 1);
    }
}

void CommCfgStyle::prepareDataGrid(QTableView *view)
{
    if (!view) {
        return;
    }
    const QFontMetrics metrics(view->font());
    int column = metrics.averageCharWidth() * 14;
    if (column < metrics.averageCharWidth()) {
        column = metrics.averageCharWidth();
    }
    int row = metrics.height() + metrics.height() / 2;
    if (row < metrics.height()) {
        row = metrics.height();
    }
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    view->setAlternatingRowColors(true);
    view->setWordWrap(false);
    view->setSortingEnabled(false);
    view->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    view->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    view->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    view->horizontalHeader()->setTextElideMode(Qt::ElideNone);
    view->horizontalHeader()->setStretchLastSection(false);
    view->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    view->horizontalHeader()->setDefaultSectionSize(column);
    view->verticalHeader()->setDefaultSectionSize(row);
    view->setMinimumSize(0, 0);
    view->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void CommCfgStyle::applyTone(QWidget *widget, CommCfgTone tone)
{
    if (!widget) {
        return;
    }
    if (tone == CommCfgToneNone) {
        widget->setProperty("tone", QString());
        widget->setAutoFillBackground(false);
        widget->setPalette(QApplication::palette());
    } else {
        widget->setProperty("tone", toneKey(tone));
        widget->setAutoFillBackground(true);
        QPalette palette = QApplication::palette();
        palette.setColor(QPalette::Window, background(tone));
        palette.setColor(QPalette::WindowText, foreground(tone));
        widget->setPalette(palette);
    }
    if (widget->style()) {
        widget->style()->unpolish(widget);
        widget->style()->polish(widget);
    }
    widget->update();
}

} // namespace commcfg
} // namespace arp
