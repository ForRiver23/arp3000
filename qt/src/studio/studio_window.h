#ifndef ARP_STUDIO_STUDIO_WINDOW_H
#define ARP_STUDIO_STUDIO_WINDOW_H

#include "access_policy.h"
#include "selection.h"

#include <QMainWindow>
#include <QVector>

class QAction;
class QLabel;
class QPushButton;
class QSplitter;
class QStackedWidget;
class QTreeWidget;
class QTreeWidgetItem;
namespace arp {
namespace studio {

class AccessPage;
class NodePage;
class PageSet;
class SessionDialog;
class StudioStore;

class StudioWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit StudioWindow(QWidget* parent = nullptr);
    /* 给出数据库配置时，启动即接库，界面数据来自这个库。接库失败时 dbConnectError() 非空，界面用内存示例。 */
    explicit StudioWindow(const QString& dbConfig, QWidget* parent = nullptr);
    QString dbConnectError() const;

    QSize sizeHint() const override;
    StudioStore* store() const;
    bool loginWith(const QString& personName, const QString& password, QString* error);
    void logout();

private slots:
    void onShowPage();
    void onTreeChanged();
    void onStoreChanged();
    void onLogin();
    void onLogout();
    void onLoginRequested();
    void onLanguage();

private:
    void changeEvent(QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void retranslate();
    void showPageFrom(QObject* source);
    void buildPages();
    void buildTree();
    void applyMenu();
    void applyRatio();
    void pushSelection();
    void refreshAlarmLegend();
    AssetSelection selectionFromItem(QTreeWidgetItem* item) const;
    QTreeWidgetItem* findSelection(QTreeWidgetItem* item, const AssetSelection& selection) const;
    QTreeWidgetItem* findFirstUnit(QTreeWidgetItem* item) const;
    QString pointHint(const AssetSelection& selection, const UnitScope& scope) const;

    StudioStore* m_store;
    QString m_dbError;
    QTreeWidget* m_tree;
    QStackedWidget* m_stack;
    QSplitter* m_splitter;
    QVector<QPushButton*> m_nav;
    QVector<QAction*> m_navActions;
    QVector<QAction*> m_toolActions;
    PageSet* m_primary;
    PageSet* m_points;
    QWidget* m_ports;
    NodePage* m_nodes;
    QWidget* m_messages;
    PageSet* m_users;
    AccessPage* m_access;
    QWidget* m_database;
    QWidget* m_dbmaint;
    QWidget* m_realtime;
    QLabel* m_source;
    QLabel* m_current;
    QLabel* m_session;
    SessionDialog* m_login;
    MenuGrant m_grant;
    QString m_personId;
    bool m_loggedIn;
    AssetSelection m_selection;
    bool m_initialSize;
    bool m_ratioApplied;
};


}  // namespace studio
}  // namespace arp

#endif
