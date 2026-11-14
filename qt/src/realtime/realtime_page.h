#ifndef ARP_REALTIME_PAGE_H
#define ARP_REALTIME_PAGE_H

#include "column_spec.h"
#include "memory_store.h"

#include "arp/realtime/manual_port.h"

#include <QHash>
#include <QList>
#include <QMainWindow>
#include <QWidget>

class QMenu;
class QSettings;
class QShowEvent;
class QSortFilterProxyModel;
class QTableView;
class QTabWidget;
class QTimer;

namespace arp {

class RealtimeTableModel;

// 实时数据只看不控：六页都是表，遥控页也只列 RTCONTROL 的点，遥控从主接线图下发。
// 监视页（遥测、遥信、遥脉）的点可以右键做人工置数、取消置数、封锁、解除封锁，经 ManualPort 下发。
class RealtimePage : public QWidget {
    Q_OBJECT

public:
    // settings 为空时用缺省的 QSettings（组织 arp3000，应用 realtime）；自检传入临时文件。
    explicit RealtimePage(QWidget *parent = 0, QSettings *settings = 0);

    int tabCount() const;
    void setCurrentTab(int index);
    int currentTab() const;
    QString tabTitle(int index) const;
    QString tableName(int index) const;
    int columnCount(int index) const;
    QString columnName(int index, int column) const;
    QString columnHeader(int index, int column) const;
    bool columnVisible(int index, int column) const;
    void setColumnVisible(int index, int column, bool visible);
    void setFilter(int index, const QString &text);
    int visibleRowCount(int index) const;
    int sourceRowCount(int index) const;
    void setPumpEnabled(bool enabled);
    MemoryStore *store() const;
    QTableView *tableView(int index) const;

    // 人工操作出口，由宿主设置，页面不拥有。为空时右键菜单只说明未接入实时库。
    void setManualPort(realtime::ManualPort *port);
    // 只看置数、封锁的点：监视页的其余行不显示。
    void setManualOnly(bool on);
    // 一行的右键菜单，调用方负责删除。菜单项的 data 是 ManualAction 的取值，无操作时为 0。
    QMenu *makeRowMenu(int index, int row);
    // 下发一条人工操作，不弹对话框。结果由 pollManualResults 读回。
    void runManual(int index, int row, int action, double value);
    // 读回未完成的人工操作结果，发出 operationFinished。定时器调用，自检也直接调。
    void pollManualResults();

signals:
    // 人工操作的结果（成功或拒绝原因），给状态栏显示。
    void operationFinished(const QString &text);

protected:
    void showEvent(QShowEvent *event);

private slots:
    void fitAfterShow();
    void refreshManual();

private:
    struct Tab {
        TableKind kind;
        RealtimeTableModel *model;
        QSortFilterProxyModel *proxy;
        QTableView *view;
    };

    struct PendingOperation {
        qint64 mark;
        int action;
        int pointType;
        qint64 pointId;
        QString name;
        qint64 started;
    };

    QWidget *makePlainTab(int index);
    QWidget *makeCalculationTab(int index);
    void applyRowHeight(QTableView *view);
    void applyColumnVisibility(int index);
    void showColumnMenu(int index, const QPoint &pos);
    void showRowMenu(int index, const QPoint &pos);
    void performManual(int index, int row, int action);
    void tightenStrip(QTableView *view, int maxRows, int minRows);

    MemoryStore *store_;
    QTabWidget *tabs_;
    QTimer *timer_;
    QVector<Tab> tab_;
    QTableView *bindingView_;
    QSortFilterProxyModel *bindingProxy_;
    bool pumpEnabled_;
    bool columnsFitted_;
    int fitTries_;
    QSettings *settings_;
    realtime::ManualPort *manualPort_;
    QHash<qint64, int> manual_[4];
    QTimer *pollTimer_;
    QList<PendingOperation> pending_;
};

class RealtimeWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit RealtimeWindow(QWidget *parent = 0, QSettings *settings = 0);

    RealtimePage *page() const;

private:
    RealtimePage *page_;
};

} // namespace arp

#endif
