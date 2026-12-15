#include "arp/studio/studio_window.h"

#include "arp/db/database.h"
#include "arp/studio/message_log.h"
#include "arp/studio/navigator_section.h"
#include "arp/studio/record_page.h"
#include "arp/studio/seq_in_node.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_registry.h"
#include "arp/studio/studio_store.h"
#include "arp/ui/about.h"
#include "arp/ui/icons.h"
#include "arp/ui/metrics.h"
#include "arp/ui/text_role.h"
#include "arp/ui/tool_bar.h"
#include "arp/ui/widgets.h"
#include "fep_deploy_dialog.h"
#include "studio_ui.h"

#include <QAction>
#include <QCloseEvent>
#include <QDockWidget>
#include <QFontMetrics>
#include <QFrame>
#include <QHeaderView>
#include <QLabel>
#include <QLayout>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QStyle>
#include <QShowEvent>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTableView>
#include <QTimer>
#include <QToolBar>
#include <QToolBox>
#include <QUndoGroup>
#include <QUndoStack>

namespace arp {
namespace studio {

namespace {

const char kGeometryKey[] = "frame/geometry";
const char kStateKey[] = "frame/state";
QString frameModule() {
    return StudioUi::tr("外框");
}

QFrame *statusSeparator(QWidget *parent) {
    QFrame *line = new QFrame(parent);
    line->setFrameShape(QFrame::VLine);
    line->setFrameShadow(QFrame::Sunken);
    return line;
}

QString roleText(arp::ui::Role role) {
    switch (role) {
    case arp::ui::Role::Maintenance:
        return StudioUi::tr("维护");
    case arp::ui::Role::Operator:
        return StudioUi::tr("值班员");
    case arp::ui::Role::Monitor:
        return StudioUi::tr("监视");
    case arp::ui::Role::Anonymous:
        break;
    }
    return StudioUi::tr("匿名");
}

}  // namespace

StudioWindow::StudioWindow(StudioRegistry *registry, StudioContext *context, QWidget *parent)
    : QMainWindow(parent),
      m_registry(registry),
      m_context(context),
      m_tabs(new QTabWidget(this)),
      m_toolbox(nullptr),
      m_navDock(nullptr),
      m_logDock(nullptr),
      m_logView(nullptr),
      m_undoGroup(new QUndoGroup(this)),
      m_commonBar(nullptr),
      m_chromePage(nullptr),
      m_productTitle(StudioUi::tr("组态工具")),
      m_program(QStringLiteral("arp_studio")),
      m_summary(StudioUi::tr("数据库组态、图形组态、通讯组态与程序化操作组态。")),
      m_closeAnswer(CloseAnswer::Ask),
      m_closePrompts(0),
      m_persistLayout(true),
      m_layoutRestored(false),
      m_dockSizesApplied(false) {
    setObjectName(QStringLiteral("studio.frame"));
    // [*] 是 Qt 的修改标记占位：setWindowModified(true) 时显示成「*」，否则不显示。
    setWindowTitle(StudioUi::tr("组态工具[*]"));
    setDockOptions(QMainWindow::AnimatedDocks | QMainWindow::AllowTabbedDocks);

    m_tabs->setObjectName(QStringLiteral("studio.documents"));
    m_tabs->setTabsClosable(true);
    m_tabs->setMovable(true);
    m_tabs->setDocumentMode(true);
    m_tabs->setUsesScrollButtons(true);
    m_tabs->setElideMode(Qt::ElideNone);
    setCentralWidget(m_tabs);

    buildActions();
    buildMenus();
    buildToolBars();
    buildDocks();
    buildStatusBar();

    connect(m_tabs, &QTabWidget::currentChanged, this, &StudioWindow::onCurrentTabChanged);
    connect(m_tabs, &QTabWidget::tabCloseRequested, this, &StudioWindow::onTabCloseRequested);
    connect(m_context, &StudioContext::openRequested, this, &StudioWindow::onOpenRequested);
    m_context->setPageCloser(
        [this](const QStringList &keys, const QString &keep) { return closePages(keys, keep); });
    m_context->setPageFinder([this](const QString &key) { return findPage(key); });
    connect(m_context, &StudioContext::sessionChanged, this, &StudioWindow::onSessionChanged);
    connect(m_undoGroup, &QUndoGroup::cleanChanged, this, &StudioWindow::updateEditActions);
    connect(m_undoGroup, &QUndoGroup::indexChanged, this, &StudioWindow::updateEditActions);

    const QFontMetrics metrics(font());
    resize(metrics.averageCharWidth() * 200, metrics.height() * 52);
    syncUndoStack();
    onSessionChanged();
    updateEditActions();
    updateStatus();
}

/* 页先于外框拆。页和它的撤销栈在析构中还会发信号（撤销栈清空命令、离开撤销组、页签切换），
 * 这些信号连到外框的槽；外框若等 QWidget 一层的析构再连带删页，槽就落在拆了一半的外框上。
 * 所以先断开页签、撤销组和各页到外框的连接，再在外框还完整时亲手删掉页（含已关闭、等 deleteLater
 * 的）。 */
StudioWindow::~StudioWindow() {
    m_context->setPageCloser(std::function<bool(const QStringList &, const QString &)>());
    m_context->setPageFinder(std::function<ConfigPage *(const QString &)>());
    detachPageChrome();
    disconnect(m_tabs, nullptr, this, nullptr);
    if (m_toolbox != nullptr) {
        disconnect(m_toolbox, nullptr, this, nullptr);
    }
    disconnect(m_undoGroup, nullptr, this, nullptr);
    for (int i = 0; i < m_sectionStacks.size(); ++i) {
        QUndoStack *stack = m_sectionStacks.at(i);
        disconnect(stack, nullptr, this, nullptr);
        m_undoGroup->removeStack(stack);
    }
    m_sectionStacks.clear();
    const QList<ConfigPage *> found = m_tabs->findChildren<ConfigPage *>();
    QList<QPointer<ConfigPage> > owned;
    for (int i = 0; i < found.size(); ++i) {
        if (found.at(i)->undoStack() != nullptr) {
            disconnect(found.at(i)->undoStack(), nullptr, this, nullptr);
        }
        disconnect(found.at(i), nullptr, this, nullptr);
        owned.append(found.at(i));
    }
    for (int i = 0; i < owned.size(); ++i) {
        delete owned.at(i).data();
    }
}

void StudioWindow::buildActions() {
    m_newAction = new QAction(StudioUi::tr("新建(&N)"), this);
    m_newAction->setShortcut(QKeySequence::New);
    m_openAction = new QAction(StudioUi::tr("打开(&O)"), this);
    m_openAction->setShortcut(QKeySequence::Open);
    m_openAction->setToolTip(StudioUi::tr("打开配置导航里选中的节点"));
    m_saveAction = new QAction(StudioUi::tr("保存(&S)"), this);
    m_saveAction->setShortcut(QKeySequence::Save);
    m_saveAllAction = new QAction(StudioUi::tr("全部保存(&L)"), this);
    m_saveAllAction->setShortcut(QKeySequence(Qt::CTRL + Qt::SHIFT + Qt::Key_S));
    m_closeAction = new QAction(StudioUi::tr("关闭(&C)"), this);
    m_closeAction->setShortcut(QKeySequence::Close);
    m_loginAction = new QAction(StudioUi::tr("登录(&I)…"), this);
    m_logoutAction = new QAction(StudioUi::tr("注销(&U)"), this);
    m_exitAction = new QAction(StudioUi::tr("退出(&X)"), this);
    m_exitAction->setShortcut(QKeySequence::Quit);

    m_undoAction = m_undoGroup->createUndoAction(this, StudioUi::tr("撤销"));
    m_undoAction->setShortcut(QKeySequence::Undo);
    m_redoAction = m_undoGroup->createRedoAction(this, StudioUi::tr("重做"));
    m_redoAction->setShortcut(QKeySequence::Redo);
    m_cutAction = new QAction(StudioUi::tr("剪切(&T)"), this);
    m_cutAction->setShortcut(QKeySequence::Cut);
    m_copyAction = new QAction(StudioUi::tr("复制(&C)"), this);
    m_copyAction->setShortcut(QKeySequence::Copy);
    m_pasteAction = new QAction(StudioUi::tr("粘贴(&P)"), this);
    m_pasteAction->setShortcut(QKeySequence::Paste);
    m_deleteAction = new QAction(StudioUi::tr("删除(&D)"), this);
    m_deleteAction->setShortcut(QKeySequence::Delete);
    m_selectAllAction = new QAction(StudioUi::tr("全选(&A)"), this);
    m_selectAllAction->setShortcut(QKeySequence::SelectAll);

    m_checkAction = new QAction(StudioUi::tr("检查当前页(&K)"), this);
    m_checkAction->setObjectName(QStringLiteral("action.checkCurrent"));
    m_checkAction->setShortcut(QKeySequence(Qt::Key_F7));
    m_checkAllAction = new QAction(StudioUi::tr("检查全部打开的页(&A)"), this);
    m_checkAllAction->setObjectName(QStringLiteral("action.checkAll"));
    m_checkProjectAction = new QAction(StudioUi::tr("全库与通讯配置检查(&P)"), this);
    m_checkProjectAction->setObjectName(QStringLiteral("action.checkProject"));
    m_repairProjectAction = new QAction(StudioUi::tr("自动修复序号与关联(&M)"), this);
    m_repairProjectAction->setObjectName(QStringLiteral("action.repairProject"));
    m_rebuildSeqAction = new QAction(StudioUi::tr("重算节点内序号(&Q)"), this);
    m_deployFepAction = new QAction(StudioUi::tr("下发前置配置(&D)…"), this);
    m_deployFepAction->setObjectName(QStringLiteral("action.deployFep"));
    m_reloadAction = new QAction(StudioUi::tr("重新读取配置库(&R)"), this);
    m_clearLogAction = new QAction(StudioUi::tr("清空信息输出(&E)"), this);
    m_aboutAction = new QAction(StudioUi::tr("关于组态工具(&A)"), this);

    const QList<QAction *> all = QList<QAction *>()
                                 << m_newAction << m_openAction << m_saveAction << m_saveAllAction
                                 << m_closeAction << m_cutAction << m_copyAction << m_pasteAction
                                 << m_deleteAction << m_selectAllAction << m_checkAction;
    for (int i = 0; i < all.size(); ++i) {
        all.at(i)->setShortcutContext(Qt::WindowShortcut);
    }

    connect(m_newAction, &QAction::triggered, this, [this]() {
        if (currentPage() != nullptr && currentPage()->supportsEdit(EditAction::New)) {
            currentPage()->triggerEdit(EditAction::New);
        }
    });
    connect(m_openAction, &QAction::triggered, this, &StudioWindow::onOpenSelected);
    connect(m_saveAction, &QAction::triggered, this, &StudioWindow::saveCurrent);
    connect(m_saveAllAction, &QAction::triggered, this, &StudioWindow::saveAll);
    connect(m_closeAction, &QAction::triggered, this, [this]() {
        if (currentPage() != nullptr) {
            closePage(currentPage());
        }
    });
    connect(m_loginAction, &QAction::triggered, this, &StudioWindow::loginRequested);
    connect(m_logoutAction, &QAction::triggered, this, &StudioWindow::logoutRequested);
    connect(m_exitAction, &QAction::triggered, this, &QWidget::close);

    struct EditBinding {
        QAction *action;
        EditAction edit;
    };
    const EditBinding bindings[] = {
        {m_cutAction, EditAction::Cut},       {m_copyAction, EditAction::Copy},
        {m_pasteAction, EditAction::Paste},   {m_deleteAction, EditAction::Delete},
        {m_selectAllAction, EditAction::SelectAll},
    };
    for (size_t i = 0; i < sizeof(bindings) / sizeof(bindings[0]); ++i) {
        const EditAction edit = bindings[i].edit;
        connect(bindings[i].action, &QAction::triggered, this, [this, edit]() {
            ConfigPage *page = currentPage();
            if (page != nullptr && page->supportsEdit(edit)) {
                page->triggerEdit(edit);
            }
        });
    }
    connect(m_checkAction, &QAction::triggered, this, &StudioWindow::checkCurrent);
    connect(m_checkAllAction, &QAction::triggered, this, &StudioWindow::checkAll);
    connect(m_checkProjectAction, &QAction::triggered, this, &StudioWindow::checkProject);
    connect(m_repairProjectAction, &QAction::triggered, this, &StudioWindow::repairProject);
    connect(m_rebuildSeqAction, &QAction::triggered, this, [this]() {
        if (!m_context->canEdit()) {
            return;
        }
        SeqInNodeReport rep;
        QString error;
        if (rebuildSeqInNode(m_context->store(), QString(), &rep, &error)) {
            m_context->report(
                MessageLevel::Info, frameModule(),
                StudioUi::tr("已完成节点内序号重算：处理 %1 个节点、%2 台装置，更新 %3 行")
                    .arg(rep.nodesProcessed)
                    .arg(rep.unitsProcessed)
                    .arg(rep.totalUpdated()));
        } else {
            m_context->report(MessageLevel::Error, frameModule(), error);
        }
    });
    connect(m_deployFepAction, &QAction::triggered, this, [this]() { openFepDeploy(); });
    connect(m_reloadAction, &QAction::triggered, this, [this]() {
        QString error;
        if (m_context->store()->reload(&error)) {
            m_context->report(MessageLevel::Info, frameModule(), StudioUi::tr("已重新读取配置库"));
        } else {
            m_context->report(MessageLevel::Error, frameModule(), error);
        }
    });
    connect(m_clearLogAction, &QAction::triggered, this, [this]() { m_context->messages()->clear(); });
    // 版本、提交号、编译时间与命令行 -v 同一份（arp_ui::showAbout）。
    connect(m_aboutAction, &QAction::triggered, this,
            [this]() { arp::ui::showAbout(this, m_productTitle, m_program, m_summary); });
}

void StudioWindow::setProduct(const QString &title, const QString &program,
                              const QString &summary) {
    m_productTitle = title;
    m_program = program;
    m_summary = summary;
    // [*] 是 Qt 的修改标记占位：setWindowModified(true) 时显示成「*」，否则不显示。
    setWindowTitle(title + QStringLiteral("[*]"));
    m_aboutAction->setText(StudioUi::tr("关于%1(&A)").arg(title));
}

QString StudioWindow::productTitle() const { return m_productTitle; }

void StudioWindow::setMaintenanceOnly(bool maintenanceOnly) {
    m_rebuildSeqAction->setVisible(!maintenanceOnly);
    m_deployFepAction->setVisible(!maintenanceOnly);
    m_checkProjectAction->setVisible(!maintenanceOnly);
    m_repairProjectAction->setVisible(!maintenanceOnly);
}

void StudioWindow::buildMenus() {
    m_fileMenu = menuBar()->addMenu(StudioUi::tr("文件(&F)"));
    m_fileMenu->addAction(m_newAction);
    m_fileMenu->addAction(m_openAction);
    m_fileMenu->addAction(m_saveAction);
    m_fileMenu->addAction(m_saveAllAction);
    m_fileMenu->addAction(m_closeAction);
    m_fileMenu->addSeparator();
    m_fileMenu->addAction(m_loginAction);
    m_fileMenu->addAction(m_logoutAction);
    m_fileMenu->addSeparator();
    m_fileMenu->addAction(m_exitAction);

    m_editMenu = menuBar()->addMenu(StudioUi::tr("编辑(&E)"));
    m_editMenu->addAction(m_undoAction);
    m_editMenu->addAction(m_redoAction);
    m_editMenu->addSeparator();
    m_editMenu->addAction(m_cutAction);
    m_editMenu->addAction(m_copyAction);
    m_editMenu->addAction(m_pasteAction);
    m_editMenu->addAction(m_deleteAction);
    m_editMenu->addSeparator();
    m_editMenu->addAction(m_selectAllAction);

    m_viewMenu = menuBar()->addMenu(StudioUi::tr("视图(&V)"));
    m_insertMenu = menuBar()->addMenu(StudioUi::tr("插入(&I)"));
    m_arrangeMenu = menuBar()->addMenu(StudioUi::tr("排列(&A)"));
    m_insertMenu->setObjectName(QStringLiteral("menu.insert"));
    m_arrangeMenu->setObjectName(QStringLiteral("menu.arrange"));
    m_insertMenu->menuAction()->setVisible(false);
    m_arrangeMenu->menuAction()->setVisible(false);

    m_toolsMenu = menuBar()->addMenu(StudioUi::tr("工具(&T)"));
    m_toolsMenu->addAction(m_rebuildSeqAction);
    m_toolsMenu->addAction(m_deployFepAction);
    m_toolsMenu->addSeparator();
    m_toolsMenu->addAction(m_reloadAction);
    m_toolsMenu->addAction(m_clearLogAction);

    m_checkMenu = menuBar()->addMenu(StudioUi::tr("检查(&K)"));
    m_checkMenu->addAction(m_checkAction);
    m_checkMenu->addAction(m_checkAllAction);
    m_checkMenu->addSeparator();
    m_checkMenu->addAction(m_checkProjectAction);
    m_checkMenu->addAction(m_repairProjectAction);

    m_windowMenu = menuBar()->addMenu(StudioUi::tr("窗口(&W)"));
    connect(m_windowMenu, &QMenu::aboutToShow, this, &StudioWindow::rebuildWindowMenu);
    rebuildWindowMenu();

    m_helpMenu = menuBar()->addMenu(StudioUi::tr("帮助(&H)"));
    m_helpMenu->addAction(m_aboutAction);
}

void StudioWindow::buildToolBars() {
    using arp::ui::IconKind;
    using arp::ui::Icons;
    arp::ui::ToolBar *bar = new arp::ui::ToolBar(StudioUi::tr("常用"), QStringLiteral("toolbar.common"), this);
    bar->addCommand(m_newAction, IconKind::New);
    bar->addCommand(m_openAction, IconKind::Open);
    bar->addCommand(m_saveAction, IconKind::Save);
    bar->addSeparator();
    // 撤销、重做的文字随命令变（「撤销 插入矩形」），只配图标，悬停提示交给 Qt 跟随文字。
    m_undoAction->setIcon(Icons::icon(IconKind::Undo));
    m_redoAction->setIcon(Icons::icon(IconKind::Redo));
    bar->addAction(m_undoAction);
    bar->addAction(m_redoAction);
    bar->addSeparator();
    bar->addCommand(m_cutAction, IconKind::Cut);
    bar->addCommand(m_copyAction, IconKind::Copy);
    bar->addCommand(m_pasteAction, IconKind::Paste);
    bar->addCommand(m_deleteAction, IconKind::Delete);
    bar->addSeparator();
    bar->addCommand(m_checkAction, IconKind::Check);
    addToolBar(bar);
    m_commonBar = bar;
}

void StudioWindow::buildDocks() {
    const QFontMetrics metrics(font());
    const int gap = arp::ui::Metrics::gap();

    m_toolbox = new QToolBox;
    m_toolbox->setObjectName(QStringLiteral("studio.navigator"));
    const QList<NavigatorSection *> sections = m_registry->sections();
    for (int i = 0; i < sections.size(); ++i) {
        QWidget *widget = sections.at(i)->createWidget(m_context, m_toolbox);
        if (widget == nullptr) {
            continue;
        }
        widget->setContentsMargins(gap, gap, gap, gap);
        m_toolbox->addItem(widget, sections.at(i)->title());
        m_sections.append(qMakePair(sections.at(i), widget));
        QUndoStack *stack = sections.at(i)->undoStack(widget);
        if (stack != nullptr && !m_sectionStacks.contains(stack)) {
            m_sectionStacks.append(stack);
            m_undoGroup->addStack(stack);
            // 导航或端口规约参数改动后把该撤销栈设为活动，外框「编辑 → 撤销/重做」即可直接撤回。
            connect(stack, &QUndoStack::indexChanged, this, [this, stack](int) {
                if (m_context != nullptr && m_context->canEdit() && stack->count() > 0) {
                    m_undoGroup->setActiveStack(stack);
                    updateEditActions();
                }
            });
        }
    }
    connect(m_toolbox, &QToolBox::currentChanged, this, [this](int) {
        if (currentPage() == nullptr || currentPage()->undoStack() == nullptr) {
            syncUndoStack();
            updateEditActions();
        }
    });
    m_navDock = new QDockWidget(StudioUi::tr("配置导航"), this);
    m_navDock->setObjectName(QStringLiteral("dock.navigator"));
    m_navDock->setWidget(m_toolbox);
    m_navDock->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetClosable);
    m_toolbox->setMinimumWidth(metrics.averageCharWidth() * 38);
    addDockWidget(Qt::LeftDockWidgetArea, m_navDock);

