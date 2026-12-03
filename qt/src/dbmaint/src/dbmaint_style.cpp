#include "dbmaint_style.h"

#include <QAbstractItemView>
#include <QAbstractScrollArea>
#include <QApplication>
#include <QFontMetrics>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLayout>
#include <QPushButton>
#include <QTableView>
#include <QVBoxLayout>

#include "arp/ui/metrics.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/text_role.h"
#include "arp/ui/widgets.h"

namespace arp {
namespace dbmaint {

int DbMaintStyle::gap()
{
    return ui::Metrics::gap();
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

QVBoxLayout *DbMaintStyle::page(QWidget *page)
{
    QVBoxLayout *layout = new QVBoxLayout(page);
    const int space = gap();
    layout->setContentsMargins(space * 4, space * 3, space * 4, space * 3);
    layout->setSpacing(space * 2);
    return layout;
}

void DbMaintStyle::polish(QLayout *layout)
{
    if (layout == 0) {
        return;
    }
    const int space = gap();
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(space * 2);
    QFormLayout *form = qobject_cast<QFormLayout *>(layout);
    if (form != 0) {
        form->setHorizontalSpacing(space * 3);
        form->setVerticalSpacing(space * 2);
        form->setRowWrapPolicy(QFormLayout::DontWrapRows);
        form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
        form->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
        form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    }
}

int DbMaintStyle::columnWidth()
{
    return textWidth(QString(40, QChar(0x4e2d)));
}

QWidget *DbMaintStyle::column(QLayout *layout, QWidget *parent)
{
    QWidget *box = new QWidget(parent);
    box->setLayout(layout);
    box->setMaximumWidth(columnWidth());
    return box;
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
    // 列宽按内容（有上限），最后一列不拉满，表格右边多出来的宽度留空。
    view->horizontalHeader()->setStretchLastSection(false);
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

QLabel *DbMaintStyle::title(const QString &text, QWidget *parent)
{
    QLabel *label = new QLabel(text, parent);
    ui::TextRoles::apply(label, ui::TextRole::Title);
    QFont font = label->font();
    font.setPointSize(font.pointSize() + 2);
    label->setFont(font);
    label->setWordWrap(true);
    return label;
}

/* 说明、结果用 WrapLabel：页在滚动区里，QScrollArea 不按换行后的高度分配，普通的换行标签会被挤扁。 */
QLabel *DbMaintStyle::hint(const QString &text, QWidget *parent)
{
    QLabel *label = new ui::WrapLabel(text, parent);
    ui::TextRoles::apply(label, ui::TextRole::Hint);
    label->setWordWrap(true);
    label->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    return label;
}

QLabel *DbMaintStyle::result(QWidget *parent)
{
    QLabel *label = new ui::WrapLabel(QString(), parent);
    label->setMargin(gap());
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    return label;
}

QPushButton *DbMaintStyle::button(const QString &text, bool primary, QWidget *parent)
{
    QPushButton *button = new QPushButton(text, parent);
    if (primary) {
        ui::CommandButton::applyRole(button, ui::CommandRole::Primary);
    }
    button->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
    return button;
}

void DbMaintStyle::showResult(QLabel *label, bool ok, const QString &text)
{
    if (label == nullptr) {
        return;
    }
    label->setText(text);
    ui::StatusColors::apply(label, ok ? ui::StatusTone::Normal : ui::StatusTone::Alarm);
}

} // namespace dbmaint
} // namespace arp
