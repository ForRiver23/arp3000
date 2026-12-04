#include "arp/ui/widgets.h"

#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/style.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QBoxLayout>
#include <QColor>
#include <QFont>
#include <QFontComboBox>
#include <QHeaderView>
#include <QItemDelegate>
#include <QMessageBox>
#include <QPalette>
#include <QResizeEvent>
#include <QTreeWidget>
#include <QCoreApplication>

namespace arp {
namespace ui {

DataTable::DataTable(QWidget *parent)
    : QTableView(parent)
{
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setSelectionBehavior(QAbstractItemView::SelectRows);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setAlternatingRowColors(true);
    setWordWrap(false);
    verticalHeader()->setVisible(false);
    verticalHeader()->setDefaultSectionSize(Metrics::rowHeight(fontMetrics()));
}

void DataTable::fitColumns(QTableView *view, int minChars, int maxChars)
{
    if (view == nullptr || view->model() == nullptr) {
        return;
    }
    QHeaderView *header = view->horizontalHeader();
    header->setStretchLastSection(false);
    // QTableView 把 sizeHintForColumn 改成了受保护的，经基类调。
    const QAbstractItemView *items = view;
    const int chars = view->fontMetrics().averageCharWidth();
    // 表头字两边各空一个间距，不贴着格线；经典样子的表头自己已经留了（Style 的表头大小），
    // 不重复加。
    const Style *style = dynamic_cast<const Style *>(view->style());
    const int headerPadding = style != nullptr && style->classicLook() ? 0 : Metrics::gap() * 2;
    // 没有数据时量不出内容，只按表头量会挤成一排紧挨着的字（用户 2026-11-24）；一列各行都空着时
    // 也一样（还没填的 IP、地址）。先给一个放得下常见内容的宽度，有了数据再按内容量。
    const QAbstractItemModel *model = view->model();
    const int rows = model->rowCount(view->rootIndex());
    for (int c = 0; c < header->count(); ++c) {
        if (view->isColumnHidden(c) || header->sectionResizeMode(c) != QHeaderView::Interactive) {
            continue;
        }
        int want = qMax(items->sizeHintForColumn(c), header->sectionSizeHint(c) + headerPadding);
        bool blank = true;
        // 行很多时只看前面一段，量宽本来也只按看得见的行。
        for (int r = 0; r < rows && r < kBlankScanRows && blank; ++r) {
            blank = model->index(r, c, view->rootIndex()).data().toString().trimmed().isEmpty();
        }
        if (blank) {
            want = qMax(want, chars * kEmptyColumnChars);
        }
        header->resizeSection(c, qBound(chars * minChars, want, chars * maxChars));
    }
}

CommandButton::CommandButton(const QString &text, CommandRole role, QWidget *parent)
    : QPushButton(text, parent),
      m_role(role)
{
    applyRole(this, role);
}

void CommandButton::applyRole(QPushButton *button, CommandRole role)
{
    if (button == nullptr) {
        return;
    }
    const QWidget *parent = button->parentWidget();
    const QPalette inherited = parent != nullptr ? parent->palette() : QApplication::palette(button);
    const bool paper = Palette::isPaper(inherited);
    QPalette palette;
    QFont font = button->font();
    font.setBold(role != CommandRole::Cancel);
    // 角色色只给可用的按钮（活动、非活动两组）；不可用的按钮沿用调色板的灰字，一眼看得出不能点。
    const auto set = [&palette](QPalette::ColorRole colorRole, const QColor &color) {
        palette.setColor(QPalette::Active, colorRole, color);
        palette.setColor(QPalette::Inactive, colorRole, color);
    };
    switch (role) {
    case CommandRole::Primary:
        set(QPalette::Button, paper ? inherited.color(QPalette::Base) : Palette::accent());
        set(QPalette::ButtonText, paper ? inherited.color(QPalette::Text) : QColor(255, 255, 255));
        break;
    case CommandRole::Secondary:
        if (!paper) {
            set(QPalette::ButtonText, QColor(158, 195, 230));
        }
        break;
    case CommandRole::Cancel:
        if (!paper) {
            set(QPalette::Button, QColor(58, 47, 31));
            set(QPalette::ButtonText, QColor(255, 210, 122));
        }
        break;
    }
    button->setPalette(palette);
    button->setFont(font);
}

CommandRole CommandButton::commandRole() const
{
    return m_role;
}

StatusLabel::StatusLabel(const QString &text, QWidget *parent)
    : QLabel(text, parent),
      m_tone(StatusTone::Normal)
{
    setAutoFillBackground(true);
}

void StatusLabel::setTone(StatusTone tone, bool unrestored)
{
    m_tone = tone;
    StatusColors::apply(this, tone, unrestored);
}

WrapLabel::WrapLabel(const QString &text, QWidget *parent)
    : QLabel(text, parent)
{
    setWordWrap(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
}

void WrapLabel::resizeEvent(QResizeEvent *event)
{
    QLabel::resizeEvent(event);
    fitHeight();
}

void WrapLabel::changeEvent(QEvent *event)
{
    QLabel::changeEvent(event);
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange) {
        fitHeight();
    }
}

void WrapLabel::fitHeight()
{
    // 文字改了也要跟着变：setText 会触发重新布局和 resize，从而回到这里。
    const int needed = heightForWidth(qMax(1, width()));
    if (needed > 0 && needed != minimumHeight()) {
        setMinimumHeight(needed);
    }
}

StatusTone StatusLabel::tone() const
{
    return m_tone;
}

Panel::Panel(const QString &caption, QWidget *parent)
    : QFrame(parent),
      m_body(nullptr)
{
    setFrameShape(QFrame::StyledPanel);
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(Metrics::gap(), Metrics::gap(), Metrics::gap(), Metrics::gap());
    root->setSpacing(Metrics::gap());
    QLabel *title = new QLabel(caption, this);
    QFont titleFont = title->font();
    titleFont.setBold(true);
    title->setFont(titleFont);
    root->addWidget(title);
    m_body = new QVBoxLayout;
    m_body->setSpacing(Metrics::gap());
    root->addLayout(m_body);
}

QVBoxLayout *Panel::bodyLayout() const
{
    return m_body;
}

void Notice::warning(QWidget *parent, const QString &title, const QString &text)
{
    QMessageBox box(parent);
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle(title);
    box.setText(text);
    box.addButton(QCoreApplication::translate("arp::ui::Notice", "确定"), QMessageBox::AcceptRole);
    box.exec();
}

void Notice::information(QWidget *parent, const QString &title, const QString &text)
{
    QMessageBox box(parent);
    box.setIcon(QMessageBox::Information);
    box.setWindowTitle(title);
    box.setText(text);
    box.addButton(QCoreApplication::translate("arp::ui::Notice", "确定"), QMessageBox::AcceptRole);
    box.exec();
}

bool Notice::confirm(QWidget *parent, const QString &title, const QString &text)
{
    QMessageBox box(parent);
    box.setIcon(QMessageBox::Question);
    box.setWindowTitle(title);
    box.setText(text);
    QPushButton *ok = box.addButton(QCoreApplication::translate("arp::ui::Notice", "确定"), QMessageBox::AcceptRole);
    QPushButton *cancel =
        box.addButton(QCoreApplication::translate("arp::ui::Notice", "取消"), QMessageBox::RejectRole);
    box.setDefaultButton(cancel);
    box.exec();
    return box.clickedButton() == ok;
}

bool Notice::confirmAction(QWidget *parent, const QString &title, const QString &text,
                           const QString &action)
{
    QMessageBox box(parent);
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle(title);
    box.setText(text);
    QPushButton *act = box.addButton(action, QMessageBox::DestructiveRole);
    QPushButton *cancel =
        box.addButton(QCoreApplication::translate("arp::ui::Notice", "取消"), QMessageBox::RejectRole);
    box.setDefaultButton(cancel);
    box.setEscapeButton(cancel);
    box.exec();
    return box.clickedButton() == act;
}

bool TreeFilter::filterItem(QTreeWidgetItem *item, const QString &needle)
{
    bool any = false;
    for (int i = 0; i < item->childCount(); ++i) {
        any = filterItem(item->child(i), needle) || any;
    }
    const bool match = item->childCount() == 0
                       && (needle.isEmpty() || item->text(0).contains(needle, Qt::CaseInsensitive));
    item->setHidden(!(match || any));
    return match || any;
}

QFontComboBox *FontBox::create(QWidget *parent)
{
    QFontComboBox *box = new QFontComboBox(parent);
    // 普通下拉框的条目也是 QItemDelegate 画的。直接换视图的条目画法，不经
    // QComboBox::setItemDelegate：那个会删掉 Qt 装的字体条目画法，QFontComboBox 还用着它。
    box->view()->setItemDelegate(new QItemDelegate(box));
    return box;
}

void TreeFilter::apply(QTreeWidget *tree, const QString &needle)
{
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
        filterItem(tree->topLevelItem(i), needle);
    }
    if (!needle.isEmpty()) {
        tree->expandAll();
    }
}

} // namespace ui
} // namespace arp