    // 右边不设属性停靠窗（用户 2026-11-30「组态内的属性窗口貌似冗余无必要」）：表格页的字段就在表格
    // 里改，报表页的单元格格式、统计设置收在报表页的工具条和右键菜单里，文档区占满导航右边。

    m_logView = new QTableView;
    m_logView->setObjectName(QStringLiteral("studio.messages"));
    m_logView->setModel(m_context->messages());
    m_logView->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_logView->setSelectionMode(QAbstractItemView::SingleSelection);
    m_logView->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_logView->setWordWrap(false);
    m_logView->verticalHeader()->setVisible(false);
    m_logView->verticalHeader()->setDefaultSectionSize(arp::ui::Metrics::rowHeight(metrics));
    m_logView->horizontalHeader()->setStretchLastSection(true);
    m_logView->horizontalHeader()->resizeSection(MessageLog::ColumnSequence,
                                                 metrics.averageCharWidth() * 7);
    m_logView->horizontalHeader()->resizeSection(
        MessageLog::ColumnTime, metrics.horizontalAdvance(QStringLiteral("00:00:00")) + gap * 4);
    m_logView->horizontalHeader()->resizeSection(
        MessageLog::ColumnLevel, metrics.horizontalAdvance(StudioUi::tr("警告")) + gap * 6);
    m_logView->horizontalHeader()->resizeSection(MessageLog::ColumnModule,
                                                 metrics.averageCharWidth() * 16);
    m_logView->setMinimumHeight(arp::ui::Metrics::rowHeight(metrics) * 4);
    // 竖向不扩张：窗口变高时多出的高度全给文档区，信息输出保持原来的行数。
    m_logView->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    connect(m_logView, &QAbstractItemView::doubleClicked, this,
            [this](const QModelIndex &index) { activateMessage(index.row()); });
    connect(m_context->messages(), &MessageLog::appended, m_logView, [this](int) {
        m_logView->scrollToBottom();
    });
    m_logDock = new QDockWidget(StudioUi::tr("信息输出"), this);
    m_logDock->setObjectName(QStringLiteral("dock.messages"));
    m_logDock->setWidget(m_logView);
    m_logDock->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetClosable);
    addDockWidget(Qt::BottomDockWidgetArea, m_logDock);
    setCorner(Qt::BottomLeftCorner, Qt::BottomDockWidgetArea);
    setCorner(Qt::BottomRightCorner, Qt::BottomDockWidgetArea);

