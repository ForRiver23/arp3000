#ifndef ARP_CLIENT_ALARM_WINDOW_H
#define ARP_CLIENT_ALARM_WINDOW_H

#include "alarm_model.h"

#include <QAbstractButton>
#include <QList>
#include <QWidget>

class QAction;
class QLabel;
class QTableView;

namespace arp {
namespace ui {
class ToolBar;
enum class IconKind;
} // namespace ui

namespace client {

// 告警窗底部的分类页签：左侧状态灯（有未确认为红，否则绿）加分类名。
class AlarmCategoryTab : public QAbstractButton {
    Q_OBJECT

public:
    AlarmCategoryTab(AlarmCategory category, QWidget *parent = nullptr);
    AlarmCategory category() const { return m_category; }
    void setAlarming(bool alarming);
    bool alarming() const { return m_alarming; }
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    AlarmCategory m_category;
    bool m_alarming;
};

// 告警框（docs/ui/alarm-window.md）：独立弹窗，与主接线图解耦。
class AlarmWindow : public QWidget {
    Q_OBJECT

public:
    explicit AlarmWindow(QWidget *parent = nullptr);

    // 「未复归」在告警框里按「未确认」计。
    bool hasUnrestored() const;
    int unrestoredCount() const;
    void loadSampleAlarms();
    AlarmModel *model() const { return m_model; }

signals:
    /* 用户确认了这些未确认的事件（确定所有、双击）。模型已更新；由主窗口把 COS 写进确认队列。 */
    void ackRequested(const QList<qint64> &eventIds);

private slots:
    void onAckAll();
    void onPauseToggled(bool paused);
    void onSave();
    void onSortToggled(bool on);
    void onCategoryClicked();
    void onRowActivated(const QModelIndex &index);
    void refreshCounts();

private:
    QAction *addTool(ui::ToolBar *bar, ui::IconKind icon, const QString &text, const QString &tip);

    AlarmModel *m_model;
    QTableView *m_table;
    QLabel *m_summary;
    QAction *m_pause;
    QList<AlarmCategoryTab *> m_tabs;
};

} // namespace client
} // namespace arp

#endif
