#include "studio_window.h"

#include "access_page.h"
#include "database_page.h"
#include "message_page.h"
#include "node_page.h"
#include "session_dialog.h"
#include "store.h"
#include "studio_style.h"
#include "table_page.h"
#include "textutil.h"

#include <QAction>
#include <QFontMetrics>
#include <QList>
#include <QMessageBox>
#include <QSet>
#include <QHBoxLayout>
#include <QLabel>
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
    QString text = level + zh("（") + key + QLatin1Char('=') + id + zh("）");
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
    setWindowTitle(zh("维护配置"));

    QLabel* title = new QLabel(zh("维护配置"), this);
    QLabel* boundary = new QLabel(zh("运行画面不在本模块"), this);
    boundary->setObjectName(QString::fromLatin1("boundary.client"));
    QWidget* heading = new QWidget(this);
    QVBoxLayout* headingLayout = new QVBoxLayout(heading);
    StudioStyle::polish(headingLayout);
    headingLayout->addWidget(title);
    headingLayout->addWidget(boundary);
    QWidget* sessionRow = new QWidget(heading);
    QHBoxLayout* sessionLayout = new QHBoxLayout(sessionRow);
    StudioStyle::polish(sessionLayout);
    m_session = new QLabel(zh("未登录"), sessionRow);
    m_session->setObjectName(QString::fromLatin1("session.user"));
    QPushButton* loginButton = new QPushButton(zh("登录"), sessionRow);
    loginButton->setObjectName(QString::fromLatin1("session.login"));
    QPushButton* logoutButton = new QPushButton(zh("退出登录"), sessionRow);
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
    header->setText(0, zh("厂站 / 间隔 / 设备 / 装置"));
    m_tree->setHeaderItem(header);
    QWidget* treePane = new QWidget(this);
    QVBoxLayout* treeLayout = new QVBoxLayout(treePane);
    StudioStyle::polish(treeLayout);
    QLabel* treeCaption = new QLabel(zh("厂站 / 间隔 / 设备 / 装置"), treePane);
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

    QToolBar* bar = addToolBar(zh("页面"));
    bar->setObjectName(QString::fromLatin1("nav.bar"));
    bar->setMovable(false);
    QMenu* pageMenu = menuBar()->addMenu(zh("页面"));
    QMenu* fileMenu = menuBar()->addMenu(zh("文件"));
    QAction* loginAction = fileMenu->addAction(zh("登录"));
    connect(loginAction, SIGNAL(triggered()), this, SLOT(onLogin()));
    QAction* logoutAction = fileMenu->addAction(zh("退出登录"));
    connect(logoutAction, SIGNAL(triggered()), this, SLOT(onLogout()));
    QAction* quit = fileMenu->addAction(zh("退出"));
    connect(quit, SIGNAL(triggered()), this, SLOT(close()));

    const char* names[] = {
        "nav.primary", "nav.points", "nav.ports", "nav.nodes",
        "nav.messages", "nav.users", "nav.access", "nav.database"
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
    QLabel* normal = new QLabel(zh("正常"), legend);
    normal->setObjectName(QString::fromLatin1("legend.normal"));
    QLabel* alarm = new QLabel(zh("告警"), legend);
    alarm->setObjectName(QString::fromLatin1("legend.alarm"));
    QLabel* maintenance = new QLabel(zh("检修"), legend);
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
    return QSize(width * 112, height * 40);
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
            *error = zh("没有这个用户");
        }
        return false;
    }
    const QString stored = m_store->cell(QLatin1String("CFGSYSUSER"), matched, QLatin1String("PASSWORD"));
    if (stored.isEmpty()) {
        if (!password.isEmpty()) {
            if (error != nullptr) {
                *error = zh("该用户未设置口令");
            }
            return false;
        }
    } else if (password.trimmed().isEmpty()) {
        /* 记录里只有已设置标记，不能还原原口令。空输入不能通过，输入本身不保存。 */
        if (error != nullptr) {
            *error = zh("请输入口令");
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
        box.setWindowTitle(zh("登录"));
        box.setText(error);
        box.addButton(zh("确定"), QMessageBox::AcceptRole);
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
        m_ports->setWritable(m_grant.pages[PagePorts].writable);
    }
    if (m_nodes != nullptr) {
        m_nodes->setWritable(m_grant.pages[PageNodes].writable);
    }
    if (m_users != nullptr) {
        m_users->setWritable(m_grant.pages[PageUsers].writable);
    }
    if (m_database != nullptr) {
        m_database->setWritable(m_grant.pages[PageDatabase].writable);
    }
    if (m_access != nullptr) {
        m_access->showGrant(m_grant);
    }
    if (m_session != nullptr) {
        if (!m_grant.loggedIn) {
            m_session->setText(zh("未登录"));
        } else if (m_grant.personName.trimmed().isEmpty()) {
            m_session->setText(zh("当前用户 PERSONID=%1").arg(m_grant.personId));
        } else {
            m_session->setText(zh("当前用户 %1").arg(m_grant.personName));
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
    m_primary = new PageSet(zh("一次设备：维护 CFGSITE、CFGBAY、CFGEQUIP，字段名与列名一致。"), m_stack);
    m_primary->setObjectName(QString::fromLatin1("page.primary"));
    m_primary->addTable(m_store, QLatin1String("CFGSITE"), FilterPrimary);
    m_primary->addTable(m_store, QLatin1String("CFGBAY"), FilterPrimary);
    m_primary->addTable(m_store, QLatin1String("CFGEQUIP"), FilterPrimary);

    m_points = new PageSet(zh("四遥点表按当前装置过滤。"), m_stack);
    m_points->setObjectName(QString::fromLatin1("page.points"));
    m_points->addTable(m_store, QLatin1String("RTANALOG"), FilterPoints);
    m_points->addTable(m_store, QLatin1String("RTDIGITAL"), FilterPoints);
    m_points->addTable(m_store, QLatin1String("RTCONTROL"), FilterPoints);
    m_points->addTable(m_store, QLatin1String("RTPOWER"), FilterPoints);
    m_points->addTable(m_store, QLatin1String("ARPSET"), FilterPoints);

    m_ports = new PageSet(
        zh("前置端口维护 CFGCOMMPORT 与 PROTOCOLS。端口类型为串口、网口、CAN。IEC 103、IEC 104、Modbus RTU、Modbus TCP 只作为规约选项。"),
        m_stack);
    m_ports->setObjectName(QString::fromLatin1("page.ports"));
    m_ports->addTable(m_store, QLatin1String("CFGCOMMPORT"), FilterSite);
    m_ports->addTable(m_store, QLatin1String("PROTOCOLS"), FilterNone);

    m_nodes = new NodePage(m_store, m_stack);
    m_messages = new MessagePage(m_store, m_stack);

    m_users = new PageSet(
        zh("用户维护 CFGSYSUSER、CFGSYSUSERGROUP、STDUSERGROUPAUTHORITY。PASSWORD 只显示已设置或未设置。"),
        m_stack);
    m_users->setObjectName(QString::fromLatin1("page.users"));
    m_users->addTable(m_store, QLatin1String("CFGSYSUSER"), FilterNone);
    m_users->addTable(m_store, QLatin1String("CFGSYSUSERGROUP"), FilterNone);
    m_users->addTable(m_store, QLatin1String("STDUSERGROUPAUTHORITY"), FilterNone);

    m_access = new AccessPage(m_stack);
    m_database = new DatabasePage(m_store, m_stack);

    m_stack->addWidget(m_primary);
    m_stack->addWidget(m_points);
    m_stack->addWidget(m_ports);
    m_stack->addWidget(m_nodes);
    m_stack->addWidget(m_messages);
    m_stack->addWidget(m_users);
    m_stack->addWidget(m_access);
    m_stack->addWidget(m_database);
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
        siteItem->setText(0, levelText(zh("厂站"), QLatin1String("SITEID"), siteId, siteName));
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
            bayItem->setText(0, levelText(zh("间隔"), QLatin1String("BAYID"), bayId, bayName));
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
                equipItem->setText(0, levelText(zh("设备"), QLatin1String("EQUIPID"), equipId, equipName));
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
                    unitItem->setText(0, levelText(zh("装置"), QLatin1String("UNITID"), unitId, unitName));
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
                unitItem->setText(0, levelText(zh("装置"), QLatin1String("UNITID"), unitId, unitName));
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
        return zh("当前装置 UNITID=%1").arg(selection.unitId);
    }
    if (selection.hasEquip) {
        if (scope.unitIds.isEmpty()) {
            return zh("当前设备未关联装置");
        }
        return zh("当前设备关联装置 UNITID=%1").arg(scope.unitIds.at(0));
    }
    if (selection.hasBay) {
        return zh("当前间隔下的装置，共 %1 个").arg(scope.unitIds.size());
    }
    if (selection.hasSite) {
        return zh("当前厂站下的装置，共 %1 个").arg(scope.unitIds.size());
    }
    return zh("未选择装置，显示全部点");
}

void StudioWindow::pushSelection() {
    const UnitScope scope = m_store->unitsFor(m_selection);
    m_primary->setContext(m_selection, scope);
    m_points->setHint(pointHint(m_selection, scope));
    m_points->setContext(m_selection, scope);
    m_ports->setContext(m_selection, scope);
    m_nodes->setContext(m_selection, scope);
    m_users->setContext(m_selection, scope);

    QStringList parts;
    if (m_selection.hasSite) {
        parts.append(zh("厂站 %1").arg(m_selection.siteId));
    }
    if (m_selection.hasBay) {
        parts.append(zh("间隔 %1").arg(m_selection.bayId));
    }
    if (m_selection.hasEquip) {
        parts.append(zh("设备 %1").arg(m_selection.equipId));
    }
    if (m_selection.hasUnit) {
        parts.append(zh("装置 %1").arg(m_selection.unitId));
    }
    if (parts.isEmpty()) {
        m_current->setText(zh("当前：未选择"));
    } else {
        m_current->setText(zh("当前：") + parts.join(zh(" / ")));
    }
    m_source->setText(zh("数据来源：") + m_store->dataSourceText());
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