    m_viewMenu->addAction(m_navDock->toggleViewAction());
    m_viewMenu->addAction(m_logDock->toggleViewAction());
    m_viewMenu->addAction(m_commonBar->toggleViewAction());
}

void StudioWindow::buildStatusBar() {
    m_dbLabel = new QLabel(this);
    m_userLabel = new QLabel(this);
    m_hintLabel = new QLabel(this);
    m_modifiedLabel = new QLabel(this);
    m_dbLabel->setObjectName(QStringLiteral("status.database"));
    m_userLabel->setObjectName(QStringLiteral("status.user"));
    m_hintLabel->setObjectName(QStringLiteral("status.hint"));
    m_modifiedLabel->setObjectName(QStringLiteral("status.modified"));
    const int gap = arp::ui::Metrics::gap();
    QLabel *const labels[] = {m_dbLabel, m_userLabel, m_hintLabel, m_modifiedLabel};
    for (size_t i = 0; i < sizeof(labels) / sizeof(labels[0]); ++i) {
        labels[i]->setContentsMargins(gap, 0, gap, 0);
        /* 窄屏时状态栏的字可以截短，不能把整个窗口撑得比屏幕宽。 */
        labels[i]->setMinimumWidth(1);
    }
    statusBar()->addWidget(m_dbLabel);
    statusBar()->addWidget(statusSeparator(this));
    statusBar()->addWidget(m_userLabel);
    statusBar()->addWidget(statusSeparator(this));
    statusBar()->addWidget(m_hintLabel, 1);
    statusBar()->addPermanentWidget(statusSeparator(this));
    statusBar()->addPermanentWidget(m_modifiedLabel);
}

