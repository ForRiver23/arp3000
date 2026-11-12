#ifndef ARP_STUDIO_STUDIO_WINDOW_H
#define ARP_STUDIO_STUDIO_WINDOW_H

#include "access_policy.h"
#include "output_model.h"
#include "selection.h"

#include <QList>
#include <QMainWindow>
#include <QVector>

class QAction;
class QDockWidget;
class QLabel;
class QListWidget;
class QListWidgetItem;
class QMenu;
class QModelIndex;
class QPushButton;
class QStackedWidget;
class QTabWidget;
class QTableView;
class QToolBar;
class QToolBox;
class QTreeWidget;
class QTreeWidgetItem;

namespace arp {
namespace ui {
class StatusLamp;
}
namespace studio {

class AccessPage;
class NodePage;
class PageSet;
class SessionDialog;
class StudioStore;
class TablePage;

/* 配置导航的分区，顺序与 docs/ui/studio-frame.md 第 4 节一致。 */
enum StudioSection {
    SectionDatabase = 0,
    SectionGraphics = 1,
    SectionComm = 2,
    SectionSequence = 3,
    SectionSystem = 4,
    kStudioSectionCount = 5
};

/*
 * 组态工具「组态工具」的统一外框（docs/ui/studio-frame.md 第 2 节）：
 * 菜单（文件、编辑、视图、窗口、帮助）、常用工具条、左侧「配置导航」（QToolBox，一次展开一个分区）、
 * 中间可关闭可拖动的文档页签、底部「信息输出」、状态栏（数据来源、当前用户、当前页、厂站树选择、状态图例）。
 * 各页面仍是原来的 PageSet / NodePage / 挂载页；按 CFGSYSUSER 等已有列算出的菜单权限决定导航里显示哪些页、
 * 页面是否可改。没有页面打开时中间是欢迎页。外观全部来自 arp_ui 的深色调色板，零 QSS。
 */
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
    bool isLoggedIn() const;
    SessionDialog* openLoginDialog();

    /* 导航里这一页的入口是否显示（按当前用户的菜单权限）。 */
    bool pageAvailable(int page) const;
    /* 在文档页签里打开这一页，已经打开就切过去。没有权限返回 false。 */
    bool openPage(int page);
    bool closePage(int page);
    void closeAllPages();
    bool isPageOpen(int page) const;
    /* 当前文档页签对应的页；没有打开的页时为 -1。 */
    int currentPage() const;
    int openPageCount() const;
    QWidget* pageWidget(int page) const;
    static int sectionOfPage(int page);

    OutputModel* output() const;
    void report(OutputLevel level, const QString& module, const QString& text, int page = -1);
    /* 信息输出里双击一行：打开它的出处页。没有出处返回 false。 */
    bool activateOutput(int row);

private slots:
    void onNavigatorItem(QListWidgetItem* item);
    void onTreeChanged();
    void onTreeActivated(QTreeWidgetItem* item);
    void onStoreChanged();
    void onLogin();
    void onLogout();
    void onLoginRequested();
    void onLanguage();
    void onCloseTab(int index);
    void onDocumentChanged();
    void onCloseCurrent();
    void onCloseOthers();
    void onCloseAll();
    void onWindowMenu();
    void onWindowEntry();
    void onAdd();
    void onEdit();
    void onRemove();
    void onOutputActivated(const QModelIndex& index);
    void onClearOutput();
    void onAbout();

private:
    void changeEvent(QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void retranslate();
    void buildActions();
    void buildMenus();
    void buildToolBar();
    void buildNavigator();
    QWidget* buildSection(int section);
    void buildCentral();
    void buildOutput();
    void buildStatusBar();
    void buildPages();
    void buildTree();
    void applyMenu();
    void applyDockSizes();
    void pushSelection();
    void refreshAlarmLegend();
    void refreshChrome();
    void refreshWelcome();
    TablePage* currentTablePage() const;
    int pageIndexOf(QWidget* widget) const;
    QString sectionTitle(int section) const;
    QString sectionNotice(int section) const;
    AssetSelection selectionFromItem(QTreeWidgetItem* item) const;
    QTreeWidgetItem* findSelection(QTreeWidgetItem* item, const AssetSelection& selection) const;
    QTreeWidgetItem* findFirstUnit(QTreeWidgetItem* item) const;
    QString pointHint(const AssetSelection& selection, const UnitScope& scope) const;

    StudioStore* m_store;
    QString m_dbError;
    OutputModel* m_output;

    QAction* m_loginAction;
    QAction* m_logoutAction;
    QAction* m_addAction;
    QAction* m_editAction;
    QAction* m_removeAction;
    QAction* m_closeAction;
    QAction* m_closeOthersAction;
    QAction* m_closeAllAction;
    QAction* m_quitAction;
    QAction* m_clearOutputAction;
    QAction* m_aboutAction;
    QAction* m_chineseAction;
    QAction* m_englishAction;
    QMenu* m_fileMenu;
    QMenu* m_editMenu;
    QMenu* m_viewMenu;
    QMenu* m_languageMenu;
    QMenu* m_windowMenu;
    QMenu* m_helpMenu;
    QList<QAction*> m_windowEntries;
    QToolBar* m_toolBar;

    QDockWidget* m_navigatorDock;
    QToolBox* m_navigator;
    QListWidget* m_sectionLists[kStudioSectionCount];
    QLabel* m_sectionEmpty[kStudioSectionCount];
    QLabel* m_sectionNotice[kStudioSectionCount];
    QListWidgetItem* m_navItems[kStudioPageCount];
    QLabel* m_treeCaption;
    QTreeWidget* m_tree;

    QStackedWidget* m_central;
    QWidget* m_welcome;
    QLabel* m_welcomeTitle;
    QLabel* m_welcomeText;
    QLabel* m_welcomeSource;
    QPushButton* m_welcomeLogin;
    QTabWidget* m_documents;
    QWidget* m_pool;

    QDockWidget* m_outputDock;
    QTableView* m_outputView;

    QLabel* m_source;
    QLabel* m_userStatus;
    QLabel* m_pageStatus;
    QLabel* m_current;
    QLabel* m_legendNormal;
    QLabel* m_legendAlarm;
    QLabel* m_legendMaintenance;
    arp::ui::StatusLamp* m_alarmLamp;

    QWidget* m_pages[kStudioPageCount];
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

    SessionDialog* m_login;
    MenuGrant m_grant;
    QString m_personId;
    bool m_loggedIn;
    AssetSelection m_selection;
    bool m_initialSize;
    bool m_docksSized;
};


}  // namespace studio
}  // namespace arp

#endif
