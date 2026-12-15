#ifndef ARP_STUDIO_STUDIO_WINDOW_H
#define ARP_STUDIO_STUDIO_WINDOW_H

#include "arp/studio/export.h"

#include "arp/studio/config_page.h"

#include <QHash>
#include <QList>
#include <QMainWindow>
#include <QPair>
#include <QString>

class QAction;
class QDockWidget;
class QLabel;
class QMenu;
class QResizeEvent;
class QShowEvent;
class QTabWidget;
class QTableView;
class QToolBar;
class QToolBox;
class QUndoGroup;
class QUndoStack;

namespace arp {
namespace studio {

class NavigatorSection;
class StudioContext;
class StudioRegistry;

/* 关闭有未保存修改的页时的回答。Ask 弹框询问；其余用于自检，不弹框。 */
enum class CloseAnswer { Ask, Save, Discard, Cancel };

/*
 * 组态工具的外框（docs/ui/studio-frame.md 第 2 节）：左侧配置导航、中间文档页签、右侧属性
 * （当前页有属性时才显示）、底部信息输出、状态栏。文件、编辑、窗口、帮助是外框的；保存、撤销、复制等转给当前页；
 * 插入、排列和当前页工具条随页签切换。
 */
class ARP_STUDIO_CORE_EXPORT StudioWindow : public QMainWindow {
    Q_OBJECT
public:
    StudioWindow(StudioRegistry *registry, StudioContext *context, QWidget *parent = nullptr);
    ~StudioWindow() override;

    /* 用这个外框的程序（StudioProduct）：窗口标题、关于框、关闭询问框的标题。缺省是组态工具。 */
    void setProduct(const QString &title, const QString &program, const QString &summary);
    QString productTitle() const;
    /* 系统维护模式（arp_maint）：隐藏仅用于全库组态的菜单项（重算节点内序号、全库与通讯配置检查）。 */
    void setMaintenanceOnly(bool maintenanceOnly);

    /* 按 pageKey 打开一页；已经打开的切过去。失败时写信息输出并返回 nullptr。 */
    ConfigPage *openPage(const QString &pageKey);
    ConfigPage *findPage(const QString &pageKey) const;
    ConfigPage *currentPage() const;
    QList<ConfigPage *> pages() const;
    /* 关闭一页。有未保存修改时按 closeAnswer() 询问；取消或保存失败返回 false。 */
    bool closePage(ConfigPage *page);
    bool closeAllPages();
    /* 关掉指定的页（pageKeys 为空时关掉 keepKey 以外的全部页），有修改的逐页询问。取消返回假。 */
    bool closePages(const QStringList &pageKeys, const QString &keepKey);
    bool saveCurrent();
    bool saveAll();
    void checkCurrent();
    void checkAll();
    /* 运行所有模块注册的全库与通讯静态校验，并将定位结果写入底部信息输出。 */
    void checkProject();
    /* 运行所有模块注册的序号重算与关联自动修复钩子，并将修复统计写入底部信息输出。 */
    bool repairProject();
    /* 打开分离前置配置包下发/回滚对话框；仅维护权限可用，无权限时拒绝并记录警告。 */
    bool openFepDeploy();
    /* 信息输出第 row 行的出处：打开对应的页并定位到对象。 */
    bool activateMessage(int row);

    void setCloseAnswer(CloseAnswer answer);
    CloseAnswer closeAnswer() const;
    int closePromptCount() const;
    /* 是否用 QSettings 记住和恢复版面；自检、截图时关掉，结果不受本机设置影响。 */
    void setPersistLayout(bool persist);
    void restoreLayout();
    /* 小屏或大缩放时收拢停靠窗：放不下高度就把信息输出叠到配置导航里成页签。右边不再有属性停靠窗
     * （各页的属性、格式都收在页内，docs/ui/studio-frame.md 第 1 节）。 */
    void adaptToScreen(const QSize &available);

