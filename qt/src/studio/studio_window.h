#ifndef ARP_STUDIO_STUDIO_WINDOW_H
#define ARP_STUDIO_STUDIO_WINDOW_H

#include "selection.h"

#include <QMainWindow>
#include <QVector>

class QLabel;
class QPushButton;
class QSplitter;
class QStackedWidget;
class QTreeWidget;
class QTreeWidgetItem;
class DatabasePage;
class MessagePage;
class NodePage;
class PageSet;
class StudioStore;

class StudioWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit StudioWindow(QWidget* parent = nullptr);

    QSize sizeHint() const override;
    StudioStore* store() const;

private slots:
    void onShowPage();
    void onTreeChanged();
    void onStoreChanged();

private:
    void showEvent(QShowEvent* event) override;
    void showPageFrom(QObject* source);
    void buildPages();
    void buildTree();
    void applyRatio();
    void pushSelection();
    AssetSelection selectionFromItem(QTreeWidgetItem* item) const;
    QTreeWidgetItem* findSelection(QTreeWidgetItem* item, const AssetSelection& selection) const;
    QTreeWidgetItem* findFirstUnit(QTreeWidgetItem* item) const;
    QString pointHint(const AssetSelection& selection, const UnitScope& scope) const;

    StudioStore* m_store;
    QTreeWidget* m_tree;
    QStackedWidget* m_stack;
    QSplitter* m_splitter;
    QVector<QPushButton*> m_nav;
    PageSet* m_primary;
    PageSet* m_points;
    PageSet* m_ports;
    NodePage* m_nodes;
    MessagePage* m_messages;
    PageSet* m_users;
    DatabasePage* m_database;
    QLabel* m_source;
    QLabel* m_current;
    AssetSelection m_selection;
    bool m_initialSize;
    bool m_ratioApplied;
};

#endif
