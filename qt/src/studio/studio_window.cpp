#include "studio_window.h"

#include "access_page.h"
#include "node_page.h"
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
#include <QList>
#include <QMessageBox>
#include <QSet>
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

namespace {

enum ItemRole {
    RoleKind = Qt::UserRole + 1,
    RoleSite = Qt::UserRole + 2,
    RoleBay = Qt::UserRole + 3,
    RoleEquip = Qt::UserRole + 4,
    RoleUnit = Qt::UserRole + 5
};

QString levelText(const QString& level, const QString& key, const QString& id, const QString& name) {
    QString text = level + StudioUi::tr("(") + key + QLatin1Char('=') + id + StudioUi::tr(")");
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

}  // namespace

StudioWindow::StudioWindow(QWidget* parent)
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
    m_store->loadInitial(&error);

    setObjectName(QString::fromLatin1("studio.main"));
    setWindowTitle(StudioUi::tr("Maintenance studio"));

    QLabel* title = new QLabel(StudioUi::tr("Maintenance studio"), this);
    title->setObjectName(QString::fromLatin1("window.title"));
    QLabel* boundary = new QLabel(StudioUi::tr("Runtime displays are outside this module"), this);
    boundary->setObjectName(QString::fromLatin1("boundary.client"));
    QWidget* heading = new QWidget(this);
    QVBoxLayout* headingLayout = new QVBoxLayout(heading);
    StudioStyle::polish(headingLayout);
    headingLayout->addWidget(title);
    headingLayout->addWidget(boundary);
    QWidget* sessionRow = new QWidget(heading);
    QHBoxLayout* sessionLayout = new QHBoxLayout(sessionRow);
    StudioStyle::polish(sessionLayout);
    m_session = new QLabel(StudioUi::tr("Not logged in"), sessionRow);
    m_session->setObjectName(QString::fromLatin1("session.user"));
    QPushButton* loginButton = new QPushButton(StudioUi::tr("Log in"), sessionRow);
    loginButton->setObjectName(QString::fromLatin1("session.login"));
    QPushButton* logoutButton = new QPushButton(StudioUi::tr("Log out"), sessionRow);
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
    QTreeWidgetItem* header = new QTreeWidgetItem;
    header->setText(0, StudioUi::tr("Substation / bay / equipment / unit"));
    m_tree->setHeaderItem(header);
    QWidget* treePane = new QWidget(this);
    QVBoxLayout* treeLayout = new QVBoxLayout(treePane);
    StudioStyle::polish(treeLayout);
    QLabel* treeCaption = new QLabel(StudioUi::tr("Substation / bay / equipment / unit"), treePane);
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
    rightLayout->addWidget(heading);
    rightLayout->addWidget(m_stack, 1);

    m_splitter = new QSplitter(Qt::Horizontal, this);
    m_splitter->setObjectName(QString::fromLatin1("split.main"));
    m_splitter->addWidget(treePane);
    m_splitter->addWidget(right);
    m_splitter->setStretchFactor(0, 1);
    m_splitter->setStretchFactor(1, 3);
    m_splitter->setChildrenCollapsible(false);
    setCentralWidget(m_splitter);