ConfigPage *StudioWindow::findPage(const QString &pageKey) const {
    for (int i = 0; i < m_tabs->count(); ++i) {
        ConfigPage *page = qobject_cast<ConfigPage *>(m_tabs->widget(i));
        if (page != nullptr && page->pageKey() == pageKey) {
            return page;
        }
    }
    return nullptr;
}

ConfigPage *StudioWindow::openPage(const QString &pageKey) {
    ConfigPage *existing = findPage(pageKey);
    if (existing != nullptr) {
        m_tabs->setCurrentWidget(existing);
        return existing;
    }
    QString error;
    ConfigPage *page = m_registry->createPage(pageKey, m_context, m_tabs, &error);
    if (page == nullptr) {
        m_context->report(MessageLevel::Error, frameModule(),
                          StudioUi::tr("打不开 %1：%2").arg(pageKey, error));
        return nullptr;
    }
    attachPage(page);
    return page;
}

void StudioWindow::attachPage(ConfigPage *page) {
    page->setEditable(m_context->canEdit());
    if (QUndoStack *stack = page->undoStack()) {
        m_undoGroup->addStack(stack);
        connect(stack, &QUndoStack::indexChanged, this, [this, page, stack](int) {
            if (stack->count() > 0 && currentPage() == page) {
                m_undoGroup->setActiveStack(stack);
                updateEditActions();
            }
        });
    }
    connect(page, &ConfigPage::modifiedChanged, this, &StudioWindow::onPageModified);
    connect(page, &ConfigPage::titleChanged, this, &StudioWindow::onPageTitle);
    connect(page, &ConfigPage::editStateChanged, this, &StudioWindow::updateEditActions);
    connect(page, &ConfigPage::statusHintChanged, this, &StudioWindow::updateStatus);
    const int index = m_tabs->addTab(page, tabText(page));
    m_tabs->setTabToolTip(index, page->pageKey());
    m_tabs->setCurrentIndex(index);
}

QString StudioWindow::tabText(ConfigPage *page) const {
    return page->isModified() ? page->pageTitle() + QStringLiteral(" *") : page->pageTitle();
}

void StudioWindow::refreshTabText(ConfigPage *page) {
    const int index = m_tabs->indexOf(page);
    if (index >= 0) {
        m_tabs->setTabText(index, tabText(page));
    }
}

ConfigPage *StudioWindow::currentPage() const {
    return qobject_cast<ConfigPage *>(m_tabs->currentWidget());
}

QList<ConfigPage *> StudioWindow::pages() const {
    QList<ConfigPage *> result;
    for (int i = 0; i < m_tabs->count(); ++i) {
        ConfigPage *page = qobject_cast<ConfigPage *>(m_tabs->widget(i));
        if (page != nullptr) {
            result.append(page);
        }
    }
    return result;
}

