#include "arp/ui/tool_bar.h"

#include <QAction>
#include <QActionEvent>
#include <QCursor>
#include <QEvent>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>

namespace arp {
namespace ui {

ToolBar::ToolBar(const QString &title, const QString &objectName, QWidget *parent)
    : QToolBar(title, parent),
      m_tipTimer(new QTimer(this))
{
    setObjectName(objectName);
    setToolButtonStyle(Qt::ToolButtonIconOnly);
    m_tipTimer->setSingleShot(true);
    connect(m_tipTimer, &QTimer::timeout, this, &ToolBar::showDisabledTip);
}

QAction *ToolBar::addCommand(const QString &text, IconKind icon)
{
    QAction *action = new QAction(text, this);
    addCommand(action, icon);
    return action;
}

void ToolBar::addCommand(QAction *action, IconKind icon)
{
    Icons::attach(action, icon);
    addAction(action);
}

void ToolBar::actionEvent(QActionEvent *event)
{
    QToolBar::actionEvent(event);
    if (event->type() != QEvent::ActionAdded) {
        return;
    }
    QToolButton *button = qobject_cast<QToolButton *>(widgetForAction(event->action()));
    if (button != nullptr) {
        button->installEventFilter(this);
    }
}

bool ToolBar::eventFilter(QObject *watched, QEvent *event)
{
    QToolButton *button = qobject_cast<QToolButton *>(watched);
    if (button == nullptr) {
        return QToolBar::eventFilter(watched, event);
    }
    switch (event->type()) {
    case QEvent::Enter:
        if (!button->isEnabled() && !button->toolTip().isEmpty()) {
            m_tipButton = button;
            m_tipTimer->start(style()->styleHint(QStyle::SH_ToolTip_WakeUpDelay, nullptr, button));
        }
        break;
    case QEvent::Leave:
    case QEvent::Hide:
    case QEvent::EnabledChange:
        if (m_tipButton.data() == button) {
            m_tipTimer->stop();
            m_tipButton.clear();
            QToolTip::hideText();
        }
        break;
    default:
        break;
    }
    return QToolBar::eventFilter(watched, event);
}

void ToolBar::showDisabledTip()
{
    if (m_tipButton.isNull() || m_tipButton->isEnabled()) {
        return;
    }
    const QPoint local = m_tipButton->mapFromGlobal(QCursor::pos());
    if (m_tipButton->rect().contains(local)) {
        QToolTip::showText(QCursor::pos(), m_tipButton->toolTip(), m_tipButton);
    }
}

} // namespace ui
} // namespace arp