    QToolBox *navigator() const;
    QTabWidget *documentTabs() const;
    QTableView *messageView() const;
    QMenu *pageMenuSlot(PageMenu which) const;
    QToolBar *commonToolBar() const;
    QList<QToolBar *> activePageToolBars() const;
    QAction *editAction(EditAction action) const;
    QAction *undoAction() const;
    QAction *redoAction() const;
    QAction *saveAction() const;
    QLabel *hintLabel() const;
    int sectionCount() const;
    QString sectionTitle(int index) const;
    QWidget *sectionWidget(int index) const;

signals:
    void loginRequested();
    void logoutRequested();

protected:
    void closeEvent(QCloseEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private slots:
    void onOpenRequested(const QString &pageKey, const QString &objectKey);
    void onCurrentTabChanged(int index);
    void onTabCloseRequested(int index);
    void onPageModified();
    void onPageTitle();
    void onSessionChanged();
    void updateEditActions();
    void updateStatus();
    void rebuildWindowMenu();
    void onOpenSelected();

private:
    void buildActions();
    void buildMenus();
    void buildToolBars();
    void buildDocks();
    void buildStatusBar();
    void attachPage(ConfigPage *page);
    void detachPageChrome();
    void attachPageChrome(ConfigPage *page);
    void placePageToolBars();
    QUndoStack *currentSectionUndoStack() const;
    void syncUndoStack();
    void refreshTabText(ConfigPage *page);
    QString tabText(ConfigPage *page) const;
    int askSave(ConfigPage *page);
    void finishCheckFeedback(int beforeLogCount, const QString &scopeTitle);

    StudioRegistry *m_registry;
    StudioContext *m_context;
    QTabWidget *m_tabs;
    QToolBox *m_toolbox;
    QList<QPair<NavigatorSection *, QWidget *> > m_sections;
    QList<QUndoStack *> m_sectionStacks;
    QDockWidget *m_navDock;
    QDockWidget *m_logDock;
    QTableView *m_logView;
    QUndoGroup *m_undoGroup;
    QToolBar *m_commonBar;
    QList<QToolBar *> m_pageBars;
    QList<QAction *> m_pageViewActions;
    ConfigPage *m_chromePage;

    QMenu *m_fileMenu;
    QMenu *m_editMenu;
    QMenu *m_viewMenu;
    QMenu *m_insertMenu;
    QMenu *m_arrangeMenu;
    QMenu *m_toolsMenu;
    QMenu *m_checkMenu;
    QMenu *m_windowMenu;
    QMenu *m_helpMenu;

    QAction *m_newAction;
    QAction *m_openAction;
    QAction *m_saveAction;
    QAction *m_saveAllAction;
    QAction *m_closeAction;
    QAction *m_loginAction;
    QAction *m_logoutAction;
    QAction *m_exitAction;
    QAction *m_undoAction;
    QAction *m_redoAction;
    QAction *m_cutAction;
    QAction *m_copyAction;
    QAction *m_pasteAction;
    QAction *m_deleteAction;
    QAction *m_selectAllAction;
    QAction *m_checkAction;
    QAction *m_checkAllAction;
    QAction *m_checkProjectAction;
    QAction *m_repairProjectAction;
    QAction *m_rebuildSeqAction;
    QAction *m_deployFepAction;
    QAction *m_reloadAction;
    QAction *m_clearLogAction;
    QAction *m_aboutAction;

    QLabel *m_dbLabel;
    QLabel *m_userLabel;
    QLabel *m_hintLabel;
    QLabel *m_modifiedLabel;

    QString m_productTitle;
    QString m_program;
    QString m_summary;
    CloseAnswer m_closeAnswer;
    int m_closePrompts;
    bool m_persistLayout;
    bool m_layoutRestored;
    bool m_dockSizesApplied;
};

}  // namespace studio
}  // namespace arp

#endif