int StudioWindow::askSave(ConfigPage *page) {
    ++m_closePrompts;
    const bool editable = m_context != nullptr && m_context->canEdit();
    switch (m_closeAnswer) {
    case CloseAnswer::Save:
        return editable ? QMessageBox::Save : QMessageBox::Cancel;
    case CloseAnswer::Discard:
        return QMessageBox::Discard;
    case CloseAnswer::Cancel:
        return QMessageBox::Cancel;
    case CloseAnswer::Ask:
        break;
    }
    QMessageBox box(this);
    box.setIcon(QMessageBox::Question);
    box.setWindowTitle(m_productTitle);
    box.setText(editable ? StudioUi::tr("「%1」有未保存的修改。").arg(page->pageTitle())
                         : StudioUi::tr("「%1」有未保存的修改（当前为只读模式，不能保存）。")
                               .arg(page->pageTitle()));
    QPushButton *save = box.addButton(StudioUi::tr("保存"), QMessageBox::AcceptRole);
    QPushButton *discard = box.addButton(StudioUi::tr("不保存"), QMessageBox::DestructiveRole);
    QPushButton *cancel = box.addButton(StudioUi::tr("取消"), QMessageBox::RejectRole);
    save->setEnabled(editable);
    box.setDefaultButton(editable ? save : cancel);
    box.exec();
    if (editable && box.clickedButton() == save) {
        return QMessageBox::Save;
    }
    if (box.clickedButton() == discard) {
        return QMessageBox::Discard;
    }
    return QMessageBox::Cancel;
}

bool StudioWindow::closePage(ConfigPage *page) {
    if (page == nullptr) {
        return true;
    }
    if (page->isModified()) {
        const int answer = askSave(page);
        if (answer == QMessageBox::Cancel) {
            return false;
        }
        if (answer == QMessageBox::Save) {
            if (m_context == nullptr || !m_context->canEdit()) {
                if (m_context != nullptr) {
                    m_context->report(MessageLevel::Warning, frameModule(),
                                      StudioUi::tr("当前为只读模式，登录维护角色后才能保存「%1」")
                                          .arg(page->pageTitle()),
                                      page->pageKey());
                }
                return false;
            }
            QString error;
            if (!page->save(&error)) {
                m_context->report(MessageLevel::Error, frameModule(),
                                  StudioUi::tr("「%1」保存失败：%2").arg(page->pageTitle(), error),
                                  page->pageKey());
                if (isVisible() && !testAttribute(Qt::WA_DontShowOnScreen)) {
                    arp::ui::Notice::warning(
                        this, StudioUi::tr("保存提示"),
                        StudioUi::tr("「%1」未保存，请按提示修改：\n%2").arg(page->pageTitle(), error));
                }
                return false;
            }
        }
    }
    if (m_chromePage == page) {
        detachPageChrome();
    }
    if (page->undoStack() != nullptr) {
        disconnect(page->undoStack(), nullptr, this, nullptr);
        m_undoGroup->removeStack(page->undoStack());
    }
    m_tabs->removeTab(m_tabs->indexOf(page));
    page->deleteLater();
    syncUndoStack();
    updateEditActions();
    updateStatus();
    return true;
}

bool StudioWindow::closeAllPages() {
    const QList<ConfigPage *> all = pages();
    for (int i = 0; i < all.size(); ++i) {
        if (!closePage(all.at(i))) {
            return false;
        }
    }
    return true;
}

bool StudioWindow::closePages(const QStringList &pageKeys, const QString &keepKey) {
    const QList<ConfigPage *> all = pages();
    for (int i = 0; i < all.size(); ++i) {
        const QString key = all.at(i)->pageKey();
        const bool wanted = pageKeys.isEmpty() ? key != keepKey : pageKeys.contains(key);
        if (wanted && !closePage(all.at(i))) {
            return false;
        }
    }
    return true;
}

bool StudioWindow::saveCurrent() {
    if (m_context == nullptr || !m_context->canEdit()) {
        if (m_context != nullptr) {
            m_context->report(MessageLevel::Warning, frameModule(),
                              StudioUi::tr("当前为只读模式，登录维护角色后才能保存"));
        }
        return false;
    }
    ConfigPage *page = currentPage();
    if (page == nullptr || !page->isModified()) {
        return true;
    }
    QString error;
    if (!page->save(&error)) {
        m_context->report(MessageLevel::Error, frameModule(),
                          StudioUi::tr("「%1」保存失败：%2").arg(page->pageTitle(), error),
                          page->pageKey());
        if (isVisible() && !testAttribute(Qt::WA_DontShowOnScreen)) {
            arp::ui::Notice::warning(
                this, StudioUi::tr("保存提示"),
                StudioUi::tr("「%1」未保存，请按提示修改：\n%2").arg(page->pageTitle(), error));
        }
        return false;
    }
    m_context->report(MessageLevel::Info, frameModule(),
                      StudioUi::tr("「%1」已保存").arg(page->pageTitle()), page->pageKey());
    return true;
}

bool StudioWindow::saveAll() {
    if (m_context == nullptr || !m_context->canEdit()) {
        if (m_context != nullptr) {
            m_context->report(MessageLevel::Warning, frameModule(),
                              StudioUi::tr("当前为只读模式，登录维护角色后才能保存"));
        }
        return false;
    }
    bool ok = true;
    QStringList failed;
    const QList<ConfigPage *> all = pages();
    for (int i = 0; i < all.size(); ++i) {
        if (!all.at(i)->isModified()) {
            continue;
        }
        QString error;
        if (all.at(i)->save(&error)) {
            m_context->report(MessageLevel::Info, frameModule(),
                              StudioUi::tr("「%1」已保存").arg(all.at(i)->pageTitle()), all.at(i)->pageKey());
        } else {
            ok = false;
            m_context->report(MessageLevel::Error, frameModule(),
                              StudioUi::tr("「%1」保存失败：%2").arg(all.at(i)->pageTitle(), error),
                              all.at(i)->pageKey());
            failed.append(StudioUi::tr("「%1」：\n%2").arg(all.at(i)->pageTitle(), error));
        }
    }
    if (!ok && isVisible() && !testAttribute(Qt::WA_DontShowOnScreen)) {
        arp::ui::Notice::warning(
            this, StudioUi::tr("保存提示"),
            StudioUi::tr("以下页面未保存，请按提示修改：\n\n%1").arg(failed.join(QStringLiteral("\n\n"))));
    }
    return ok;
}

