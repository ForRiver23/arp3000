#include "arp/ui/layout_audit.h"

#include <QAbstractButton>
#include <QAbstractSpinBox>
#include <QCheckBox>
#include <QComboBox>
#include <QFontComboBox>
#include <QFontMetrics>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QStyle>
#include <QStyleOptionComboBox>
#include <QTabBar>
#include <QTableView>
#include <QTextDocument>
#include <QToolBar>
#include <QToolButton>
#include <QVariant>
#include <QWidget>

namespace arp {
namespace ui {

namespace {

// 量出来的尺寸和控件尺寸之间允许差一个像素（取整）。
const int kSlack = 1;

/* 「类名#对象名（在 祖先 内）」：对象名没设时往上找最近一个设了的祖先，方便在代码里定位。 */
QString describe(const QWidget *widget)
{
    QString name = QString::fromLatin1(widget->metaObject()->className());
    if (!widget->objectName().isEmpty()) {
        return name + QLatin1Char('#') + widget->objectName();
    }
    for (const QWidget *up = widget->parentWidget(); up != nullptr; up = up->parentWidget()) {
        if (!up->objectName().isEmpty() && !up->objectName().startsWith(QLatin1String("qt_"))) {
            return LayoutAudit::tr("%1（在 %2 内）").arg(name, up->objectName());
        }
    }
    return name;
}

/* 去掉助记符 & 和富文本标记，只留显示出来的文字。 */
QString shownText(const QString &text, bool rich)
{
    if (rich) {
        QTextDocument document;
        document.setHtml(text);
        return document.toPlainText();
    }
    QString plain = text;
    plain.replace(QLatin1String("&&"), QString(QChar(0x1)));
    plain.remove(QLatin1Char('&'));
    plain.replace(QChar(0x1), QLatin1Char('&'));
    return plain;
}

int textWidth(const QFontMetrics &metrics, const QString &text)
{
    int widest = 0;
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (int i = 0; i < lines.size(); ++i) {
        widest = qMax(widest, metrics.horizontalAdvance(lines.at(i)));
    }
    return widest;
}

QString sizeProblem(const QWidget *widget, const QString &text, const QSize &need)
{
    return LayoutAudit::tr("%1「%2」%3x%4，需要 %5x%6")
        .arg(describe(widget), text.left(30))
        .arg(widget->width())
        .arg(widget->height())
        .arg(need.width())
        .arg(need.height());
}

void checkLabel(const QLabel *label, QStringList *problems)
{
    if (label->text().isEmpty()) {
        return;
    }
    const QString text = shownText(label->text(), Qt::mightBeRichText(label->text()));
    if (label->wordWrap()) {
        const int need = label->heightForWidth(label->width());
        if (need > label->height() + kSlack) {
            problems->append(sizeProblem(label, text, QSize(label->width(), need)));
        }
        return;
    }
    const QSize need = label->minimumSizeHint();
    if (need.width() > label->width() + kSlack || need.height() > label->height() + kSlack) {
        problems->append(sizeProblem(label, text, need));
    }
}

/* 按钮文字加图标需要的尺寸。不取 sizeHint：Fusion 给文字按钮定了 80 像素的最小宽，按钮比它窄
 * 但文字放得下并不算问题。 */
void checkButton(const QAbstractButton *button, QStringList *problems)
{
    const QString text = shownText(button->text(), false);
    if (text.isEmpty() || qobject_cast<const QTabBar *>(button->parentWidget()) != nullptr) {
        return;
    }
    if (qobject_cast<const QCheckBox *>(button) != nullptr || qobject_cast<const QRadioButton *>(button) != nullptr) {
        const QSize need = button->sizeHint();
        if (need.width() > button->width() + kSlack || need.height() > button->height() + kSlack) {
            problems->append(sizeProblem(button, text, need));
        }
        return;
    }
    const QToolButton *tool = qobject_cast<const QToolButton *>(button);
    const bool hasIcon = !button->icon().isNull();
    if (tool != nullptr) {
        const Qt::ToolButtonStyle style = tool->toolButtonStyle();
        if (style == Qt::ToolButtonIconOnly || (style == Qt::ToolButtonFollowStyle && hasIcon)) {
            return;
        }
    }
    const QFontMetrics metrics(button->font());
    // CJK OpenType 字体（如 Noto Sans CJK）的 averageCharWidth() 按全角汉字均值算，可达 16px+，
    // 超过 Fusion 按钮自身左右留白；用半角数字宽做上限，避免在纯 Noto 字体环境下误报正常按钮。
    const int margin = qMin(metrics.averageCharWidth(), metrics.horizontalAdvance(QLatin1Char('0')));
    int width = textWidth(metrics, text) + margin;
    int height = metrics.height();
    if (hasIcon && (tool == nullptr || tool->toolButtonStyle() != Qt::ToolButtonTextOnly)) {
        if (tool != nullptr && tool->toolButtonStyle() == Qt::ToolButtonTextUnderIcon) {
            height += button->iconSize().height();
        } else {
            width += button->iconSize().width();
        }
    }
    if (width > button->width() + kSlack || height > button->height() + kSlack) {
        problems->append(sizeProblem(button, text, QSize(width, height)));
    }
}

void checkCombo(const QComboBox *combo, QStringList *problems)
{
    if (combo->isEditable() || combo->count() == 0) {
        return;
    }
    QStyleOptionComboBox option;
    option.initFrom(combo);
    option.editable = false;
    option.frame = combo->hasFrame();
    option.subControls = QStyle::SC_All;
    const QRect field =
        combo->style()->subControlRect(QStyle::CC_ComboBox, &option, QStyle::SC_ComboBoxEditField, combo);
    const QFontMetrics metrics(combo->font());
    QString widest;
    int need = 0;
    // 字体下拉框按当前字体名加宽（换字体时跟着变，format_bar.cpp），编辑区只显示当前字体；
    // 系统里的几百个字体名只在弹出列表里出现，列表自己够宽。只查当前这一项。
    const bool fontCombo = qobject_cast<const QFontComboBox *>(combo) != nullptr;
    for (int i = 0; i < combo->count(); ++i) {
        if (fontCombo && i != combo->currentIndex()) {
            continue;
        }
        const int width = metrics.horizontalAdvance(combo->itemText(i));
        if (width > need) {
            need = width;
            widest = combo->itemText(i);
        }
    }
    if (need > field.width() + kSlack || metrics.height() > field.height() + kSlack) {
        problems->append(LayoutAudit::tr("%1 下拉框编辑区 %2 宽，选项「%3」需要 %4")
                             .arg(describe(combo))
                             .arg(field.width())
                             .arg(widest.left(30))
                             .arg(need));
    }
}

/* 日期、数值框和只读输入框显示的是数据，不能被截短；可编辑的输入框文字会随光标滚动，不查。 */
void checkLineEdit(const QLineEdit *edit, QStringList *problems)
{
    const QAbstractSpinBox *spin = qobject_cast<const QAbstractSpinBox *>(edit->parentWidget());
    if ((spin == nullptr && !edit->isReadOnly()) || edit->text().isEmpty()) {
        return;
    }
    const QFontMetrics metrics(edit->font());
    const QMargins margins = edit->textMargins();
    // QLineEdit 内部左右各留 2 像素（horizontalMargin），再加边框。
    const int frame = edit->hasFrame() ? edit->style()->pixelMetric(QStyle::PM_DefaultFrameWidth, nullptr, edit) : 0;
    const int room = edit->width() - margins.left() - margins.right() - 2 * frame - 4;
    const int need = metrics.horizontalAdvance(edit->text());
    if (need > room + kSlack || metrics.height() > edit->height() + kSlack) {
        const QWidget *owner = spin != nullptr ? static_cast<const QWidget *>(spin) : edit;
        problems->append(LayoutAudit::tr("%1「%2」显示区 %3 宽，需要 %4")
                             .arg(describe(owner), edit->text().left(30))
                             .arg(room)
                             .arg(need));
    }
}

void checkTabBar(const QTabBar *bar, QStringList *problems)
{
    if (bar->elideMode() == Qt::ElideNone) {
        return;
    }
    const QFontMetrics metrics(bar->font());
    const int padding = bar->style()->pixelMetric(QStyle::PM_TabBarTabHSpace, nullptr, bar);
    for (int i = 0; i < bar->count(); ++i) {
        const QString text = shownText(bar->tabText(i), false);
        int need = metrics.horizontalAdvance(text) + padding;
        if (!bar->tabIcon(i).isNull()) {
            need += bar->iconSize().width();
        }
        const QWidget *close = bar->tabButton(i, QTabBar::RightSide);
        if (close != nullptr) {
            need += close->width();
        }
        if (need > bar->tabRect(i).width() + kSlack) {
            problems->append(LayoutAudit::tr("%1 页签「%2」%3 宽，需要 %4")
                                 .arg(describe(bar), text.left(30))
                                 .arg(bar->tabRect(i).width())
                                 .arg(need));
        }
    }
}

void checkHeader(const QHeaderView *header, QStringList *problems)
{
    const QAbstractItemModel *model = header->model();
    if (model == nullptr) {
        return;
    }
    if (header->orientation() != Qt::Horizontal) {
        return;
    }
    const QFontMetrics metrics(header->font());
    const int margin = 2 * header->style()->pixelMetric(QStyle::PM_HeaderMargin, nullptr, header);
    for (int i = 0; i < header->count(); ++i) {
        if (header->isSectionHidden(i) || header->sectionSize(i) == 0) {
            continue;
        }
        const QString text = model->headerData(i, Qt::Horizontal, Qt::DisplayRole).toString();
        int need = textWidth(metrics, text) + margin;
        if (header->isSortIndicatorShown() && header->sortIndicatorSection() == i) {
            need += header->style()->pixelMetric(QStyle::PM_HeaderMarkSize, nullptr, header);
        }
        if (need > header->sectionSize(i) + kSlack) {
            problems->append(LayoutAudit::tr("%1 表头「%2」%3 宽，需要 %4")
                                 .arg(describe(header->parentWidget() != nullptr ? header->parentWidget() : header),
                                      text.left(30))
                                 .arg(header->sectionSize(i))
                                 .arg(need));
        }
    }
}

/* 行高看纵向表头的缺省节高；纵向表头通常隐藏，所以从表格查。 */
void checkRowHeight(const QTableView *table, QStringList *problems)
{
    const int rowHeight = table->verticalHeader()->defaultSectionSize();
    const int need = QFontMetrics(table->font()).height();
    if (table->model() != nullptr && table->model()->rowCount() > 0 && rowHeight < need) {
        problems->append(LayoutAudit::tr("%1 行高 %2，小于字高 %3").arg(describe(table)).arg(rowHeight).arg(need));
    }
}

/* 表格里看得见的格子：文字放不下会被截成「…」。每列只报第一处。 */
void checkCells(const QTableView *table, QStringList *problems)
{
    const QAbstractItemModel *model = table->model();
    const int first = table->rowAt(0);
    if (model == nullptr || first < 0) {
        return;
    }
    int last = table->rowAt(table->viewport()->height() - 1);
    if (last < 0) {
        last = model->rowCount() - 1;
    }
    const QStyle *style = table->style();
    const int margin = 2 * (style->pixelMetric(QStyle::PM_FocusFrameHMargin, nullptr, table) + 1);
    const int decoration = style->pixelMetric(QStyle::PM_SmallIconSize, nullptr, table) + margin;
    const int indicator = style->pixelMetric(QStyle::PM_IndicatorWidth, nullptr, table) + margin;
    for (int column = 0; column < model->columnCount(); ++column) {
        if (table->isColumnHidden(column) || table->columnWidth(column) <= 0) {
            continue;
        }
        for (int row = first; row <= last; ++row) {
            const QModelIndex index = model->index(row, column);
            const QString text = index.data(Qt::DisplayRole).toString();
            // 悬停能看到全文的格子允许截短（如很长的取值范围）。
            if (text.isEmpty() || text.contains(QLatin1Char('\n')) || table->indexWidget(index) != nullptr
                || index.data(Qt::ToolTipRole).toString() == text) {
                continue;
            }
            const QVariant font = index.data(Qt::FontRole);
            const QFontMetrics metrics(font.canConvert<QFont>() ? font.value<QFont>() : table->font());
            int need = metrics.horizontalAdvance(text) + margin;
            if (index.data(Qt::DecorationRole).isValid()) {
                need += decoration;
            }
            if (index.data(Qt::CheckStateRole).isValid()) {
                need += indicator;
            }
            if (need > table->columnWidth(column) + kSlack) {
                const QString title = model->headerData(column, Qt::Horizontal, Qt::DisplayRole).toString();
                problems->append(LayoutAudit::tr("%1 「%2」列的内容「%3」%4 宽，需要 %5")
                                     .arg(describe(table), title, text.left(30))
                                     .arg(table->columnWidth(column))
                                     .arg(need));
                break;
            }
        }
    }
}

void checkToolBar(const QToolBar *bar, QStringList *problems)
{
    const QToolButton *more = bar->findChild<QToolButton *>(QStringLiteral("qt_toolbar_ext_button"));
    if (more != nullptr && more->isVisible()) {
        problems->append(LayoutAudit::tr("%1 放不下，有按钮被收进溢出菜单").arg(describe(bar)));
    }
}

} // namespace

QStringList LayoutAudit::findProblems(QWidget *window, const QSize &screen)
{
    QStringList problems;
    if (window == nullptr || !window->isVisible()) {
        return problems;
    }
    const QRect frame = window->frameGeometry();
    if (frame.width() > screen.width() + kSlack || frame.height() > screen.height() + kSlack) {
        problems.append(LayoutAudit::tr("%1 窗口 %2x%3，超出屏幕 %4x%5")
                            .arg(describe(window))
                            .arg(frame.width())
                            .arg(frame.height())
                            .arg(screen.width())
                            .arg(screen.height()));
    }
    QList<QWidget *> widgets = window->findChildren<QWidget *>();
    widgets.prepend(window);
    for (int i = 0; i < widgets.size(); ++i) {
        const QWidget *widget = widgets.at(i);
        // 属于别的窗口的控件（子窗口、对话框、菜单里的）另查；没显示出来、被折叠成 0 的控件不算。
        if (widget->window() != window || !widget->isVisible() || widget->width() <= 0 || widget->height() <= 0) {
            continue;
        }
        if (const QLabel *label = qobject_cast<const QLabel *>(widget)) {
            checkLabel(label, &problems);
        } else if (const QAbstractButton *button = qobject_cast<const QAbstractButton *>(widget)) {
            checkButton(button, &problems);
        } else if (const QComboBox *combo = qobject_cast<const QComboBox *>(widget)) {
            checkCombo(combo, &problems);
        } else if (const QLineEdit *edit = qobject_cast<const QLineEdit *>(widget)) {
            checkLineEdit(edit, &problems);
        } else if (const QTabBar *bar = qobject_cast<const QTabBar *>(widget)) {
            checkTabBar(bar, &problems);
        } else if (const QHeaderView *header = qobject_cast<const QHeaderView *>(widget)) {
            checkHeader(header, &problems);
        } else if (const QTableView *table = qobject_cast<const QTableView *>(widget)) {
            checkRowHeight(table, &problems);
            checkCells(table, &problems);
        } else if (const QToolBar *toolBar = qobject_cast<const QToolBar *>(widget)) {
            checkToolBar(toolBar, &problems);
        }
    }
    problems.removeDuplicates();
    return problems;
}

} // namespace ui
} // namespace arp
