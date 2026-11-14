#ifndef ARP_REALTIME_PAGE_H
#define ARP_REALTIME_PAGE_H

#include "column_spec.h"
#include "memory_store.h"

#include <QMainWindow>
#include <QWidget>

class QSettings;
class QShowEvent;
class QSortFilterProxyModel;
class QTableView;
class QTabWidget;
class QTimer;

namespace arp {

class RealtimeTableModel;

// 实时数据只看不控：六页都是表，遥控页也只列 RTCONTROL 的点，遥控从主接线图下发。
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

protected:
    void showEvent(QShowEvent *event);

private slots:
    void fitAfterShow();

private:
    struct Tab {
        TableKind kind;
        RealtimeTableModel *model;
        QSortFilterProxyModel *proxy;
        QTableView *view;
    };

    QWidget *makePlainTab(int index);
    QWidget *makeCalculationTab(int index);
    void applyRowHeight(QTableView *view);
    void applyColumnVisibility(int index);
    void showColumnMenu(int index, const QPoint &pos);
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
