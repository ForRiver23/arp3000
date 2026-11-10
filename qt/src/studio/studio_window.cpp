#include "studio_window.h"

#include "access_page.h"
#include "node_page.h"
#include "session_auth.h"
#include "session_dialog.h"
#include "store.h"
#include "studio_i18n.h"
#include "studio_mount.h"
#include "studio_style.h"
#include "table_page.h"
#include "studio_ui.h"

#include <QAction>
#include <QApplication>
#include <QEvent>
#include <QFontMetrics>
#include <QFrame>
#include <QHeaderView>
#include <QList>
#include <QMessageBox>
#include <QScrollArea>
#include <QSet>
#include <QSizePolicy>
#include <QStyle>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QPushButton>
#include <QShowEvent>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QToolBar>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

namespace arp {
namespace studio {

namespace {

enum ItemRole {
    RoleKind = Qt::UserRole + 1,
    RoleSite = Qt::UserRole + 2,
    RoleBay = Qt::UserRole + 3,
    RoleEquip = Qt::UserRole + 4,
    RoleUnit = Qt::UserRole + 5
};

QString levelText(const QString& level, const QString& id, const QString& name) {
    QString text = level + StudioUi::tr("（") + id + StudioUi::tr("）");
    if (!name.trimmed().isEmpty()) {
        text += QLatin1Char(' ');
        text += name.trimmed();
    }
    return text;
}

void finishItem(QTreeWidgetItem* item) {
    if (item != nullptr) {
        item->setToolTip(0, item->text(0));
    }
}

bool flashIsLatched(const StudioStore* store, const char* table) {
    if (store == nullptr) {
        return false;
    }
    const QString name = QString::fromLatin1(table);
    const int count = store->rowCount(name);
    for (int row = 0; row < count; ++row) {
        if (store->cell(name, row, QLatin1String("ABNORMALFLASHFLAG")) == QLatin1String("1")) {
            return true;
        }
    }
    return false;
}

bool hasUnrestoredAlarm(const StudioStore* store) {
    return flashIsLatched(store, "CFGBAY") || flashIsLatched(store, "CFGEQUIP");
}

}  // namespace

StudioWindow::StudioWindow(QWidget* parent)
    : StudioWindow(QString(), parent) {
}

StudioWindow::StudioWindow(const QString& dbConfig, QWidget* parent)
    : QMainWindow(parent),
      m_store(nullptr),
      m_tree(nullptr),
      m_stack(nullptr),
      m_splitter(nullptr),
      m_primary(nullptr),
      m_points(nullptr),
      m_ports(nullptr),
      m_nodes(nullptr),
      m_messages(nullptr),
      m_users(nullptr),
      m_access(nullptr),
      m_database(nullptr),
      m_dbmaint(nullptr),
      m_realtime(nullptr),
      m_source(nullptr),
      m_current(nullptr),
      m_session(nullptr),
      m_login(nullptr),
      m_loggedIn(false),
      m_initialSize(false),
      m_ratioApplied(false) {
    m_store = new StudioStore(this);
    QString error;
    if (!dbConfig.isEmpty() && !m_store->connectDb(dbConfig, &error)) {
        m_dbError = error;
    }
    m_store->loadInitial(&error);

    setObjectName(QString::fromLatin1("studio.main"));
    setWindowTitle(StudioUi::tr("维护配置"));

    QLabel* title = new QLabel(StudioUi::tr("维护配置"), this);
    title->setObjectName(QString::fromLatin1("window.title"));
    QLabel* boundary = new QLabel(StudioUi::tr("运行画面不在本模块"), this);
    boundary->setObjectName(QString::fromLatin1("boundary.client"));
    QWidget* heading = new QWidget(this);
    QVBoxLayout* headingLayout = new QVBoxLayout(heading);
    StudioStyle::polish(headingLayout);
    headingLayout->setContentsMargins(2, 2, 2, 0);
    headingLayout->addWidget(title);
    headingLayout->addWidget(boundary);
    QWidget* sessionRow = new QWidget(heading);
    QHBoxLayout* sessionLayout = new QHBoxLayout(sessionRow);
    StudioStyle::polish(sessionLayout);
    sessionLayout->setContentsMargins(0, 0, 0, 0);
    m_session = new QLabel(StudioUi::tr("未登录"), sessionRow);
    m_session->setObjectName(QString::fromLatin1("session.user"));
    QPushButton* loginButton = new QPushButton(StudioUi::tr("登录"), sessionRow);
    loginButton->setObjectName(QString::fromLatin1("session.login"));
    QPushButton* logoutButton = new QPushButton(StudioUi::tr("退出登录"), sessionRow);
    logoutButton->setObjectName(QString::fromLatin1("session.logout"));
    connect(loginButton, SIGNAL(clicked(bool)), this, SLOT(onLogin()));
    connect(logoutButton, SIGNAL(clicked(bool)), this, SLOT(onLogout()));
    sessionLayout->addWidget(m_session, 1);
    sessionLayout->addWidget(loginButton);
    sessionLayout->addWidget(logoutButton);
    headingLayout->addWidget(sessionRow);

    m_tree = new QTreeWidget(this);
    m_tree->setObjectName(QString::fromLatin1("tree.assets"));
    m_tree->setHeaderHidden(true);
    m_tree->setUniformRowHeights(true);
    m_tree->setTextElideMode(Qt::ElideNone);
    m_tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_tree->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_tree->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_tree->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    if (m_tree->header() != nullptr) {
        m_tree->header()->setStretchLastSection(false);
        m_tree->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    }
    QTreeWidgetItem* header = new QTreeWidgetItem;
    header->setText(0, StudioUi::tr("厂站 / 间隔 / 设备 / 装置"));
    m_tree->setHeaderItem(header);
    QWidget* treePane = new QWidget(this);
    QVBoxLayout* treeLayout = new QVBoxLayout(treePane);
    StudioStyle::polish(treeLayout);
    treePane->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    m_tree->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    QLabel* treeCaption = new QLabel(StudioUi::tr("厂站 / 间隔 / 设备 / 装置"), treePane);
    treeCaption->setObjectName(QString::fromLatin1("tree.caption"));
    treeCaption->setWordWrap(true);
    treeLayout->addWidget(treeCaption);
    treeLayout->addWidget(m_tree, 1);

    m_stack = new QStackedWidget(this);
    m_stack->setObjectName(QString::fromLatin1("pages.stack"));
    buildPages();

    QWidget* right = new QWidget(this);
    QVBoxLayout* rightLayout = new QVBoxLayout(right);
    StudioStyle::polish(rightLayout);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    right->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_stack->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    rightLayout->addWidget(heading);
    rightLayout->addWidget(m_stack, 1);

    const QFontMetrics metrics(font());
    const int row = metrics.height() + StudioStyle::gap() * 2;
    const int treeMin = StudioStyle::textWidth(StudioUi::tr("厂站")) + StudioStyle::gap() * 4;
    const int pageMin = StudioStyle::fieldWidth();
    const int pageMinHeight = metrics.height() * 8;
    treePane->setMinimumWidth(treeMin);
    treePane->setMinimumHeight(pageMinHeight);
    m_tree->setMinimumWidth(treeMin);
    right->setMinimumWidth(pageMin);
    right->setMinimumHeight(pageMinHeight);
    m_stack->setMinimumWidth(pageMin);

    m_splitter = new QSplitter(Qt::Horizontal, this);
    m_splitter->setObjectName(QString::fromLatin1("split.main"));
    m_splitter->addWidget(treePane);
    m_splitter->addWidget(right);
    m_splitter->setStretchFactor(0, 1);
    m_splitter->setStretchFactor(1, 4);
    m_splitter->setChildrenCollapsible(false);
    m_splitter->setHandleWidth(4);
    m_splitter->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_splitter->setMinimumWidth(treeMin + pageMin);
    m_splitter->setMinimumHeight(pageMinHeight);

    QScrollArea* shellScroll = new QScrollArea(this);
    shellScroll->setObjectName(QString::fromLatin1("shell.scroll"));
    shellScroll->setFrameShape(QFrame::NoFrame);
    shellScroll->setWidgetResizable(true);
    shellScroll->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    shellScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    shellScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    shellScroll->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    shellScroll->setWidget(m_splitter);
    setCentralWidget(shellScroll);

    QToolBar* bar = addToolBar(StudioUi::tr("页面"));
    bar->setObjectName(QString::fromLatin1("nav.bar"));
    bar->setMovable(false);
    bar->setFloatable(false);
    bar->setAllowedAreas(Qt::TopToolBarArea);
    menuBar()->setMinimumHeight(qMax(1, menuBar()->sizeHint().height()));

    QWidget* navHost = new QWidget(bar);
    navHost->setObjectName(QString::fromLatin1("nav.host"));
    QHBoxLayout* navLayout = new QHBoxLayout(navHost);
    StudioStyle::polish(navLayout);
    navLayout->setContentsMargins(0, 0, 0, 0);
    navLayout->setSizeConstraint(QLayout::SetMinimumSize);
    QMenu* pageMenu = menuBar()->addMenu(StudioUi::tr("页面"));
    pageMenu->setObjectName(QString::fromLatin1("menu.pages"));
    QMenu* fileMenu = menuBar()->addMenu(StudioUi::tr("文件"));
    fileMenu->setObjectName(QString::fromLatin1("menu.file"));
    QAction* loginAction = fileMenu->addAction(StudioUi::tr("登录"));
    loginAction->setObjectName(QString::fromLatin1("action.login"));
    connect(loginAction, SIGNAL(triggered()), this, SLOT(onLogin()));
    QAction* logoutAction = fileMenu->addAction(StudioUi::tr("退出登录"));
    logoutAction->setObjectName(QString::fromLatin1("action.logout"));
    connect(logoutAction, SIGNAL(triggered()), this, SLOT(onLogout()));
    QAction* quit = fileMenu->addAction(StudioUi::tr("退出"));
    quit->setObjectName(QString::fromLatin1("action.quit"));
    connect(quit, SIGNAL(triggered()), this, SLOT(close()));
    QMenu* settingsMenu = menuBar()->addMenu(StudioUi::tr("设置"));
    settingsMenu->setObjectName(QString::fromLatin1("menu.settings"));
    QMenu* languageMenu = settingsMenu->addMenu(StudioUi::tr("语言"));
    languageMenu->setObjectName(QString::fromLatin1("menu.language"));
    QAction* chinese = languageMenu->addAction(StudioUi::tr("中文"));
    chinese->setObjectName(QString::fromLatin1("lang.zh_CN"));
    chinese->setCheckable(true);
    chinese->setData(QLatin1String("zh_CN"));
    connect(chinese, SIGNAL(triggered()), this, SLOT(onLanguage()));
    QAction* english = languageMenu->addAction(StudioUi::tr("英文"));
    english->setObjectName(QString::fromLatin1("lang.en_US"));
    english->setCheckable(true);
    english->setData(QLatin1String("en_US"));
    connect(english, SIGNAL(triggered()), this, SLOT(onLanguage()));

    const char* names[] = {
        "nav.primary", "nav.points", "nav.ports", "nav.nodes",
        "nav.messages", "nav.users", "nav.access", "nav.database",
        "nav.dbmaint", "nav.realtime"
    };
    for (int i = 0; i < kStudioPageCount; ++i) {
        QPushButton* button = new QPushButton(studioPageTitle(i), navHost);
        button->setObjectName(QString::fromLatin1(names[i]));
        button->setCheckable(true);
        button->setProperty("pageIndex", i);
        button->setMinimumWidth(StudioStyle::textWidth(studioPageTitle(i)) + StudioStyle::gap() * 2);
        button->setMinimumHeight(row);
        button->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
        connect(button, SIGNAL(clicked(bool)), this, SLOT(onShowPage()));
        navLayout->addWidget(button);
        m_nav.append(button);

        QAction* action = pageMenu->addAction(studioPageTitle(i));
        action->setObjectName(QString::fromLatin1("menu.") + QString::fromLatin1(names[i] + 4));
        action->setProperty("pageIndex", i);
        connect(action, SIGNAL(triggered()), this, SLOT(onShowPage()));
        m_navActions.append(action);
    }
    navLayout->addStretch(1);
    const int barExtent = qMax(1, bar->style()->pixelMetric(QStyle::PM_ScrollBarExtent));
    const int barHeight = row + barExtent;
    QScrollArea* navScroll = new QScrollArea(bar);
    navScroll->setObjectName(QString::fromLatin1("nav.scroll"));
    navScroll->setFrameShape(QFrame::NoFrame);
    navScroll->setWidgetResizable(true);
    navScroll->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    navScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    navScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    navScroll->setWidget(navHost);
    navScroll->setMinimumHeight(barHeight);
    navScroll->setMaximumHeight(barHeight);
    navScroll->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    bar->addWidget(navScroll);
    bar->setMinimumHeight(barHeight);
    bar->setMaximumHeight(barHeight);
    bar->setContentsMargins(0, 0, 0, 0);
    if (bar->layout() != nullptr) {
        bar->layout()->setContentsMargins(0, 0, 0, 0);
        bar->layout()->setSpacing(0);
    }

    m_source = new QLabel(this);
    m_current = new QLabel(this);
    m_current->setObjectName(QString::fromLatin1("status.selection"));
    statusBar()->addWidget(m_source, 1);
    statusBar()->addWidget(m_current, 1);

    QWidget* legend = new QWidget(this);
    QHBoxLayout* legendLayout = new QHBoxLayout(legend);
    StudioStyle::polish(legendLayout);
    legendLayout->setContentsMargins(0, 0, 0, 0);
    QLabel* normal = new QLabel(StudioUi::tr("正常"), legend);
    normal->setObjectName(QString::fromLatin1("legend.normal"));
    QLabel* alarm = new QLabel(StudioUi::tr("告警"), legend);
    alarm->setObjectName(QString::fromLatin1("legend.alarm"));
    QLabel* maintenance = new QLabel(StudioUi::tr("检修"), legend);
    maintenance->setObjectName(QString::fromLatin1("legend.maintenance"));
    StudioStyle::applyTone(normal, StudioTone::Normal);
    StudioStyle::applyTone(maintenance, StudioTone::Maintenance);
    refreshAlarmLegend();
    legendLayout->addWidget(normal);
    legendLayout->addWidget(alarm);
    legendLayout->addWidget(maintenance);
    statusBar()->addPermanentWidget(legend);

    connect(m_tree, SIGNAL(currentItemChanged(QTreeWidgetItem*,QTreeWidgetItem*)),
            this, SLOT(onTreeChanged()));
    connect(m_store, SIGNAL(changed()), this, SLOT(onStoreChanged()));
    onStoreChanged();
}

void StudioWindow::showPageFrom(QObject* source) {
    if (source == nullptr || m_stack == nullptr) {
        return;
    }
    const int index = source->property("pageIndex").toInt();
    if (index < 0 || index >= m_stack->count() || index >= kStudioPageCount) {
        return;
    }
    if (!m_grant.pages[index].visible) {
        return;
    }
    m_stack->setCurrentIndex(index);
    for (int i = 0; i < m_nav.size(); ++i) {
        m_nav.at(i)->setChecked(i == index);
    }
}

QSize StudioWindow::sizeHint() const {
    const QFontMetrics metrics(font());
    const int height = metrics.height();
    const int width = metrics.averageCharWidth();
    if (height < 1 || width < 1) {
        return QMainWindow::sizeHint();
    }
    return QSize(width * 160, height * 42);
}

QString StudioWindow::dbConnectError() const {
    return m_dbError;
}

StudioStore* StudioWindow::store() const {
    return m_store;
}

bool StudioWindow::loginWith(const QString& personName, const QString& password, QString* error) {
    const StudioLoginResult result = authenticateUser(m_store, personName, password);
    if (!result.accepted) {
        if (error != nullptr) {
            *error = result.error;
        }
        return false;
    }
    m_personId = result.personId;
    m_loggedIn = true;
    noteLogin(m_store, result);
    applyMenu();
    return true;
}

void StudioWindow::logout() {
    m_loggedIn = false;
    m_personId.clear();
    applyMenu();
}

void StudioWindow::onLogin() {
    if (m_login == nullptr) {
        m_login = new SessionDialog(m_store, this);
        connect(m_login, SIGNAL(loginRequested()), this, SLOT(onLoginRequested()));
    }
    m_login->reload();
    const QSize hint = m_login->sizeHint();
    if (m_login->width() < hint.width() || m_login->height() < hint.height()) {
        m_login->resize(hint);
    }
    m_login->show();
    m_login->raise();
    m_login->activateWindow();
}

void StudioWindow::onLogout() {
    logout();
}

void StudioWindow::onLoginRequested() {
    if (m_login == nullptr) {
        return;
    }
    QString error;
    const QString typed = m_login->password();
    const bool ok = loginWith(m_login->personName(), typed, &error);
    m_login->clearSecret();
    if (!ok) {
        QMessageBox box(this);
        box.setIcon(QMessageBox::Warning);
        box.setWindowTitle(StudioUi::tr("登录"));
        box.setText(error);
        box.addButton(StudioUi::tr("确定"), QMessageBox::AcceptRole);
        box.exec();
        return;
    }
    m_login->hide();
}

void StudioWindow::applyMenu() {
    if (m_loggedIn) {
        m_grant = resolveMenu(m_store, m_personId);
        if (!m_grant.loggedIn) {
            m_loggedIn = false;
            m_personId.clear();
            m_grant = MenuGrant();
        }
    } else {
        m_grant = MenuGrant();
    }
    for (int i = 0; i < m_nav.size(); ++i) {
        const bool show = i < kStudioPageCount && m_grant.pages[i].visible;
        m_nav.at(i)->setVisible(show);
        if (i < m_toolActions.size() && m_toolActions.at(i) != nullptr) {
            m_toolActions.at(i)->setVisible(show);
        }
        if (i < m_navActions.size()) {
            m_navActions.at(i)->setVisible(show);
        }
    }
    if (m_primary != nullptr) {
        m_primary->setWritable(m_grant.pages[PagePrimary].writable);
    }
    if (m_points != nullptr) {
        m_points->setWritable(m_grant.pages[PagePoints].writable);
    }
    if (m_ports != nullptr) {
        m_ports->setEnabled(m_grant.pages[PagePorts].writable);
    }
    if (m_nodes != nullptr) {
        m_nodes->setWritable(m_grant.pages[PageNodes].writable);
    }
    if (m_users != nullptr) {
        m_users->setWritable(m_grant.pages[PageUsers].writable);
    }
    if (m_database != nullptr) {
        m_database->setEnabled(m_grant.pages[PageDatabase].writable);
    }
    if (m_dbmaint != nullptr) {
        m_dbmaint->setEnabled(m_grant.pages[PageDbMaint].writable);
    }
    if (m_access != nullptr) {
        m_access->showGrant(m_grant);
    }
    if (m_session != nullptr) {
        if (!m_grant.loggedIn) {
            m_session->setText(StudioUi::tr("未登录"));
        } else if (m_grant.personName.trimmed().isEmpty()) {
            m_session->setText(StudioUi::tr("当前用户 人员编号=%1").arg(m_grant.personId));
        } else {
            m_session->setText(StudioUi::tr("当前用户 %1").arg(m_grant.personName));
        }
    }
    if (m_stack == nullptr) {
        return;
    }
    const int current = m_stack->currentIndex();
    const bool currentVisible = current >= 0 && current < kStudioPageCount && m_grant.pages[current].visible;
    int next = current;
    if (!currentVisible) {
        next = PageAccess;
        for (int i = 0; i < kStudioPageCount; ++i) {
            if (m_grant.pages[i].visible) {
                next = i;
                break;
            }
        }
        if (next >= 0 && next < m_stack->count()) {
            m_stack->setCurrentIndex(next);
        }
    }
    for (int i = 0; i < m_nav.size(); ++i) {
        const bool on = m_stack->currentIndex() == i && i < kStudioPageCount && m_grant.pages[i].visible;
        m_nav.at(i)->setChecked(on);
    }
}

void StudioWindow::showEvent(QShowEvent* event) {
    QMainWindow::showEvent(event);
    if (!m_initialSize) {
        m_initialSize = true;
        const QSize hint = sizeHint();
        if (hint.width() > 0 && hint.height() > 0) {
            resize(hint);
        }
    }
    applyRatio();
}

void StudioWindow::applyRatio() {
    if (m_ratioApplied || m_splitter == nullptr) {
        return;
    }
    int total = m_splitter->width();
    if (total <= 0) {
        total = width();
    }
    if (total <= 0) {
        total = sizeHint().width();
    }
    if (total <= 0) {
        return;
    }
    int left = total / 4;
    if (left < 1) {
        left = 1;
    }
    QList<int> sizes;
    sizes << left << (total - left);
    m_splitter->setSizes(sizes);
    m_ratioApplied = true;
}

void StudioWindow::buildPages() {
    m_primary = new PageSet(StudioUi::tr("一次设备：维护厂站、间隔、设备。表头用中文，数据仍对应原列。"), m_stack);
    m_primary->setObjectName(QString::fromLatin1("page.primary"));
    m_primary->addTable(m_store, QLatin1String("CFGSITE"), FilterPrimary);
    m_primary->addTable(m_store, QLatin1String("CFGBAY"), FilterPrimary);
    m_primary->addTable(m_store, QLatin1String("CFGEQUIP"), FilterPrimary);

    m_points = new PageSet(StudioUi::tr("四遥点表按当前装置过滤。"), m_stack);
    m_points->setObjectName(QString::fromLatin1("page.points"));
    m_points->addTable(m_store, QLatin1String("RTANALOG"), FilterPoints);
    m_points->addTable(m_store, QLatin1String("RTDIGITAL"), FilterPoints);
    m_points->addTable(m_store, QLatin1String("RTCONTROL"), FilterPoints);
    m_points->addTable(m_store, QLatin1String("RTPOWER"), FilterPoints);
    m_points->addTable(m_store, QLatin1String("ARPSET"), FilterPoints);

    m_ports = createPortMount(m_stack);
    m_nodes = new NodePage(m_store, m_stack);
    m_messages = createMessageMount(m_stack);

    m_users = new PageSet(
        StudioUi::tr("用户维护用户、用户组和标准组权限。口令只显示已设置或未设置。"),
        m_stack);
    m_users->setObjectName(QString::fromLatin1("page.users"));
    m_users->addTable(m_store, QLatin1String("CFGSYSUSER"), FilterNone);
    m_users->addTable(m_store, QLatin1String("CFGSYSUSERGROUP"), FilterNone);
    m_users->addTable(m_store, QLatin1String("STDUSERGROUPAUTHORITY"), FilterNone);

    m_access = new AccessPage(m_stack);
    m_database = createDatabaseMount(m_stack);
    m_dbmaint = createDbMaintMount(m_stack);
    m_realtime = createRealtimeMount(m_stack);

    m_stack->addWidget(m_primary);
    m_stack->addWidget(m_points);
    m_stack->addWidget(m_ports);
    m_stack->addWidget(m_nodes);
    m_stack->addWidget(m_messages);
    m_stack->addWidget(m_users);
    m_stack->addWidget(m_access);
    m_stack->addWidget(m_database);
    m_stack->addWidget(m_dbmaint);
    m_stack->addWidget(m_realtime);
}

void StudioWindow::buildTree() {
    /* 缺口：左侧树不按用户的监视权限位或五防权限位过滤厂站、间隔、设备、装置。 */
    m_tree->clear();
    QSet<QString> placed;
    const int sites = m_store->rowCount(QLatin1String("CFGSITE"));
    for (int siteRow = 0; siteRow < sites; ++siteRow) {
        const QString siteId = m_store->cell(QLatin1String("CFGSITE"), siteRow, QLatin1String("SITEID"));
        const QString siteName = m_store->cell(QLatin1String("CFGSITE"), siteRow, QLatin1String("SITENAME"));
        QTreeWidgetItem* siteItem = new QTreeWidgetItem(m_tree);
        siteItem->setText(0, levelText(StudioUi::tr("厂站"), siteId, siteName));
        siteItem->setData(0, RoleKind, AssetSite);
        siteItem->setData(0, RoleSite, siteId);
        finishItem(siteItem);

        const int bays = m_store->rowCount(QLatin1String("CFGBAY"));
        for (int bayRow = 0; bayRow < bays; ++bayRow) {
            if (m_store->cell(QLatin1String("CFGBAY"), bayRow, QLatin1String("SITEID")) != siteId) {
                continue;
            }
            const QString bayId = m_store->cell(QLatin1String("CFGBAY"), bayRow, QLatin1String("BAYID"));
            const QString bayName = m_store->cell(QLatin1String("CFGBAY"), bayRow, QLatin1String("BAYNAME"));
            QTreeWidgetItem* bayItem = new QTreeWidgetItem(siteItem);
            bayItem->setText(0, levelText(StudioUi::tr("间隔"), bayId, bayName));
            bayItem->setData(0, RoleKind, AssetBay);
            bayItem->setData(0, RoleSite, siteId);
            bayItem->setData(0, RoleBay, bayId);
            finishItem(bayItem);

            const int equips = m_store->rowCount(QLatin1String("CFGEQUIP"));
            for (int equipRow = 0; equipRow < equips; ++equipRow) {
                if (m_store->cell(QLatin1String("CFGEQUIP"), equipRow, QLatin1String("BAYID")) != bayId) {
                    continue;
                }
                const QString equipId = m_store->cell(QLatin1String("CFGEQUIP"), equipRow, QLatin1String("EQUIPID"));
                const QString equipName = m_store->cell(QLatin1String("CFGEQUIP"), equipRow, QLatin1String("EQUIPNAME"));
                QTreeWidgetItem* equipItem = new QTreeWidgetItem(bayItem);
                equipItem->setText(0, levelText(StudioUi::tr("设备"), equipId, equipName));
                equipItem->setData(0, RoleKind, AssetEquip);
                equipItem->setData(0, RoleSite, siteId);
                equipItem->setData(0, RoleBay, bayId);
                equipItem->setData(0, RoleEquip, equipId);
                finishItem(equipItem);

                const QString link = m_store->cell(QLatin1String("CFGEQUIP"), equipRow, QLatin1String("LINKUNITID")).trimmed();
                if (link.isEmpty()) {
                    continue;
                }
                const int units = m_store->rowCount(QLatin1String("RTUNITINFO"));
                for (int unitRow = 0; unitRow < units; ++unitRow) {
                    const QString unitId = m_store->cell(QLatin1String("RTUNITINFO"), unitRow, QLatin1String("UNITID"));
                    if (unitId != link) {
                        continue;
                    }
                    const QString unitName = m_store->cell(QLatin1String("RTUNITINFO"), unitRow, QLatin1String("UNITNAME"));
                    QTreeWidgetItem* unitItem = new QTreeWidgetItem(equipItem);
                    unitItem->setText(0, levelText(StudioUi::tr("装置"), unitId, unitName));
                    unitItem->setData(0, RoleKind, AssetUnit);
                    unitItem->setData(0, RoleSite, siteId);
                    unitItem->setData(0, RoleBay, bayId);
                    unitItem->setData(0, RoleEquip, equipId);
                    unitItem->setData(0, RoleUnit, unitId);
                    finishItem(unitItem);
                    placed.insert(unitId);
                }
            }
            const int units = m_store->rowCount(QLatin1String("RTUNITINFO"));
            for (int unitRow = 0; unitRow < units; ++unitRow) {
                const QString unitId = m_store->cell(QLatin1String("RTUNITINFO"), unitRow, QLatin1String("UNITID"));
                if (placed.contains(unitId)) {
                    continue;
                }
                if (m_store->cell(QLatin1String("RTUNITINFO"), unitRow, QLatin1String("BAYID")) != bayId) {
                    continue;
                }
                const QString unitName = m_store->cell(QLatin1String("RTUNITINFO"), unitRow, QLatin1String("UNITNAME"));
                QTreeWidgetItem* unitItem = new QTreeWidgetItem(bayItem);
                unitItem->setText(0, levelText(StudioUi::tr("装置"), unitId, unitName));
                unitItem->setData(0, RoleKind, AssetUnit);
                unitItem->setData(0, RoleSite, siteId);
                unitItem->setData(0, RoleBay, bayId);
                unitItem->setData(0, RoleUnit, unitId);
                finishItem(unitItem);
                placed.insert(unitId);
            }
        }
    }
    m_tree->expandAll();
}

AssetSelection StudioWindow::selectionFromItem(QTreeWidgetItem* item) const {
    AssetSelection selection;
    if (item == nullptr) {
        return selection;
    }
    const QVariant site = item->data(0, RoleSite);
    const QVariant bay = item->data(0, RoleBay);
    const QVariant equip = item->data(0, RoleEquip);
    const QVariant unit = item->data(0, RoleUnit);
    if (site.isValid() && !site.toString().isEmpty()) {
        selection.hasSite = true;
        selection.siteId = site.toString();
    }
    if (bay.isValid() && !bay.toString().isEmpty()) {
        selection.hasBay = true;
        selection.bayId = bay.toString();
    }
    if (equip.isValid() && !equip.toString().isEmpty()) {
        selection.hasEquip = true;
        selection.equipId = equip.toString();
    }
    if (unit.isValid() && !unit.toString().isEmpty()) {
        selection.hasUnit = true;
        selection.unitId = unit.toString();
    }
    return selection;
}

QTreeWidgetItem* StudioWindow::findSelection(QTreeWidgetItem* item, const AssetSelection& selection) const {
    if (item == nullptr) {
        return nullptr;
    }
    const AssetSelection current = selectionFromItem(item);
    if (current.hasSite == selection.hasSite && current.siteId == selection.siteId
        && current.hasBay == selection.hasBay && current.bayId == selection.bayId
        && current.hasEquip == selection.hasEquip && current.equipId == selection.equipId
        && current.hasUnit == selection.hasUnit && current.unitId == selection.unitId
        && (current.hasSite || current.hasBay || current.hasEquip || current.hasUnit)) {
        return item;
    }
    for (int i = 0; i < item->childCount(); ++i) {
        QTreeWidgetItem* found = findSelection(item->child(i), selection);
        if (found != nullptr) {
            return found;
        }
    }
    return nullptr;
}

QTreeWidgetItem* StudioWindow::findFirstUnit(QTreeWidgetItem* item) const {
    if (item == nullptr) {
        return nullptr;
    }
    if (item->data(0, RoleKind).toInt() == AssetUnit) {
        return item;
    }
    for (int i = 0; i < item->childCount(); ++i) {
        QTreeWidgetItem* found = findFirstUnit(item->child(i));
        if (found != nullptr) {
            return found;
        }
    }
    return nullptr;
}

QString StudioWindow::pointHint(const AssetSelection& selection, const UnitScope& scope) const {
    if (selection.hasUnit) {
        return StudioUi::tr("当前装置 %1").arg(selection.unitId);
    }
    if (selection.hasEquip) {
        if (scope.unitIds.isEmpty()) {
            return StudioUi::tr("当前设备未关联装置");
        }
        return StudioUi::tr("当前设备关联装置 %1").arg(scope.unitIds.at(0));
    }
    if (selection.hasBay) {
        return StudioUi::tr("当前间隔下的装置，共 %1 个").arg(scope.unitIds.size());
    }
    if (selection.hasSite) {
        return StudioUi::tr("当前厂站下的装置，共 %1 个").arg(scope.unitIds.size());
    }
    return StudioUi::tr("未选择装置，显示全部点");
}

void StudioWindow::pushSelection() {
    const UnitScope scope = m_store->unitsFor(m_selection);
    m_primary->setContext(m_selection, scope);
    m_points->setHint(pointHint(m_selection, scope));
    m_points->setContext(m_selection, scope);
    m_nodes->setContext(m_selection, scope);
    m_users->setContext(m_selection, scope);

    QStringList parts;
    if (m_selection.hasSite) {
        parts.append(StudioUi::tr("厂站 %1").arg(m_selection.siteId));
    }
    if (m_selection.hasBay) {
        parts.append(StudioUi::tr("间隔 %1").arg(m_selection.bayId));
    }
    if (m_selection.hasEquip) {
        parts.append(StudioUi::tr("设备 %1").arg(m_selection.equipId));
    }
    if (m_selection.hasUnit) {
        parts.append(StudioUi::tr("装置 %1").arg(m_selection.unitId));
    }
    if (parts.isEmpty()) {
        m_current->setText(StudioUi::tr("当前：未选择"));
    } else {
        m_current->setText(StudioUi::tr("当前：") + parts.join(StudioUi::tr(" / ")));
    }
    m_source->setText(StudioUi::tr("数据来源：") + m_store->dataSourceText());
}

void StudioWindow::onShowPage() {
    showPageFrom(sender());
}

void StudioWindow::onTreeChanged() {
    m_selection = selectionFromItem(m_tree->currentItem());
    pushSelection();
}

void StudioWindow::onStoreChanged() {
    const AssetSelection keep = m_selection;
    m_tree->blockSignals(true);
    buildTree();
    QTreeWidgetItem* matched = nullptr;
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        matched = findSelection(m_tree->topLevelItem(i), keep);
        if (matched != nullptr) {
            break;
        }
    }
    if (matched == nullptr) {
        for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
            matched = findFirstUnit(m_tree->topLevelItem(i));
            if (matched != nullptr) {
                break;
            }
        }
    }
    if (matched != nullptr) {
        m_tree->setCurrentItem(matched);
        m_selection = selectionFromItem(matched);
    } else {
        m_selection = AssetSelection();
    }
    m_tree->blockSignals(false);
    pushSelection();
    refreshAlarmLegend();
    applyMenu();
}

