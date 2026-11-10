#include "dbmaint_style.h"

#include <QAbstractItemView>
#include <QAbstractScrollArea>
#include <QApplication>
#include <QFont>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QFormLayout>
#include <QHeaderView>
#include <QLayout>
#include <QPalette>
#include <QStyle>
#include <QStyleFactory>
#include <QTableView>

namespace arp {
namespace dbmaint {

int DbMaintStyle::pointSize()
{
    return 10;
}

QString DbMaintStyle::fontFamily()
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

int DbMaintStyle::gap()
{
    const int height = QFontMetrics(QApplication::font()).height();
    if (height <= 1) {
        return 4;
    }
    const int space = height / 6;
    if (space < 2) {
        return 2;
    }
    if (space > 4) {
        return 4;
    }
    return space;
}

int DbMaintStyle::textWidth(const QString &text)
{
    const QFontMetrics metrics(QApplication::font());
#if QT_VERSION >= QT_VERSION_CHECK(5, 11, 0)
    return metrics.horizontalAdvance(text);
#else
    return metrics.width(text);
#endif
}

QColor DbMaintStyle::background(Tone tone)
{
    if (tone == ToneNormal) {
        return QColor(0xd9, 0xef, 0xd9);
    }
    if (tone == ToneAlarm) {
        return QColor(0xf6, 0xc9, 0xc9);
    }
    if (tone == ToneMaintenance) {
        return QColor(0xf8, 0xe7, 0xb0);
    }
    return QColor();
}

QColor DbMaintStyle::foreground(Tone tone)
{
    if (tone == ToneNormal) {
        return QColor(0x14, 0x52, 0x14);
    }
    if (tone == ToneAlarm) {
        return QColor(0x6d, 0x12, 0x12);
    }
    if (tone == ToneMaintenance) {
        return QColor(0x6a, 0x52, 0x00);
    }
    return QColor();
}

QString DbMaintStyle::toneKey(Tone tone)
{
    if (tone == ToneNormal) {
        return QString::fromLatin1("normal");
    }
    if (tone == ToneAlarm) {
        return QString::fromLatin1("alarm");
    }
    if (tone == ToneMaintenance) {
        return QString::fromLatin1("maintenance");
    }
    return QString();
}

QString DbMaintStyle::styleSheet()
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
    sheet += QString::fromUtf8("QSplitter::handle { background: %1; }\n").arg(handle.name());
    sheet += QString::fromUtf8("QSplitter::handle:horizontal { width: 4px; }\n");
    sheet += QString::fromUtf8(
        "QWidget#arpDbmaintRoot { background: palette(window); }\n"
        "QLabel[role=\"title\"] { font-weight: bold; padding: 0; }\n"
        "QLabel[role=\"hint\"] { color: palette(mid); }\n"
        "QLabel[role=\"result\"] { padding: 2px 4px; }\n"
        "QLineEdit, QComboBox, QSpinBox, QDateTimeEdit {\n"
        "  min-height: 1.5em;\n"
        "  padding: 1px 4px;\n"
        "}\n"
        "QPushButton[role=\"primary\"] { padding: 2px 8px; }\n"
        "QPushButton { padding: 2px 6px; }\n"
        "QTableView {\n"
        "  gridline-color: palette(midlight);\n"
        "  selection-background-color: palette(highlight);\n"
        "}\n"
        "QHeaderView::section { padding: 2px 4px; }\n"
        "QTreeWidget { padding: 0px; }\n"
        "QProgressBar { min-height: 1.2em; text-align: center; }\n");
    const Tone tones[] = {ToneNormal, ToneAlarm, ToneMaintenance};
    for (int i = 0; i < 3; ++i) {
        const Tone tone = tones[i];
        sheet += QString::fromUtf8(
                     "QLabel[tone=\"%1\"] { background-color: %2; color: %3; }\n")
                     .arg(toneKey(tone), background(tone).name(), foreground(tone).name());
    }
    return sheet;
}

void DbMaintStyle::apply(QApplication *app)
{
    if (app == 0) {
        return;
    }
    QStyle *fusion = QStyleFactory::create(QString::fromLatin1("Fusion"));
    if (fusion != 0) {
        app->setStyle(fusion);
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

void DbMaintStyle::polish(QLayout *layout)
{
    if (layout == 0) {
        return;
    }
    const int space = gap();
    layout->setSpacing(space);
    layout->setContentsMargins(space, space, space, space);
    QFormLayout *form = qobject_cast<QFormLayout *>(layout);
    if (form != 0) {
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
        form->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
        form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    }
}

void DbMaintStyle::prepareView(QTableView *view)
{
    if (view == 0) {
        return;
    }
    const QFontMetrics metrics(view->font());
    const QString sample = QString::fromUtf8("中文表头示例");
#if QT_VERSION >= QT_VERSION_CHECK(5, 11, 0)
    int column = metrics.horizontalAdvance(sample);
    const int cap = metrics.horizontalAdvance(QString(40, QChar(0x4e2d)));
#else
    int column = metrics.width(sample);
    const int cap = metrics.width(QString(40, QChar(0x4e2d)));
#endif
    if (column < metrics.averageCharWidth() * 8) {
        column = metrics.averageCharWidth() * 8;
    }
    int row = metrics.height() + metrics.height() / 2;
    if (row < metrics.height()) {
        row = metrics.height();
    }
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->setSelectionMode(QAbstractItemView::SingleSelection);
    view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    view->setAlternatingRowColors(true);
    view->setWordWrap(false);
    view->setSortingEnabled(false);
    view->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    view->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    view->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    view->horizontalHeader()->setStretchLastSection(true);
    view->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    view->horizontalHeader()->setDefaultSectionSize(column);
    view->horizontalHeader()->setMaximumSectionSize(cap);
    view->horizontalHeader()->setMinimumSectionSize(metrics.averageCharWidth() * 4);
    view->verticalHeader()->setDefaultSectionSize(row);
    view->setSizeAdjustPolicy(QAbstractScrollArea::AdjustIgnored);
    QSizePolicy policy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    policy.setHorizontalStretch(1);
    policy.setVerticalStretch(1);
    view->setSizePolicy(policy);
    view->setMinimumSize(metrics.averageCharWidth() * 16, row * 5);
}

void DbMaintStyle::applyTone(QWidget *widget, Tone tone)
{
    if (widget == 0) {
        return;
    }
    if (tone == ToneNone) {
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
    if (widget->style() != 0) {
        widget->style()->unpolish(widget);
        widget->style()->polish(widget);
    }
    widget->update();
}

} // namespace dbmaint
} // namespace arp
