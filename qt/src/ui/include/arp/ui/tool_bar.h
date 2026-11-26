#ifndef ARP_UI_TOOL_BAR_H
#define ARP_UI_TOOL_BAR_H

#include "arp/ui/export.h"

#include "arp/ui/icons.h"

#include <QPointer>
#include <QToolBar>

class QActionEvent;
class QTimer;
class QToolButton;

namespace arp {
namespace ui {

/*
 * 统一的工具条。按钮缺省只显示图标，悬停显示文字和快捷键（Icons::attach）；没有图标的动作
 * （如实时数据的「四遥」「保护」分类）照常显示文字。禁用的按钮悬停也显示文字：
 * Qt 不给禁用控件弹悬停提示，图标灰掉后就认不出是什么了。
 * 需要图标旁带字的（告警框按 NS3000 的样子）用 setToolButtonStyle 改。
 */
class ARP_UI_EXPORT ToolBar : public QToolBar {
    Q_OBJECT
public:
    ToolBar(const QString &title, const QString &objectName, QWidget *parent = nullptr);

    QAction *addCommand(const QString &text, IconKind icon);
    void addCommand(QAction *action, IconKind icon);

protected:
    void actionEvent(QActionEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void showDisabledTip();

    QTimer *m_tipTimer;
    QPointer<QToolButton> m_tipButton;
};

} // namespace ui
} // namespace arp

#endif
