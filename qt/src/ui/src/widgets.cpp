#include "arp/ui/widgets.h"

#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"
#include "arp/ui/status_tone.h"

#include <QAbstractItemView>
#include <QBoxLayout>
#include <QColor>
#include <QFont>
#include <QHeaderView>
#include <QMessageBox>
#include <QPalette>
#include <QResizeEvent>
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

CommandButton::CommandButton(const QString &text, CommandRole role, QWidget *parent)
    : QPushButton(text, parent),
      m_role(role)
{
    QPalette palette = this->palette();
    QFont boldFont = font();
    switch (role) {
    case CommandRole::Primary:
        palette.setColor(QPalette::Button, Palette::accent());
        palette.setColor(QPalette::ButtonText, QColor(255, 255, 255));
        boldFont.setBold(true);
        break;
    case CommandRole::Secondary:
        palette.setColor(QPalette::ButtonText, QColor(158, 195, 230));
        boldFont.setBold(true);
        break;
    case CommandRole::Cancel:
        palette.setColor(QPalette::Button, QColor(58, 47, 31));
        palette.setColor(QPalette::ButtonText, QColor(255, 210, 122));
        break;
    }
    setPalette(palette);
    setFont(boldFont);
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
    QPalette palette = this->palette();
    palette.setColor(QPalette::Window, StatusColors::background(tone, unrestored));
    palette.setColor(QPalette::WindowText, StatusColors::foreground(tone, unrestored));
    setPalette(palette);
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

} // namespace ui
} // namespace arp
