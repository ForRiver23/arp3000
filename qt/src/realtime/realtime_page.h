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
class QScrollArea;
class QShowEvent;
class QSortFilterProxyModel;
class QSplitter;
class QTableView;
class QTabWidget;
class QTimer;
class QVBoxLayout;

namespace arp {

class RealtimeTableModel;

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
    void setFilter(int index, const QString &text);
    int visibleRowCount(int index) const;
    int sourceRowCount(int index) const;
    bool selectFirstControlRow();
    bool submitCurrentCommand(CommandStep step);
    void setPumpEnabled(bool enabled);
    MemoryStore *store() const;
    QTableView *tableView(int index) const;

protected:
    void showEvent(QShowEvent *event);

private slots:
    void refreshQueues();
    void refreshActions();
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
        QLineEdit *filter;
    };

    QWidget *makePlainTab(int index, const QString &hint);
    QWidget *makeControlTab(int index);
    QWidget *makeCalculationTab(int index);
    QScrollArea *makeColumn(QWidget *parent, int minWidth, int maxWidth, const QString &objectName, QVBoxLayout **layout);
    QSplitter *assembleColumns(QWidget *page, QWidget *center, QVBoxLayout **leftLayout, QVBoxLayout **rightLayout);
    void fillFilterColumn(QVBoxLayout *layout, int index, const QString &hint);
    void fillContextColumn(QVBoxLayout *layout);
    void fillActions(QVBoxLayout *layout);
    void polishSplitters();
    void applyRowHeight(QTableView *view);
    void tightenStrip(QTableView *view, int maxRows, int minRows);
    bool submitStep(CommandStep step);

    MemoryStore *store_;
    QTabWidget *tabs_;
    QTimer *timer_;
    QVector<Tab> tab_;
    QVector<QLabel *> queueLabels_;
    QComboBox *actionBox_;
    QPushButton *selectButton_;
    QPushButton *executeButton_;
    QPushButton *cancelButton_;
    QLabel *commandHint_;
    QTableView *commandView_;
    QTableView *bindingView_;
    bool pumpEnabled_;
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