void StudioWindow::refreshAlarmLegend() {
    QLabel* alarm = findChild<QLabel*>(QString::fromLatin1("legend.alarm"));
    if (alarm == nullptr) {
        return;
    }
    if (hasUnrestoredAlarm(m_store)) {
        StudioStyle::applyTone(alarm, StudioTone::Alarm);
    } else {
        StudioStyle::applyTone(alarm, StudioTone::None);
    }
}

void StudioWindow::changeEvent(QEvent* event) {
    QMainWindow::changeEvent(event);
    if (event->type() != QEvent::LanguageChange) {
        return;
    }
    retranslate();
    const QList<QWidget*> widgets = findChildren<QWidget*>();
    for (int i = 0; i < widgets.size(); ++i) {
        QEvent nested(QEvent::LanguageChange);
        QApplication::sendEvent(widgets.at(i), &nested);
    }
}

void StudioWindow::onLanguage() {
    QAction* action = qobject_cast<QAction*>(sender());
    if (action == nullptr || StudioI18n::instance() == nullptr) {
        return;
    }
    StudioI18n::instance()->setLanguage(action->data().toString());
}

void StudioWindow::retranslate() {
    setWindowTitle(StudioUi::tr("维护配置"));
    QLabel* title = findChild<QLabel*>(QString::fromLatin1("window.title"));
    if (title != nullptr) {
        title->setText(StudioUi::tr("维护配置"));
    }
    QLabel* boundary = findChild<QLabel*>(QString::fromLatin1("boundary.client"));
    if (boundary != nullptr) {
        boundary->setText(StudioUi::tr("运行画面不在本模块"));
    }
    QLabel* treeCaption = findChild<QLabel*>(QString::fromLatin1("tree.caption"));
    if (treeCaption != nullptr) {
        treeCaption->setText(StudioUi::tr("厂站 / 间隔 / 设备 / 装置"));
    }
    if (m_tree != nullptr && m_tree->headerItem() != nullptr) {
        m_tree->headerItem()->setText(0, StudioUi::tr("厂站 / 间隔 / 设备 / 装置"));
    }
    QPushButton* loginButton = findChild<QPushButton*>(QString::fromLatin1("session.login"));
    if (loginButton != nullptr) {
        loginButton->setText(StudioUi::tr("登录"));
    }
    QPushButton* logoutButton = findChild<QPushButton*>(QString::fromLatin1("session.logout"));
    if (logoutButton != nullptr) {
        logoutButton->setText(StudioUi::tr("退出登录"));
    }
    QLabel* normal = findChild<QLabel*>(QString::fromLatin1("legend.normal"));
    if (normal != nullptr) {
        normal->setText(StudioUi::tr("正常"));
    }
    QLabel* alarm = findChild<QLabel*>(QString::fromLatin1("legend.alarm"));
    if (alarm != nullptr) {
        alarm->setText(StudioUi::tr("告警"));
    }
    refreshAlarmLegend();
    QLabel* maintenance = findChild<QLabel*>(QString::fromLatin1("legend.maintenance"));
    if (maintenance != nullptr) {
        maintenance->setText(StudioUi::tr("检修"));
    }
    QMenu* pages = findChild<QMenu*>(QString::fromLatin1("menu.pages"));
    if (pages != nullptr) {
        pages->setTitle(StudioUi::tr("页面"));
    }
    QMenu* fileMenu = findChild<QMenu*>(QString::fromLatin1("menu.file"));
    if (fileMenu != nullptr) {
        fileMenu->setTitle(StudioUi::tr("文件"));
    }
    QMenu* settings = findChild<QMenu*>(QString::fromLatin1("menu.settings"));
    if (settings != nullptr) {
        settings->setTitle(StudioUi::tr("设置"));
    }
    QMenu* language = findChild<QMenu*>(QString::fromLatin1("menu.language"));
    if (language != nullptr) {
        language->setTitle(StudioUi::tr("语言"));
    }
    QAction* loginAction = findChild<QAction*>(QString::fromLatin1("action.login"));
    if (loginAction != nullptr) {
        loginAction->setText(StudioUi::tr("登录"));
    }
    QAction* logoutAction = findChild<QAction*>(QString::fromLatin1("action.logout"));
    if (logoutAction != nullptr) {
        logoutAction->setText(StudioUi::tr("退出登录"));
    }
    QAction* quit = findChild<QAction*>(QString::fromLatin1("action.quit"));
    if (quit != nullptr) {
        quit->setText(StudioUi::tr("退出"));
    }
    QToolBar* bar = findChild<QToolBar*>(QString::fromLatin1("nav.bar"));
    if (bar != nullptr) {
        bar->setWindowTitle(StudioUi::tr("页面"));
    }
    const QString code = StudioI18n::instance() == nullptr
        ? QString::fromLatin1("zh_CN")
        : StudioI18n::instance()->language();
    QAction* chinese = findChild<QAction*>(QString::fromLatin1("lang.zh_CN"));
    if (chinese != nullptr) {
        chinese->setText(StudioUi::tr("中文"));
        chinese->setChecked(code == QLatin1String("zh_CN"));
    }
    QAction* english = findChild<QAction*>(QString::fromLatin1("lang.en_US"));
    if (english != nullptr) {
        english->setText(StudioUi::tr("英文"));
        english->setChecked(code == QLatin1String("en_US"));
    }
    for (int i = 0; i < m_nav.size() && i < kStudioPageCount; ++i) {
        m_nav.at(i)->setText(studioPageTitle(i));
        m_nav.at(i)->setMinimumWidth(StudioStyle::textWidth(studioPageTitle(i)) + StudioStyle::gap() * 2);
        if (i < m_navActions.size()) {
            m_navActions.at(i)->setText(studioPageTitle(i));
        }
    }
    if (m_primary != nullptr) {
        m_primary->setHint(StudioUi::tr("一次设备：维护厂站、间隔、设备。表头用中文，数据仍对应原列。"));
    }
    if (m_users != nullptr) {
        m_users->setHint(StudioUi::tr("用户维护用户、用户组和标准组权限。口令只显示已设置或未设置。"));
    }
    pushSelection();
    applyMenu();
}

}  // namespace studio
}  // namespace arp

