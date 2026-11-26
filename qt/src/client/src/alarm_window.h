#ifndef ARP_CLIENT_ALARM_WINDOW_H
#define ARP_CLIENT_ALARM_WINDOW_H

#include "alarm_model.h"

#include <QAbstractButton>
#include <QList>
#include <QString>
#include <QWidget>

#include <functional>

class QAction;
class QLabel;
class QPrinter;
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
    /* 闪烁的暗相：有未确认时灯只画一圈。 */
    void setLampLit(bool lit);
    bool lampLit() const { return m_lampLit; }
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    AlarmCategory m_category;
    bool m_alarming;
    bool m_lampLit;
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
    /* 打印当前分类的列表：标题、打印时间、表格（状态、时间、厂站名、间隔名、信息、类别）。 */
    QString printHtml() const;
    void printTo(QPrinter *printer) const;
    /* 闪烁相位（任务栏的闪烁定时器给）：会闪的分类有未确认时，页签的灯随相位亮灭。 */
    void setFlashPhase(bool on);
    /* 确认的去向（主窗口给）：核对登录、把 COS 写进确认队列，返回真正确认了的事件号，模型只确认这些；
     * error 是没确认的原因（没登录、写不进实时库）。不给时（演示）直接在模型里确认。 */
    void setAckHandler(const std::function<QList<qint64>(const QList<qint64> &, QString *)> &handler);

signals:
    /* 这些未确认的事件已经确认了（确定所有、双击；确认的去向已经写过）。模型已更新。 */
    void ackRequested(const QList<qint64> &eventIds);
    /* 「设置」：由主窗口弹出声音与弹出的设置。 */
    void settingsRequested();
    /* 「历史查询」：带上当前分类，由主窗口打开历史查询的事件页。 */
    void historyRequested(AlarmCategory category);

private slots:
    void onAckAll();
    void acknowledge(const QList<qint64> &ids);
    void onPauseToggled(bool paused);
    void onSave();
    void onPrint();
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
    std::function<QList<qint64>(const QList<qint64> &, QString *)> m_ackHandler;
};

} // namespace client
} // namespace arp

#endif