void StudioWindow::finishCheckFeedback(int beforeLogCount, const QString &scopeTitle) {
    if (m_logDock != nullptr) {
        if (!m_logDock->isVisible()) {
            m_logDock->show();
        }
        m_logDock->raise();
    }
    int errors = 0;
    int warnings = 0;
    int firstIssueRow = -1;
    const int total = m_context->messages()->rowCount();
    for (int r = qMax(0, beforeLogCount); r < total; ++r) {
        const MessageEntry &entry = m_context->messages()->entry(r);
        if (entry.level == MessageLevel::Error) {
            ++errors;
            if (firstIssueRow < 0) {
                firstIssueRow = r;
            }
        } else if (entry.level == MessageLevel::Warning) {
            ++warnings;
            if (firstIssueRow < 0) {
                firstIssueRow = r;
            }
        }
    }
    if (m_logView != nullptr && total > beforeLogCount) {
        const int focusRow = firstIssueRow >= 0 ? firstIssueRow : (total - 1);
        const QModelIndex idx = m_context->messages()->index(focusRow, 0);
        if (idx.isValid()) {
            m_logView->selectRow(focusRow);
            m_logView->scrollTo(idx);
        }
    }
    if (statusBar() != nullptr) {
        if (errors == 0 && warnings == 0) {
            statusBar()->showMessage(StudioUi::tr("%1：检查通过，未发现问题").arg(scopeTitle), 8000);
        } else {
            statusBar()->showMessage(
                StudioUi::tr("%1：发现 %2 个错误、%3 个警告")
                    .arg(scopeTitle)
                    .arg(errors)
                    .arg(warnings),
                8000);
        }
    }
}

void StudioWindow::checkCurrent() {
    const int before = m_context->messages()->rowCount();
    ConfigPage *page = currentPage();
    if (page == nullptr) {
        m_context->report(MessageLevel::Info, frameModule(), StudioUi::tr("当前没有打开的组态页"));
        finishCheckFeedback(before, StudioUi::tr("当前页检查"));
        return;
    }
    page->runCheck(m_context);
    finishCheckFeedback(before, page->pageTitle());
}

void StudioWindow::checkAll() {
    const int before = m_context->messages()->rowCount();
    const QList<ConfigPage *> all = pages();
    if (all.isEmpty()) {
        m_context->report(MessageLevel::Info, frameModule(), StudioUi::tr("当前没有打开的组态页"));
        finishCheckFeedback(before, StudioUi::tr("打开页检查"));
        return;
    }
    for (int i = 0; i < all.size(); ++i) {
        all.at(i)->runCheck(m_context);
    }
    finishCheckFeedback(before, StudioUi::tr("全部打开页检查"));
}

void StudioWindow::checkProject() {
    const int before = m_context->messages()->rowCount();
    const QList<ConfigPage *> all = pages();
    QList<ConfigPage *> dirtyPages;
    QList<const RecordBuffer *> dirtyBuffers;
    for (int i = 0; i < all.size(); ++i) {
        if (all.at(i)->isModified()) {
            dirtyPages.append(all.at(i));
            dirtyBuffers.append(all.at(i)->checkBuffers());
        }
    }
    if (!dirtyPages.isEmpty()) {
        m_context->report(
            MessageLevel::Info, frameModule(),
            StudioUi::tr("检测到 %1 个打开页含未保存修改，本次全库检查已合并未保存内容一并校验")
                .arg(dirtyPages.size()));
        for (int i = 0; i < dirtyPages.size(); ++i) {
            if (RecordPage *rec = qobject_cast<RecordPage *>(dirtyPages.at(i))) {
                QStringList problems;
                rec->collectProblems(&problems);
                for (int p = 0; p < problems.size(); ++p) {
                    m_context->report(MessageLevel::Error, frameModule(),
                                      QStringLiteral("%1：%2").arg(
                                          rec->pageTitle(),
                                          problems.at(p).section(QLatin1Char('\t'), 1)),
                                      rec->pageKey(),
                                      problems.at(p).section(QLatin1Char('\t'), 0, 0));
                }
            }
        }
    }

    StudioStore overlaySnapshot;
    if (!dirtyBuffers.isEmpty() && m_context->store() != nullptr) {
        m_context->store()->buildCheckSnapshot(dirtyBuffers, &overlaySnapshot);
        m_context->setCheckStore(&overlaySnapshot);
    }
    const QList<FullCheckHook> hooks = m_registry->fullChecks();
    for (int i = 0; i < hooks.size(); ++i) {
        hooks.at(i)(m_context);
    }
    m_context->setCheckStore(nullptr);
    finishCheckFeedback(before, StudioUi::tr("全库配置检查"));
}

bool StudioWindow::repairProject() {
    const int before = m_context->messages()->rowCount();
    if (!m_context->canEdit()) {
        m_context->report(MessageLevel::Warning, frameModule(),
                          StudioUi::tr("当前为只读模式，登录维护角色后才能执行自动修复"));
        finishCheckFeedback(before, StudioUi::tr("自动修复"));
        return false;
    }
    const QList<ConfigPage *> all = pages();
    for (int i = 0; i < all.size(); ++i) {
        if (all.at(i)->isModified()) {
            m_context->report(MessageLevel::Warning, frameModule(),
                              StudioUi::tr("存在未保存的页面修改，请先全部保存或撤销后再执行自动修复"),
                              all.at(i)->pageKey());
            finishCheckFeedback(before, StudioUi::tr("自动修复"));
            return false;
        }
    }
    const QList<RepairHook> hooks = m_registry->repairHooks();
    bool ok = true;
    for (int i = 0; i < hooks.size(); ++i) {
        ok = hooks.at(i)(m_context) && ok;
    }
    finishCheckFeedback(before, StudioUi::tr("自动修复序号与关联"));
    return ok;
}

bool StudioWindow::openFepDeploy() {
    if (m_context == nullptr || !m_context->canEdit()) {
        const QString reason =
            (m_context == nullptr || !m_context->session().isLoggedIn())
                ? StudioUi::tr("未登录，禁止下发或回滚前置配置；请先使用维护账户登录")
                : StudioUi::tr("当前账号（%1）没有维护权限，禁止下发或回滚前置配置")
                      .arg(m_context->session().userName());
        if (m_context != nullptr) {
            m_context->report(MessageLevel::Warning, frameModule(), reason);
        }
        if (isVisible() && !testAttribute(Qt::WA_DontShowOnScreen)) {
            arp::ui::Notice::warning(this, StudioUi::tr("下发前置配置"), reason);
        }
        return false;
    }
    FepDeployDialog dlg(m_context, this);
    dlg.exec();
    return true;
}

bool StudioWindow::activateMessage(int row) {
    const MessageEntry &entry = m_context->messages()->entry(row);
    if (entry.pageKey.isEmpty()) {
        return false;
    }
    ConfigPage *page = openPage(entry.pageKey);
    if (page == nullptr) {
        return false;
    }
    if (!entry.objectKey.isEmpty()) {
        page->focusObject(entry.objectKey);
    }
    return true;
}

void StudioWindow::setCloseAnswer(CloseAnswer answer) {
    m_closeAnswer = answer;
}

CloseAnswer StudioWindow::closeAnswer() const {
    return m_closeAnswer;
}

int StudioWindow::closePromptCount() const {
    return m_closePrompts;
}

void StudioWindow::setPersistLayout(bool persist) {
    m_persistLayout = persist;
}

