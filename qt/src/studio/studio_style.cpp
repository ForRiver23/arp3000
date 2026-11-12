#include "studio_style.h"

#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"
#include "arp/ui/status_tone.h"

#include <QApplication>
#include <QFont>
#include <QFontMetrics>
#include <QFormLayout>
#include <QHeaderView>
#include <QLayout>
#include <QPalette>
#include <QStyle>
#include <QTableView>

namespace arp {
namespace studio {

int StudioStyle::pointSize() {
    return arp::ui::Metrics::bodyPointSize();
}

QString StudioStyle::fontFamily() {
    return arp::ui::Metrics::fontFamily();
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
    if (tone == StudioTone::Alarm) {
        return arp::ui::StatusColors::background(arp::ui::StatusTone::Alarm, true);
    }
    if (tone == StudioTone::Maintenance) {
        return arp::ui::StatusColors::background(arp::ui::StatusTone::Maintenance, true);
    }
    return QColor();
}

QColor StudioStyle::foreground(StudioTone tone) {
    if (tone == StudioTone::Alarm) {
        return arp::ui::StatusColors::foreground(arp::ui::StatusTone::Alarm, true);
    }
    if (tone == StudioTone::Maintenance) {
        return arp::ui::StatusColors::foreground(arp::ui::StatusTone::Maintenance, true);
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
    arp::ui::Palette::apply(app);
    g_fusionApplied = app->style() != nullptr
        && QString::fromLatin1(app->style()->metaObject()->className()).contains(QLatin1String("Fusion"));
}

void StudioStyle::polish(QLayout* layout) {
    if (layout == nullptr) {
        return;
    }
    const int space = arp::ui::Metrics::gap();
    layout->setSpacing(space);
    layout->setContentsMargins(space, space, space, space);
    QFormLayout* form = qobject_cast<QFormLayout*>(layout);
    if (form != nullptr) {
        form->setHorizontalSpacing(space * 2);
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
    view->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    // 表头用面板色底、加粗，与数据行分开；行号对配置没有意义，记录有自己的编号列。
    QPalette header = view->horizontalHeader()->palette();
    header.setColor(QPalette::Button, arp::ui::Palette::panel());
    header.setColor(QPalette::Window, arp::ui::Palette::panel());
    view->horizontalHeader()->setPalette(header);
    view->horizontalHeader()->setFont(arp::ui::Metrics::font(arp::ui::Metrics::bodyPointSize(), true));
    view->verticalHeader()->setVisible(false);
    view->verticalHeader()->setDefaultSectionSize(arp::ui::Metrics::rowHeight(metrics));
    view->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void StudioStyle::applyTone(QWidget* widget, StudioTone tone) {
    if (widget == nullptr) {
        return;
    }
    const QColor fill = background(tone);
    widget->setProperty("tone", toneKey(tone));
    if (!fill.isValid()) {
        widget->setAutoFillBackground(false);
        widget->setPalette(QApplication::palette());
    } else {
        widget->setAutoFillBackground(true);
        QPalette palette = QApplication::palette();
        palette.setColor(QPalette::Window, fill);
        palette.setColor(QPalette::WindowText, foreground(tone));
        widget->setPalette(palette);
    }
    widget->update();
}

}  // namespace studio
}  // namespace arp
