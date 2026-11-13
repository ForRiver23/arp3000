#include "commcfg_style.h"

#include <QAbstractItemView>
#include <QFontMetrics>
#include <QGroupBox>
#include <QHeaderView>
#include <QLayout>
#include <QTableView>

namespace arp {
namespace commcfg {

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

} // namespace commcfg
} // namespace arp