void StudioWindow::restoreLayout() {
    if (!m_persistLayout) {
        return;
    }
    QSettings settings;
    restoreGeometry(settings.value(QLatin1String(kGeometryKey)).toByteArray());
    m_layoutRestored = restoreState(settings.value(QLatin1String(kStateKey)).toByteArray());
}

void StudioWindow::showEvent(QShowEvent *event) {
    QMainWindow::showEvent(event);
    if (m_dockSizesApplied || m_layoutRestored) {
        return;
    }
    m_dockSizesApplied = true;
    // 没有记住的版面时，信息输出只占表头加六行：消息不多时不挤占文档区，拖大后由 QSettings 记住。
    // 等首次显示的版面排定后再调，此前停靠区的尺寸还会被重排覆盖。
    QTimer::singleShot(0, this, [this]() {
        if (dockWidgetArea(m_logDock) != Qt::BottomDockWidgetArea) {
            return;
        }
        const int row = arp::ui::Metrics::rowHeight(QFontMetrics(m_logView->font()));
        const int titleBar = m_logDock->height() - m_logView->height();
        const int height = titleBar + m_logView->horizontalHeader()->sizeHint().height() + row * 6
                           + m_logView->frameWidth() * 2;
        resizeDocks(QList<QDockWidget *>() << m_logDock, QList<int>() << height, Qt::Vertical);
    });
}

void StudioWindow::adaptToScreen(const QSize &available) {
    layout()->activate();
    if (minimumSizeHint().height() > available.height()) {
        removeDockWidget(m_logDock);
        addDockWidget(Qt::LeftDockWidgetArea, m_logDock);
        m_logDock->show();
        tabifyDockWidget(m_navDock, m_logDock);
        m_navDock->raise();
        layout()->invalidate();
        layout()->activate();
    }
}

QToolBox *StudioWindow::navigator() const {
    return m_toolbox;
}

QTabWidget *StudioWindow::documentTabs() const {
    return m_tabs;
}

QTableView *StudioWindow::messageView() const {
    return m_logView;
}

QMenu *StudioWindow::pageMenuSlot(PageMenu which) const {
    switch (which) {
    case PageMenu::Insert:
        return m_insertMenu;
    case PageMenu::Arrange:
        return m_arrangeMenu;
    case PageMenu::View:
        return m_viewMenu;
    }
    return nullptr;
}

QToolBar *StudioWindow::commonToolBar() const {
    return m_commonBar;
}

QList<QToolBar *> StudioWindow::activePageToolBars() const {
    return m_pageBars;
}

QAction *StudioWindow::editAction(EditAction action) const {
    switch (action) {
    case EditAction::New:
        return m_newAction;
    case EditAction::Cut:
        return m_cutAction;
    case EditAction::Copy:
        return m_copyAction;
    case EditAction::Paste:
        return m_pasteAction;
    case EditAction::Delete:
        return m_deleteAction;
    case EditAction::SelectAll:
        return m_selectAllAction;
    }
    return nullptr;
}

QAction *StudioWindow::undoAction() const {
    return m_undoAction;
}

QAction *StudioWindow::redoAction() const {
    return m_redoAction;
}

QAction *StudioWindow::saveAction() const {
    return m_saveAction;
}

QLabel *StudioWindow::hintLabel() const {
    return m_hintLabel;
}

int StudioWindow::sectionCount() const {
    return m_sections.size();
}

QString StudioWindow::sectionTitle(int index) const {
    return index >= 0 && index < m_sections.size() ? m_sections.at(index).first->title() : QString();
}

QWidget *StudioWindow::sectionWidget(int index) const {
    return index >= 0 && index < m_sections.size() ? m_sections.at(index).second : nullptr;
}

void StudioWindow::closeEvent(QCloseEvent *event) {
    if (!closeAllPages()) {
        event->ignore();
        return;
    }
    if (m_persistLayout) {
        QSettings settings;
        settings.setValue(QLatin1String(kGeometryKey), saveGeometry());
        settings.setValue(QLatin1String(kStateKey), saveState());
    }
    event->accept();
}

void StudioWindow::onOpenRequested(const QString &pageKey, const QString &objectKey) {
    ConfigPage *page = openPage(pageKey);
    if (page != nullptr && !objectKey.isEmpty()) {
        page->focusObject(objectKey);
    }
}

void StudioWindow::onOpenSelected() {
    const int index = m_toolbox->currentIndex();
    if (index < 0 || index >= m_sections.size()) {
        return;
    }
    const QString key = m_sections.at(index).first->selectedPageKey(m_sections.at(index).second);
    if (key.isEmpty()) {
        m_context->report(MessageLevel::Info, frameModule(),
                          StudioUi::tr("先在配置导航里选中要打开的节点"));
        return;
    }
    openPage(key);
}

void StudioWindow::detachPageChrome() {
    if (!m_pageBars.isEmpty()) {
        removeToolBarBreak(m_pageBars.first());
    }
    for (int i = 0; i < m_pageBars.size(); ++i) {
        removeToolBar(m_pageBars.at(i));
        m_pageBars.at(i)->setParent(m_chromePage);
        m_pageBars.at(i)->hide();
    }
    m_pageBars.clear();
    for (int i = 0; i < m_pageViewActions.size(); ++i) {
        m_viewMenu->removeAction(m_pageViewActions.at(i));
    }
    m_pageViewActions.clear();
    m_insertMenu->clear();
    m_arrangeMenu->clear();
    m_insertMenu->menuAction()->setVisible(false);
    m_arrangeMenu->menuAction()->setVisible(false);
    m_chromePage = nullptr;
}

/* 当前页的工具条按顺序接在常用工具条后面，一行放不下的那条另起一行，可以排好几行
 * （docs/ui/studio-frame.md 第 2 节）。 */
void StudioWindow::placePageToolBars() {
    int used = m_commonBar->isVisible() ? m_commonBar->sizeHint().width() : 0;
    for (int i = 0; i < m_pageBars.size(); ++i) {
        QToolBar *bar = m_pageBars.at(i);
        const int need = bar->sizeHint().width();
        const bool wrap = used > 0 && used + need > width();
        if (wrap && !toolBarBreak(bar)) {
            insertToolBarBreak(bar);
        } else if (!wrap && toolBarBreak(bar)) {
            removeToolBarBreak(bar);
        }
        used = wrap ? need : used + need;
    }
}

void StudioWindow::resizeEvent(QResizeEvent *event) {
    QMainWindow::resizeEvent(event);
    placePageToolBars();
}

