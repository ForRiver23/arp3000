#ifndef ARP_REALTIME_PAGE_H
#define ARP_REALTIME_PAGE_H

#include "column_spec.h"
#include "memory_store.h"

#include <QMainWindow>
#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QResizeEvent;
class QScrollArea;
class QShowEvent;
class QSortFilterProxyModel;
class QSplitter;
class QTableView;
class QTabWidget;
class QTimer;
class QVBoxLayout;

namespace arp {

namespace ui {
class StatusLamp;
}

class RealtimeTableModel;

/*
 * 实时数据六页（docs/ui/runtime-shell.md 第 4 节）：
 * - 页头：标题和当前页的用途、过滤当前页、点数与越限 / 品质异常摘要、暂停刷新；
 * - 中间：六个页签，表格占满宽度；遥控页右侧是遥控操作栏，下方是命令队列；计算量页下方是信号绑定；
 * - 页脚：着色图例和四条队列的深度。
 */
class RealtimePage : public QWidget {
    Q_OBJECT

public:
    explicit RealtimePage(QWidget *parent = 0);

    int tabCount() const;
    void setCurrentTab(int index);
    int currentTab() const;
    QString tabTitle(int index) const;
    QString tableName(int index) const;
    int columnCount(int index) const;
    QString columnName(int index, int column) const;
    QString columnHeader(int index, int column) const;
    /* 每页各记一份过滤文字；页头的过滤框显示当前页的那一份。 */
    void setFilter(int index, const QString &text);
    QString filterText(int index) const;
    int visibleRowCount(int index) const;
    int sourceRowCount(int index) const;
    bool selectFirstControlRow();
    bool submitCurrentCommand(CommandStep step);
    void setPumpEnabled(bool enabled);
    bool isPaused() const;
    MemoryStore *store() const;
    QTableView *tableView(int index) const;
    /* 页头摘要和页脚队列的文字，自检用。 */
    QString summaryText() const;
    QString alarmSummaryText() const;
    QString queueText() const;

protected:
    void showEvent(QShowEvent *event);
    void resizeEvent(QResizeEvent *event);

private slots:
    void refreshQueues();
    void refreshActions();
    void refreshSummary();
    void scheduleSummary();
    void onTabChanged(int index);
    void onFilterEdited(const QString &text);
    void onPauseToggled(bool paused);
    void onSelect();
    void onExecute();
    void onCancel();
    void onCommandTraceChanged();
    void fitAfterShow();

private:
    struct Tab {
        TableKind kind;
        RealtimeTableModel *model;
        QSortFilterProxyModel *proxy;
        QTableView *view;
        QString filter;
        QString hint;
    };

    QWidget *makeHeader();
    QWidget *makeFooter();
    QWidget *makePlainTab(int index);
    QWidget *makeControlTab(int index);
    QWidget *makeCalculationTab(int index);
    QScrollArea *makeRail(QWidget *parent, QVBoxLayout **layout);
    void fillActions(QVBoxLayout *layout);
    void polishSplitters();
    void applyRowHeight(QTableView *view);
    void tightenStrip(QTableView *view, int maxRows, int minRows);
    bool submitStep(CommandStep step);
    void updateTimer();
    /* 窄窗口时收起次要文字，不把整页撑宽：页头说明放不下就收进标题的提示；
     * 页脚先收「正常值不着色」，再把队列换成简写，最后只留图例。 */
    void fitChromeToWidth();

    MemoryStore *store_;
    QTabWidget *tabs_;
    QTimer *timer_;
    QTimer *summaryTimer_;
    QVector<Tab> tab_;
    QWidget *header_;
    QWidget *footer_;
    QLabel *title_;
    QLabel *legendNote_;
    QList<QWidget *> legendItems_;
    QString queueFull_;
    QString queueCompact_;
    QLabel *pageHint_;
    QLineEdit *filterEdit_;
    QLabel *countLabel_;
    QWidget *alarmChip_;
    ui::StatusLamp *alarmLamp_;
    QLabel *alarmLabel_;
    QWidget *invalidChip_;
    ui::StatusLamp *invalidLamp_;
    QLabel *invalidLabel_;
    QPushButton *pauseButton_;
    QLabel *queueLabel_;
    QComboBox *actionBox_;
    QLabel *commandTarget_;
    QPushButton *selectButton_;
    QPushButton *executeButton_;
    QPushButton *cancelButton_;
    QLabel *commandHint_;
    QTableView *commandView_;
    QTableView *bindingView_;
    bool pumpEnabled_;
    bool paused_;
    bool columnsFitted_;
    int fitTries_;
};

class RealtimeWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit RealtimeWindow(QWidget *parent = 0);

    RealtimePage *page() const;

private:
    RealtimePage *page_;
};

} // namespace arp

#endif