    QToolBar* bar = addToolBar(StudioUi::tr("Pages"));
    bar->setObjectName(QString::fromLatin1("nav.bar"));
    bar->setMovable(false);
    QMenu* pageMenu = menuBar()->addMenu(StudioUi::tr("Pages"));
    pageMenu->setObjectName(QString::fromLatin1("menu.pages"));
    QMenu* fileMenu = menuBar()->addMenu(StudioUi::tr("File"));
    fileMenu->setObjectName(QString::fromLatin1("menu.file"));
    QAction* loginAction = fileMenu->addAction(StudioUi::tr("Log in"));
    loginAction->setObjectName(QString::fromLatin1("action.login"));
    connect(loginAction, SIGNAL(triggered()), this, SLOT(onLogin()));
    QAction* logoutAction = fileMenu->addAction(StudioUi::tr("Log out"));
    logoutAction->setObjectName(QString::fromLatin1("action.logout"));
    connect(logoutAction, SIGNAL(triggered()), this, SLOT(onLogout()));
    QAction* quit = fileMenu->addAction(StudioUi::tr("Quit"));
    quit->setObjectName(QString::fromLatin1("action.quit"));
    connect(quit, SIGNAL(triggered()), this, SLOT(close()));
    QMenu* settingsMenu = menuBar()->addMenu(StudioUi::tr("Settings"));
    settingsMenu->setObjectName(QString::fromLatin1("menu.settings"));
    QMenu* languageMenu = settingsMenu->addMenu(StudioUi::tr("Language"));
    languageMenu->setObjectName(QString::fromLatin1("menu.language"));
    QAction* chinese = languageMenu->addAction(StudioUi::tr("Chinese"));
    chinese->setObjectName(QString::fromLatin1("lang.zh_CN"));
    chinese->setCheckable(true);
    chinese->setData(QLatin1String("zh_CN"));
    connect(chinese, SIGNAL(triggered()), this, SLOT(onLanguage()));
    QAction* english = languageMenu->addAction(StudioUi::tr("English"));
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
        QPushButton* button = new QPushButton(studioPageTitle(i), bar);
        button->setObjectName(QString::fromLatin1(names[i]));
        button->setCheckable(true);
        button->setProperty("pageIndex", i);
        connect(button, SIGNAL(clicked(bool)), this, SLOT(onShowPage()));
        m_toolActions.append(bar->addWidget(button));
        m_nav.append(button);

        QAction* action = pageMenu->addAction(studioPageTitle(i));
        action->setObjectName(QString::fromLatin1("menu.") + QString::fromLatin1(names[i] + 4));
        action->setProperty("pageIndex", i);
        connect(action, SIGNAL(triggered()), this, SLOT(onShowPage()));
        m_navActions.append(action);
    }

    m_source = new QLabel(this);
    m_current = new QLabel(this);
    m_current->setObjectName(QString::fromLatin1("status.selection"));
    statusBar()->addWidget(m_source, 1);
    statusBar()->addWidget(m_current, 1);

    QWidget* legend = new QWidget(this);
    QHBoxLayout* legendLayout = new QHBoxLayout(legend);
    StudioStyle::polish(legendLayout);
    QLabel* normal = new QLabel(StudioUi::tr("Normal"), legend);
    normal->setObjectName(QString::fromLatin1("legend.normal"));
    QLabel* alarm = new QLabel(StudioUi::tr("Alarm"), legend);
    alarm->setObjectName(QString::fromLatin1("legend.alarm"));
    QLabel* maintenance = new QLabel(StudioUi::tr("Maintenance"), legend);
    maintenance->setObjectName(QString::fromLatin1("legend.maintenance"));
    StudioStyle::applyTone(normal, StudioTone::Normal);
    StudioStyle::applyTone(alarm, StudioTone::Alarm);
    StudioStyle::applyTone(maintenance, StudioTone::Maintenance);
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

StudioStore* StudioWindow::store() const {
    return m_store;
}

