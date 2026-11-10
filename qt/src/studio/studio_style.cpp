#include "studio_style.h"

#include <QApplication>
#include <QFont>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLayout>
#include <QPalette>
#include <QStyle>
#include <QStyleFactory>
#include <QTableView>

namespace arp {
namespace studio {

int StudioStyle::pointSize() {
    return 10;
}

QString StudioStyle::fontFamily() {
    QStringList preferred;
    preferred << QString::fromLatin1("WenQuanYi Micro Hei");
    preferred << QString::fromLatin1("Noto Sans CJK SC");
    preferred << QString::fromLatin1("Noto Sans CJK JP");
    preferred << QString::fromLatin1("Droid Sans Fallback");
    preferred << QString::fromLatin1("Source Han Sans SC");
    const QStringList have = QFontDatabase().families();
    for (int i = 0; i < preferred.size(); ++i) {
        if (have.contains(preferred.at(i))) {
            return preferred.at(i);
        }
    }
    return QString::fromLatin1("Sans Serif");
}

int StudioStyle::gap() {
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

int StudioStyle::textWidth(const QString& text) {
    const QFontMetrics metrics(QApplication::font());
#if QT_VERSION >= QT_VERSION_CHECK(5, 11, 0)
    return metrics.horizontalAdvance(text);
#else
    return metrics.width(text);
#endif
}

int StudioStyle::fieldWidth() {
    return textWidth(QString::fromLatin1("00000000000000000000"));
}

QColor StudioStyle::background(StudioTone tone) {
    if (tone == StudioTone::Normal) {
        return QColor(0xd9, 0xef, 0xd9);
    }
    if (tone == StudioTone::Alarm) {
        return QColor(0xf6, 0xc9, 0xc9);
    }
    if (tone == StudioTone::Maintenance) {
        return QColor(0xf8, 0xe7, 0xb0);
    }
    return QColor();
}

QColor StudioStyle::foreground(StudioTone tone) {
    if (tone == StudioTone::Normal) {
        return QColor(0x14, 0x52, 0x14);
    }
    if (tone == StudioTone::Alarm) {
        return QColor(0x6d, 0x12, 0x12);
    }
    if (tone == StudioTone::Maintenance) {
        return QColor(0x6a, 0x52, 0x00);
    }
    return QColor();
}

QString StudioStyle::toneKey(StudioTone tone) {
    if (tone == StudioTone::Normal) {
        return QString::fromLatin1("normal");
    }
    if (tone == StudioTone::Alarm) {
        return QString::fromLatin1("alarm");
    }
    if (tone == StudioTone::Maintenance) {
        return QString::fromLatin1("maintenance");
    }
    return QString();
}

QString StudioStyle::styleSheet() {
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
    sheet += QString::fromLatin1(
                 "QWidget { font-family: \"%1\"; font-size: %2pt; }\n")
                 .arg(family)
                 .arg(point);
    sheet += QString::fromLatin1(
                 "QSplitter::handle { background: %1; }\n")
                 .arg(handle.name());
    const StudioTone tones[] = {
        StudioTone::Normal, StudioTone::Alarm, StudioTone::Maintenance};
    for (int i = 0; i < 3; ++i) {
        const StudioTone tone = tones[i];
        sheet += QString::fromLatin1(
                     "QLabel[tone=\"%1\"] { background-color: %2; color: %3; }\n")
                     .arg(toneKey(tone), background(tone).name(), foreground(tone).name());
    }
    return sheet;
}

namespace {

bool g_fusionApplied = false;

}  // namespace

bool StudioStyle::fusionApplied() {
    return g_fusionApplied;
}

void StudioStyle::apply(QApplication* app) {
    if (app == nullptr) {
        return;
    }
    QStyle* fusion = QStyleFactory::create(QString::fromLatin1("Fusion"));
    if (fusion != nullptr) {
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

void StudioStyle::polish(QLayout* layout) {
    if (layout == nullptr) {
        return;
    }
    const int space = 2;
    layout->setSpacing(space);
    layout->setContentsMargins(space, space, space, space);
    QFormLayout* form = qobject_cast<QFormLayout*>(layout);
    if (form != nullptr) {
        form->setHorizontalSpacing(space);
        form->setVerticalSpacing(space);
        form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    }
}

void StudioStyle::prepareView(QTableView* view) {
    if (view == nullptr) {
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
    view->setSelectionMode(QAbstractItemView::SingleSelection);
    view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    view->setAlternatingRowColors(true);
    view->setWordWrap(false);
    view->setSortingEnabled(false);
    view->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    view->horizontalHeader()->setStretchLastSection(false);
    view->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    view->horizontalHeader()->setDefaultSectionSize(column);
    view->verticalHeader()->setDefaultSectionSize(row);
    view->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void StudioStyle::applyTone(QWidget* widget, StudioTone tone) {
    if (widget == nullptr) {
        return;
    }
    if (tone == StudioTone::None) {
        widget->setProperty("tone", QString());
        widget->setAutoFillBackground(false);
    } else {
        widget->setProperty("tone", toneKey(tone));
        widget->setAutoFillBackground(true);
        QPalette palette = QApplication::palette();
        palette.setColor(QPalette::Window, background(tone));
        palette.setColor(QPalette::WindowText, foreground(tone));
        widget->setPalette(palette);
    }
    if (widget->style() != nullptr) {
        widget->style()->unpolish(widget);
        widget->style()->polish(widget);
    }
    if (tone == StudioTone::None) {
        widget->setPalette(QApplication::palette());
    }
    widget->update();
}

}  // namespace studio
}  // namespace arp