void StudioWindow::attachPageChrome(ConfigPage *page) {
    m_chromePage = page;
    if (page == nullptr) {
        return;
    }
    m_pageBars = page->pageToolBars();
    for (int i = 0; i < m_pageBars.size(); ++i) {
        addToolBar(Qt::TopToolBarArea, m_pageBars.at(i));
        m_pageBars.at(i)->show();
    }
    placePageToolBars();
    const PageMenu which[] = {PageMenu::Insert, PageMenu::Arrange};
    QMenu *targets[] = {m_insertMenu, m_arrangeMenu};
    for (int i = 0; i < 2; ++i) {
        QMenu *menu = page->pageMenu(which[i]);
        if (menu != nullptr && !menu->actions().isEmpty()) {
            targets[i]->addActions(menu->actions());
            targets[i]->menuAction()->setVisible(true);
        }
    }
    QMenu *view = page->pageMenu(PageMenu::View);
    if (view != nullptr && !view->actions().isEmpty()) {
        m_pageViewActions.append(m_viewMenu->addSeparator());
        const QList<QAction *> actions = view->actions();
        m_viewMenu->addActions(actions);
        m_pageViewActions.append(actions);
    }
}

QUndoStack *StudioWindow::currentSectionUndoStack() const {
    const int index = m_toolbox == nullptr ? -1 : m_toolbox->currentIndex();
    if (index < 0 || index >= m_sections.size()) {
        return nullptr;
    }
    return m_sections.at(index).first->undoStack(m_sections.at(index).second);
}

void StudioWindow::syncUndoStack() {
    if (m_context == nullptr || !m_context->canEdit()) {
        m_undoGroup->setActiveStack(nullptr);
        return;
    }
    ConfigPage *page = currentPage();
    QUndoStack *stack = page != nullptr ? page->undoStack() : nullptr;
    if (stack == nullptr) {
        stack = currentSectionUndoStack();
    }
    m_undoGroup->setActiveStack(stack);
}

void StudioWindow::onCurrentTabChanged(int index) {
    Q_UNUSED(index);
    ConfigPage *page = currentPage();
    if (page == m_chromePage) {
        return;
    }
    detachPageChrome();
    attachPageChrome(page);
    syncUndoStack();
    updateEditActions();
    updateStatus();
}

void StudioWindow::onTabCloseRequested(int index) {
    closePage(qobject_cast<ConfigPage *>(m_tabs->widget(index)));
}

void StudioWindow::onPageModified() {
    ConfigPage *page = qobject_cast<ConfigPage *>(sender());
    if (page != nullptr) {
        refreshTabText(page);
    }
    updateEditActions();
    updateStatus();
}

void StudioWindow::onPageTitle() {
    ConfigPage *page = qobject_cast<ConfigPage *>(sender());
    if (page != nullptr) {
        refreshTabText(page);
    }
}

void StudioWindow::onSessionChanged() {
    const bool editable = m_context->canEdit();
    const QList<ConfigPage *> all = pages();
    for (int i = 0; i < all.size(); ++i) {
        all.at(i)->setEditable(editable);
    }
    const bool loggedIn = m_context->session().isLoggedIn();
    m_loginAction->setEnabled(!loggedIn);
    m_logoutAction->setEnabled(loggedIn && m_context->sessionOrigin() == SessionOrigin::Local);
    syncUndoStack();
    updateEditActions();
    updateStatus();
}

void StudioWindow::updateEditActions() {
    ConfigPage *page = currentPage();
    m_newAction->setEnabled(page != nullptr && page->supportsEdit(EditAction::New));
    m_saveAction->setEnabled(page != nullptr && page->isModified() && page->isEditable());
    bool anyModified = false;
    const QList<ConfigPage *> all = pages();
    for (int i = 0; i < all.size(); ++i) {
        anyModified = anyModified || all.at(i)->isModified();
    }
    m_saveAllAction->setEnabled(anyModified && m_context->canEdit());
    m_closeAction->setEnabled(page != nullptr);
    m_cutAction->setEnabled(page != nullptr && page->supportsEdit(EditAction::Cut));
    m_copyAction->setEnabled(page != nullptr && page->supportsEdit(EditAction::Copy));
    m_pasteAction->setEnabled(page != nullptr && page->supportsEdit(EditAction::Paste));
    m_deleteAction->setEnabled(page != nullptr && page->supportsEdit(EditAction::Delete));
    m_selectAllAction->setEnabled(page != nullptr && page->supportsEdit(EditAction::SelectAll));
    m_checkAction->setEnabled(page != nullptr);
    m_checkAllAction->setEnabled(page != nullptr);
    m_repairProjectAction->setEnabled(m_context->canEdit() && !anyModified);
    m_rebuildSeqAction->setEnabled(m_context->canEdit() && !anyModified);
    m_deployFepAction->setEnabled(m_context->canEdit());
    m_reloadAction->setEnabled(m_context->database() != nullptr && !anyModified);
    setWindowModified(anyModified);
}

void StudioWindow::updateStatus() {
    arp::db::Database *db = m_context->database();
    m_dbLabel->setText(db != nullptr
                           ? StudioUi::tr("配置库：%1 %2").arg(db->driver(), db->databaseName())
                           : StudioUi::tr("未连接配置库：显示示例数据，不写库"));
    const arp::ui::Session &session = m_context->session();
    if (!session.isLoggedIn()) {
        m_userLabel->setText(StudioUi::tr("未登录（只读）"));
    } else {
        const QString origin = m_context->sessionOrigin() == SessionOrigin::Taskbar
                                   ? StudioUi::tr("，任务栏登录")
                                   : QString();
        m_userLabel->setText(StudioUi::tr("当前用户：%1（%2%3）%4")
                                 .arg(session.userName(), roleText(session.role()), origin,
                                      m_context->canEdit() ? QString() : StudioUi::tr(" 只读")));
    }
    ConfigPage *page = currentPage();
    m_hintLabel->setText(page == nullptr ? QString() : page->statusHint());
    m_modifiedLabel->setText(page != nullptr && page->isModified() ? StudioUi::tr("已修改")
                                                                    : StudioUi::tr("未修改"));
}

void StudioWindow::rebuildWindowMenu() {
    m_windowMenu->clear();
    const QList<ConfigPage *> all = pages();
    for (int i = 0; i < all.size(); ++i) {
        ConfigPage *page = all.at(i);
        QAction *action = m_windowMenu->addAction(tabText(page));
        action->setCheckable(true);
        action->setChecked(page == currentPage());
        connect(action, &QAction::triggered, this, [this, page]() { m_tabs->setCurrentWidget(page); });
    }
    if (!all.isEmpty()) {
        m_windowMenu->addSeparator();
    }
    QAction *closeAll = m_windowMenu->addAction(StudioUi::tr("关闭全部"));
    QAction *closeOthers = m_windowMenu->addAction(StudioUi::tr("关闭其他"));
    closeAll->setEnabled(!all.isEmpty());
    closeOthers->setEnabled(all.size() > 1);
    connect(closeAll, &QAction::triggered, this, &StudioWindow::closeAllPages);
    connect(closeOthers, &QAction::triggered, this, [this]() {
        ConfigPage *keep = currentPage();
        const QList<ConfigPage *> list = pages();
        for (int i = 0; i < list.size(); ++i) {
            if (list.at(i) != keep && !closePage(list.at(i))) {
                return;
            }
        }
    });
}

}  // namespace studio
}  // namespace arp