bool StudioWindow::loginWith(const QString& personName, const QString& password, QString* error) {
    const QString wanted = personName.trimmed();
    int matched = -1;
    const int count = m_store->rowCount(QLatin1String("CFGSYSUSER"));
    for (int row = 0; row < count; ++row) {
        if (m_store->cell(QLatin1String("CFGSYSUSER"), row, QLatin1String("PERSONNAME")).trimmed() == wanted) {
            matched = row;
            break;
        }
    }
    if (matched < 0) {
        if (error != nullptr) {
            *error = StudioUi::tr("No such user");
        }
        return false;
    }
    const QString stored = m_store->cell(QLatin1String("CFGSYSUSER"), matched, QLatin1String("PASSWORD"));
    if (stored.isEmpty()) {
        if (!password.isEmpty()) {
            if (error != nullptr) {
                *error = StudioUi::tr("This user has no password set");
            }
            return false;
        }
    } else if (password.trimmed().isEmpty()) {
        /* 记录里只有已设置标记，不能还原原口令。空输入不能通过，输入本身不保存。 */
        if (error != nullptr) {
            *error = StudioUi::tr("Enter the password");
        }
        return false;
    }
    m_personId = m_store->cell(QLatin1String("CFGSYSUSER"), matched, QLatin1String("PERSONID"));
    m_loggedIn = true;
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
    m_login->show();
    m_login->raise();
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
        box.setWindowTitle(StudioUi::tr("Log in"));
        box.setText(error);
        box.addButton(StudioUi::tr("OK"), QMessageBox::AcceptRole);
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
            m_session->setText(StudioUi::tr("Not logged in"));
        } else if (m_grant.personName.trimmed().isEmpty()) {
            m_session->setText(StudioUi::tr("Current user PERSONID=%1").arg(m_grant.personId));
        } else {
            m_session->setText(StudioUi::tr("Current user %1").arg(m_grant.personName));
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
    m_primary = new PageSet(StudioUi::tr("Primary equipment: maintain CFGSITE, CFGBAY, and CFGEQUIP. Field names match the column names."), m_stack);
    m_primary->setObjectName(QString::fromLatin1("page.primary"));
    m_primary->addTable(m_store, QLatin1String("CFGSITE"), FilterPrimary);
    m_primary->addTable(m_store, QLatin1String("CFGBAY"), FilterPrimary);
    m_primary->addTable(m_store, QLatin1String("CFGEQUIP"), FilterPrimary);

    m_points = new PageSet(StudioUi::tr("Points are filtered by the current unit."), m_stack);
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
        StudioUi::tr("Users maintain CFGSYSUSER, CFGSYSUSERGROUP, and STDUSERGROUPAUTHORITY. PASSWORD shows only set or not set."),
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
        siteItem->setText(0, levelText(StudioUi::tr("Substation"), QLatin1String("SITEID"), siteId, siteName));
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
            bayItem->setText(0, levelText(StudioUi::tr("Bay"), QLatin1String("BAYID"), bayId, bayName));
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
                equipItem->setText(0, levelText(StudioUi::tr("Equipment"), QLatin1String("EQUIPID"), equipId, equipName));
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
                    unitItem->setText(0, levelText(StudioUi::tr("Unit"), QLatin1String("UNITID"), unitId, unitName));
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
                unitItem->setText(0, levelText(StudioUi::tr("Unit"), QLatin1String("UNITID"), unitId, unitName));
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
        return StudioUi::tr("Current unit UNITID=%1").arg(selection.unitId);
    }
    if (selection.hasEquip) {
        if (scope.unitIds.isEmpty()) {
            return StudioUi::tr("The current equipment has no unit");
        }
        return StudioUi::tr("The current equipment uses unit UNITID=%1").arg(scope.unitIds.at(0));
    }
    if (selection.hasBay) {
        return StudioUi::tr("Units in the current bay: %1").arg(scope.unitIds.size());
    }
    if (selection.hasSite) {
        return StudioUi::tr("Units in the current substation: %1").arg(scope.unitIds.size());
    }
    return StudioUi::tr("No unit is selected. All points are shown.");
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
        parts.append(StudioUi::tr("Substation %1").arg(m_selection.siteId));
    }
    if (m_selection.hasBay) {
        parts.append(StudioUi::tr("Bay %1").arg(m_selection.bayId));
    }
    if (m_selection.hasEquip) {
        parts.append(StudioUi::tr("Equipment %1").arg(m_selection.equipId));
    }
    if (m_selection.hasUnit) {
        parts.append(StudioUi::tr("Unit %1").arg(m_selection.unitId));
    }
    if (parts.isEmpty()) {
        m_current->setText(StudioUi::tr("Current: not selected"));
    } else {
        m_current->setText(StudioUi::tr("Current: ") + parts.join(StudioUi::tr(" / ")));
    }
    m_source->setText(StudioUi::tr("Data source: ") + m_store->dataSourceText());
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
    applyMenu();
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
    setWindowTitle(StudioUi::tr("Maintenance studio"));
    QLabel* title = findChild<QLabel*>(QString::fromLatin1("window.title"));
    if (title != nullptr) {
        title->setText(StudioUi::tr("Maintenance studio"));
    }
    QLabel* boundary = findChild<QLabel*>(QString::fromLatin1("boundary.client"));
    if (boundary != nullptr) {
        boundary->setText(StudioUi::tr("Runtime displays are outside this module"));
    }
    QLabel* treeCaption = findChild<QLabel*>(QString::fromLatin1("tree.caption"));
    if (treeCaption != nullptr) {
        treeCaption->setText(StudioUi::tr("Substation / bay / equipment / unit"));
    }
    if (m_tree != nullptr && m_tree->headerItem() != nullptr) {
        m_tree->headerItem()->setText(0, StudioUi::tr("Substation / bay / equipment / unit"));
    }
    QPushButton* loginButton = findChild<QPushButton*>(QString::fromLatin1("session.login"));
    if (loginButton != nullptr) {
        loginButton->setText(StudioUi::tr("Log in"));
    }
    QPushButton* logoutButton = findChild<QPushButton*>(QString::fromLatin1("session.logout"));
    if (logoutButton != nullptr) {
        logoutButton->setText(StudioUi::tr("Log out"));
    }
    QLabel* normal = findChild<QLabel*>(QString::fromLatin1("legend.normal"));
    if (normal != nullptr) {
        normal->setText(StudioUi::tr("Normal"));
    }
    QLabel* alarm = findChild<QLabel*>(QString::fromLatin1("legend.alarm"));
    if (alarm != nullptr) {
        alarm->setText(StudioUi::tr("Alarm"));
    }
    QLabel* maintenance = findChild<QLabel*>(QString::fromLatin1("legend.maintenance"));
    if (maintenance != nullptr) {
        maintenance->setText(StudioUi::tr("Maintenance"));
    }
    QMenu* pages = findChild<QMenu*>(QString::fromLatin1("menu.pages"));
    if (pages != nullptr) {
        pages->setTitle(StudioUi::tr("Pages"));
    }
    QMenu* fileMenu = findChild<QMenu*>(QString::fromLatin1("menu.file"));
    if (fileMenu != nullptr) {
        fileMenu->setTitle(StudioUi::tr("File"));
    }
    QMenu* settings = findChild<QMenu*>(QString::fromLatin1("menu.settings"));
    if (settings != nullptr) {
        settings->setTitle(StudioUi::tr("Settings"));
    }
    QMenu* language = findChild<QMenu*>(QString::fromLatin1("menu.language"));
    if (language != nullptr) {
        language->setTitle(StudioUi::tr("Language"));
    }
    QAction* loginAction = findChild<QAction*>(QString::fromLatin1("action.login"));
    if (loginAction != nullptr) {
        loginAction->setText(StudioUi::tr("Log in"));
    }
    QAction* logoutAction = findChild<QAction*>(QString::fromLatin1("action.logout"));
    if (logoutAction != nullptr) {
        logoutAction->setText(StudioUi::tr("Log out"));
    }
    QAction* quit = findChild<QAction*>(QString::fromLatin1("action.quit"));
    if (quit != nullptr) {
        quit->setText(StudioUi::tr("Quit"));
    }
    QToolBar* bar = findChild<QToolBar*>(QString::fromLatin1("nav.bar"));
    if (bar != nullptr) {
        bar->setWindowTitle(StudioUi::tr("Pages"));
    }
    const QString code = StudioI18n::instance() == nullptr
        ? QString::fromLatin1("zh_CN")
        : StudioI18n::instance()->language();
    QAction* chinese = findChild<QAction*>(QString::fromLatin1("lang.zh_CN"));
    if (chinese != nullptr) {
        chinese->setText(StudioUi::tr("Chinese"));
        chinese->setChecked(code == QLatin1String("zh_CN"));
    }
    QAction* english = findChild<QAction*>(QString::fromLatin1("lang.en_US"));
    if (english != nullptr) {
        english->setText(StudioUi::tr("English"));
        english->setChecked(code == QLatin1String("en_US"));
    }
    for (int i = 0; i < m_nav.size() && i < kStudioPageCount; ++i) {
        m_nav.at(i)->setText(studioPageTitle(i));
        if (i < m_navActions.size()) {
            m_navActions.at(i)->setText(studioPageTitle(i));
        }
    }
    if (m_primary != nullptr) {
        m_primary->setHint(StudioUi::tr("Primary equipment: maintain CFGSITE, CFGBAY, and CFGEQUIP. Field names match the column names."));
    }
    if (m_users != nullptr) {
        m_users->setHint(StudioUi::tr("Users maintain CFGSYSUSER, CFGSYSUSERGROUP, and STDUSERGROUPAUTHORITY. PASSWORD shows only set or not set."));
    }
    pushSelection();
    applyMenu();
}
