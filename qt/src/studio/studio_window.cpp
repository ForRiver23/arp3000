#include "studio_window.h"

#include "access_page.h"
#include "node_page.h"
#include "session_auth.h"
#include "session_dialog.h"
#include "store.h"
#include "studio_i18n.h"
#include "studio_mount.h"
#include "studio_style.h"
#include "studio_ui.h"
#include "table_page.h"

#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"
#include "arp/ui/widgets.h"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDockWidget>
#include <QEvent>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMenu>
#include <QMenuBar>
#include <QPainter>
#include <QPolygonF>
#include <QProxyStyle>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QSettings>
#include <QShowEvent>
#include <QSizePolicy>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyleFactory>
#include <QStyleOptionToolBox>
#include <QTabBar>
#include <QTabWidget>
#include <QTableView>
#include <QToolBar>
#include <QToolBox>
#include <QToolButton>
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

const int kPageRole = Qt::UserRole;

// 各分区里的页，-1 结束。图形组态和程序化操作组态还没有页面可挂，只显示说明。
const int kSectionPages[kStudioSectionCount][6] = {
    {PagePrimary, PagePoints, -1, -1, -1, -1},
    {-1, -1, -1, -1, -1, -1},
    {PagePorts, PageNodes, PageMessages, -1, -1, -1},
    {-1, -1, -1, -1, -1, -1},
    {PageUsers, PageAccess, PageDatabase, PageDbMaint, PageRealtime, -1}
};

const char kStateKey[] = "ui/studioWindowState";
const char kGeometryKey[] = "ui/studioWindowGeometry";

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

void setInk(QWidget* widget, const QColor& color) {
    QPalette palette = widget->palette();
    palette.setColor(QPalette::WindowText, color);
    widget->setPalette(palette);
}

/* 配置导航的分区标题：不用 Fusion 的斜角页签，画成整条面板色标题栏；展开的分区左边一条强调色，
 * 文字前一个三角表示展开或收起。只套在 QToolBox 的标题按钮上，不改全程序的风格。 */
class SectionTabStyle : public QProxyStyle {
public:
    // 显式以 Fusion 为底：不给底时 QProxyStyle 取的是桌面默认风格，Windows 上会变成 windowsvista。
    SectionTabStyle()
        : QProxyStyle(QStyleFactory::create(QStringLiteral("Fusion"))) {
    }

    void drawControl(ControlElement element, const QStyleOption* option, QPainter* painter,
                     const QWidget* widget) const override {
        if (element == CE_ToolBoxTabShape) {
            QColor fill = arp::ui::Palette::panel();
            if (option->state & State_MouseOver) {
                fill = fill.lighter(118);
            }
            painter->fillRect(option->rect, fill);
            painter->setPen(arp::ui::Palette::border());
            painter->drawLine(option->rect.bottomLeft(), option->rect.bottomRight());
            if (option->state & State_Selected) {
                painter->fillRect(QRect(option->rect.left(), option->rect.top(), 3, option->rect.height()),
                                  arp::ui::Palette::accentBright());
            }
            return;
        }
        if (element == CE_ToolBoxTabLabel) {
            const QStyleOptionToolBox* box = qstyleoption_cast<const QStyleOptionToolBox*>(option);
            if (box == nullptr) {
                QProxyStyle::drawControl(element, option, painter, widget);
                return;
            }
            const bool open = (option->state & State_Selected) != 0;
            const int gap = arp::ui::Metrics::gap();
            const QRect area = option->rect.adjusted(gap * 3, 0, -gap * 2, 0);
            const qreal size = option->fontMetrics.height() * 0.32;
            const QPointF center(area.left() + size, area.center().y() + 0.5);
            QPolygonF arrow;
            if (open) {
                arrow << QPointF(center.x() - size, center.y() - size / 2.0)
                      << QPointF(center.x() + size, center.y() - size / 2.0)
                      << QPointF(center.x(), center.y() + size / 2.0 + 1.0);
            } else {
                arrow << QPointF(center.x() - size / 2.0, center.y() - size)
                      << QPointF(center.x() - size / 2.0, center.y() + size)
                      << QPointF(center.x() + size / 2.0 + 1.0, center.y());
            }
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing, true);
            painter->setPen(Qt::NoPen);
            painter->setBrush(open ? arp::ui::Palette::accentBright() : arp::ui::Palette::muted());
            painter->drawPolygon(arrow);
            QFont bold = painter->font();
            bold.setBold(true);
            painter->setFont(bold);
            painter->setPen(open ? QColor(255, 255, 255) : arp::ui::Palette::text());
            painter->drawText(area.adjusted(qRound(size * 2.0) + gap * 2, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter,
                              box->text);
            painter->restore();
            return;
        }
        QProxyStyle::drawControl(element, option, painter, widget);
    }
};

/* 停靠窗的标题栏：面板色底、粗体标题、右侧关闭按钮。 */
class DockTitle : public QWidget {
public:
    DockTitle(QDockWidget* dock, QWidget* parent)
        : QWidget(parent),
          m_caption(new QLabel(this)) {
        setAutoFillBackground(true);
        QPalette palette = this->palette();
        palette.setColor(QPalette::Window, arp::ui::Palette::panel());
        setPalette(palette);
        m_caption->setObjectName(dock->objectName() + QStringLiteral(".title"));
        m_caption->setFont(arp::ui::Metrics::font(arp::ui::Metrics::bodyPointSize(), true));
        QToolButton* close = new QToolButton(this);
        close->setObjectName(dock->objectName() + QStringLiteral(".close"));
        close->setAutoRaise(true);
        close->setIcon(style()->standardIcon(QStyle::SP_TitleBarCloseButton));
        QObject::connect(close, SIGNAL(clicked()), dock, SLOT(close()));
        QHBoxLayout* layout = new QHBoxLayout(this);
        const int gap = arp::ui::Metrics::gap();
        layout->setContentsMargins(gap * 2, gap, gap, gap);
        layout->setSpacing(gap);
        layout->addWidget(m_caption, 1);
        layout->addWidget(close);
    }

    void setCaption(const QString& text) {
        m_caption->setText(text);
    }

private:
    QLabel* m_caption;
};

QFrame* statusDivider(QWidget* parent) {
    QFrame* line = new QFrame(parent);
    line->setFrameShape(QFrame::VLine);
    line->setFrameShadow(QFrame::Sunken);
    return line;
}

QWidget* legendItem(arp::ui::StatusLamp** lamp, QLabel** label, const char* name, QWidget* parent) {
    QWidget* item = new QWidget(parent);
    QHBoxLayout* layout = new QHBoxLayout(item);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(arp::ui::Metrics::gap());
    *lamp = new arp::ui::StatusLamp(item);
    (*lamp)->setObjectName(QString::fromLatin1(name) + QStringLiteral(".lamp"));
    *label = new QLabel(item);
    (*label)->setObjectName(QString::fromLatin1(name));
    layout->addWidget(*lamp);
    layout->addWidget(*label);
    return item;
}

}  // namespace

StudioWindow::StudioWindow(QWidget* parent)
    : StudioWindow(QString(), parent) {
}

StudioWindow::StudioWindow(const QString& dbConfig, QWidget* parent)
    : QMainWindow(parent),
      m_store(nullptr),
      m_output(nullptr),
      m_loginAction(nullptr),
      m_logoutAction(nullptr),
      m_addAction(nullptr),
      m_editAction(nullptr),
      m_removeAction(nullptr),
      m_closeAction(nullptr),
      m_closeOthersAction(nullptr),
      m_closeAllAction(nullptr),
      m_quitAction(nullptr),
      m_clearOutputAction(nullptr),
      m_aboutAction(nullptr),
      m_chineseAction(nullptr),
      m_englishAction(nullptr),
      m_fileMenu(nullptr),
      m_editMenu(nullptr),
      m_viewMenu(nullptr),
      m_languageMenu(nullptr),
      m_windowMenu(nullptr),
      m_helpMenu(nullptr),
      m_toolBar(nullptr),
      m_navigatorDock(nullptr),
      m_navigator(nullptr),
      m_treeCaption(nullptr),
      m_tree(nullptr),
      m_central(nullptr),
      m_welcome(nullptr),
      m_welcomeTitle(nullptr),
      m_welcomeText(nullptr),
      m_welcomeSource(nullptr),
      m_welcomeLogin(nullptr),
      m_documents(nullptr),
      m_pool(nullptr),
      m_outputDock(nullptr),
      m_outputView(nullptr),
      m_source(nullptr),
      m_userStatus(nullptr),
      m_pageStatus(nullptr),
      m_current(nullptr),
      m_legendNormal(nullptr),
      m_legendAlarm(nullptr),
      m_legendMaintenance(nullptr),
      m_alarmLamp(nullptr),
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
      m_login(nullptr),
      m_loggedIn(false),
      m_initialSize(false),
      m_docksSized(false) {
    for (int i = 0; i < kStudioSectionCount; ++i) {
        m_sectionLists[i] = nullptr;
        m_sectionEmpty[i] = nullptr;
        m_sectionNotice[i] = nullptr;
    }
    for (int i = 0; i < kStudioPageCount; ++i) {
        m_navItems[i] = nullptr;
        m_pages[i] = nullptr;
    }
    m_store = new StudioStore(this);
    QString error;
    if (!dbConfig.isEmpty() && !m_store->connectDb(dbConfig, &error)) {
        m_dbError = error;
    }
    m_store->loadInitial(&error);
    m_output = new OutputModel(this);

    setObjectName(QString::fromLatin1("studio.main"));
    setDockNestingEnabled(true);

    buildActions();
    buildMenus();
    buildToolBar();
    buildCentral();
    buildNavigator();
    buildOutput();
    buildStatusBar();
    retranslate();

    connect(m_tree, SIGNAL(currentItemChanged(QTreeWidgetItem*,QTreeWidgetItem*)), this, SLOT(onTreeChanged()));
    connect(m_tree, SIGNAL(itemActivated(QTreeWidgetItem*,int)), this, SLOT(onTreeActivated(QTreeWidgetItem*)));
    connect(m_store, SIGNAL(changed()), this, SLOT(onStoreChanged()));
    onStoreChanged();

    report(OutputLevel::Info, StudioUi::tr("组态工具"), StudioUi::tr("数据来源：%1").arg(m_store->dataSourceText()));
    if (!m_dbError.isEmpty()) {
        report(OutputLevel::Error, StudioUi::tr("数据库"), StudioUi::tr("无法连接数据库：%1").arg(m_dbError));
    }
}

void StudioWindow::buildActions() {
    m_loginAction = new QAction(this);
    m_loginAction->setObjectName(QString::fromLatin1("action.login"));
    connect(m_loginAction, SIGNAL(triggered()), this, SLOT(onLogin()));
    m_logoutAction = new QAction(this);
    m_logoutAction->setObjectName(QString::fromLatin1("action.logout"));
    connect(m_logoutAction, SIGNAL(triggered()), this, SLOT(onLogout()));

    m_addAction = new QAction(this);
    m_addAction->setObjectName(QString::fromLatin1("action.add"));
    m_addAction->setShortcut(QKeySequence(Qt::Key_Insert));
    connect(m_addAction, SIGNAL(triggered()), this, SLOT(onAdd()));
    m_editAction = new QAction(this);
    m_editAction->setObjectName(QString::fromLatin1("action.edit"));
    m_editAction->setShortcut(QKeySequence(Qt::Key_F2));
    connect(m_editAction, SIGNAL(triggered()), this, SLOT(onEdit()));
    m_removeAction = new QAction(this);
    m_removeAction->setObjectName(QString::fromLatin1("action.remove"));
    m_removeAction->setShortcut(QKeySequence(QKeySequence::Delete));
    connect(m_removeAction, SIGNAL(triggered()), this, SLOT(onRemove()));

    m_closeAction = new QAction(this);
    m_closeAction->setObjectName(QString::fromLatin1("action.close"));
    m_closeAction->setShortcut(QKeySequence(QKeySequence::Close));
    connect(m_closeAction, SIGNAL(triggered()), this, SLOT(onCloseCurrent()));
    m_closeOthersAction = new QAction(this);
    m_closeOthersAction->setObjectName(QString::fromLatin1("action.closeOthers"));
    connect(m_closeOthersAction, SIGNAL(triggered()), this, SLOT(onCloseOthers()));
    m_closeAllAction = new QAction(this);
    m_closeAllAction->setObjectName(QString::fromLatin1("action.closeAll"));
    connect(m_closeAllAction, SIGNAL(triggered()), this, SLOT(onCloseAll()));
    m_quitAction = new QAction(this);
    m_quitAction->setObjectName(QString::fromLatin1("action.quit"));
    m_quitAction->setShortcut(QKeySequence(QKeySequence::Quit));
    connect(m_quitAction, SIGNAL(triggered()), this, SLOT(close()));

    m_clearOutputAction = new QAction(this);
    m_clearOutputAction->setObjectName(QString::fromLatin1("action.clearOutput"));
    connect(m_clearOutputAction, SIGNAL(triggered()), this, SLOT(onClearOutput()));
    m_aboutAction = new QAction(this);
    m_aboutAction->setObjectName(QString::fromLatin1("action.about"));
    connect(m_aboutAction, SIGNAL(triggered()), this, SLOT(onAbout()));

    m_chineseAction = new QAction(this);
    m_chineseAction->setObjectName(QString::fromLatin1("lang.zh_CN"));
    m_chineseAction->setCheckable(true);
    m_chineseAction->setData(QLatin1String("zh_CN"));
    connect(m_chineseAction, SIGNAL(triggered()), this, SLOT(onLanguage()));
    m_englishAction = new QAction(this);
    m_englishAction->setObjectName(QString::fromLatin1("lang.en_US"));
    m_englishAction->setCheckable(true);
    m_englishAction->setData(QLatin1String("en_US"));
    connect(m_englishAction, SIGNAL(triggered()), this, SLOT(onLanguage()));
}

void StudioWindow::buildMenus() {
    m_fileMenu = menuBar()->addMenu(QString());
    m_fileMenu->setObjectName(QString::fromLatin1("menu.file"));
    m_fileMenu->addAction(m_loginAction);
    m_fileMenu->addAction(m_logoutAction);
    m_fileMenu->addSeparator();
    m_fileMenu->addAction(m_closeAction);
    m_fileMenu->addAction(m_closeAllAction);
    m_fileMenu->addSeparator();
    m_fileMenu->addAction(m_quitAction);

    m_editMenu = menuBar()->addMenu(QString());
    m_editMenu->setObjectName(QString::fromLatin1("menu.edit"));
    m_editMenu->addAction(m_addAction);
    m_editMenu->addAction(m_editAction);
    m_editMenu->addAction(m_removeAction);

    // 视图菜单里的两个停靠窗开关在 buildNavigator / buildOutput 里加。
    m_viewMenu = menuBar()->addMenu(QString());
    m_viewMenu->setObjectName(QString::fromLatin1("menu.view"));
    m_languageMenu = new QMenu(this);
    m_languageMenu->setObjectName(QString::fromLatin1("menu.language"));
    m_languageMenu->addAction(m_chineseAction);
    m_languageMenu->addAction(m_englishAction);

    m_windowMenu = menuBar()->addMenu(QString());
    m_windowMenu->setObjectName(QString::fromLatin1("menu.window"));
    m_windowMenu->addAction(m_closeAction);
    m_windowMenu->addAction(m_closeOthersAction);
    m_windowMenu->addAction(m_closeAllAction);
    m_windowMenu->addSeparator();
    connect(m_windowMenu, SIGNAL(aboutToShow()), this, SLOT(onWindowMenu()));

    m_helpMenu = menuBar()->addMenu(QString());
    m_helpMenu->setObjectName(QString::fromLatin1("menu.help"));
    m_helpMenu->addAction(m_aboutAction);
}

void StudioWindow::buildToolBar() {
    m_toolBar = addToolBar(QString());
    m_toolBar->setObjectName(QString::fromLatin1("toolbar.common"));
    m_toolBar->setMovable(false);
    m_toolBar->setFloatable(false);
    m_toolBar->setToolButtonStyle(Qt::ToolButtonTextOnly);
    m_toolBar->addAction(m_loginAction);
    m_toolBar->addAction(m_logoutAction);
    m_toolBar->addSeparator();
    m_toolBar->addAction(m_addAction);
    m_toolBar->addAction(m_editAction);
    m_toolBar->addAction(m_removeAction);
    m_toolBar->addSeparator();
    m_toolBar->addAction(m_closeAction);
}

QWidget* StudioWindow::buildSection(int section) {
    QWidget* body = new QWidget(m_navigator);
    body->setObjectName(QString::fromLatin1("nav.section.%1").arg(section));
    QVBoxLayout* layout = new QVBoxLayout(body);
    const int gap = arp::ui::Metrics::gap();
    layout->setContentsMargins(gap, gap, gap, gap);
    layout->setSpacing(gap * 2);

    QListWidget* list = new QListWidget(body);
    list->setObjectName(QString::fromLatin1("nav.list.%1").arg(section));
    list->setFrameShape(QFrame::NoFrame);
    list->setUniformItemSizes(true);
    list->setSelectionMode(QAbstractItemView::SingleSelection);
    list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    QPalette listPalette = list->palette();
    listPalette.setColor(QPalette::Base, arp::ui::Palette::window());
    list->setPalette(listPalette);
    const int rowHeight = arp::ui::Metrics::rowHeight(list->fontMetrics()) + gap;
    int rows = 0;
    for (int i = 0; i < 6 && kSectionPages[section][i] >= 0; ++i) {
        const int page = kSectionPages[section][i];
        QListWidgetItem* item = new QListWidgetItem(list);
        item->setData(kPageRole, page);
        item->setSizeHint(QSize(0, rowHeight));
        m_navItems[page] = item;
        ++rows;
    }
    list->setFixedHeight(rowHeight * rows + list->frameWidth() * 2);
    list->setVisible(rows > 0);
    connect(list, SIGNAL(itemClicked(QListWidgetItem*)), this, SLOT(onNavigatorItem(QListWidgetItem*)));
    connect(list, SIGNAL(itemActivated(QListWidgetItem*)), this, SLOT(onNavigatorItem(QListWidgetItem*)));
    m_sectionLists[section] = list;
    layout->addWidget(list);

    // 这一组没有可用的页（未登录、没有权限或还没有页面）时，写一句说明。
    QLabel* empty = new arp::ui::WrapLabel(QString(), body);
    empty->setObjectName(QString::fromLatin1("nav.empty.%1").arg(section));
    setInk(empty, arp::ui::Palette::muted());
    m_sectionEmpty[section] = empty;
    layout->addWidget(empty);
    QLabel* notice = new arp::ui::WrapLabel(QString(), body);
    notice->setObjectName(QString::fromLatin1("nav.notice.%1").arg(section));
    setInk(notice, arp::ui::Palette::muted());
    m_sectionNotice[section] = notice;
    layout->addWidget(notice);

    if (section == SectionDatabase) {
        m_treeCaption = new QLabel(body);
        m_treeCaption->setObjectName(QString::fromLatin1("tree.caption"));
        m_treeCaption->setFont(arp::ui::Metrics::font(arp::ui::Metrics::bodyPointSize(), true));
        layout->addWidget(m_treeCaption);
        m_tree = new QTreeWidget(body);
        m_tree->setObjectName(QString::fromLatin1("tree.assets"));
        m_tree->setHeaderHidden(true);
        m_tree->setUniformRowHeights(true);
        m_tree->setTextElideMode(Qt::ElideNone);
        m_tree->setFrameShape(QFrame::NoFrame);
        m_tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        m_tree->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        m_tree->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
        m_tree->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        m_tree->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        if (m_tree->header() != nullptr) {
            m_tree->header()->setStretchLastSection(false);
            m_tree->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
        }
        QPalette treePalette = m_tree->palette();
        treePalette.setColor(QPalette::Base, arp::ui::Palette::window());
        m_tree->setPalette(treePalette);
        layout->addWidget(m_tree, 1);
    } else {
        layout->addStretch(1);
    }
    return body;
}

void StudioWindow::buildNavigator() {
    m_navigatorDock = new QDockWidget(this);
    m_navigatorDock->setObjectName(QString::fromLatin1("dock.navigator"));
    m_navigatorDock->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable);
    m_navigatorDock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    m_navigator = new QToolBox(m_navigatorDock);
    m_navigator->setObjectName(QString::fromLatin1("navigator"));
    for (int section = 0; section < kStudioSectionCount; ++section) {
        m_navigator->addItem(buildSection(section), QString());
    }
    SectionTabStyle* tabStyle = new SectionTabStyle;
    tabStyle->setParent(this);
    const QList<QAbstractButton*> heads =
        m_navigator->findChildren<QAbstractButton*>(QStringLiteral("qt_toolbox_toolboxbutton"));
    for (int i = 0; i < heads.size(); ++i) {
        heads.at(i)->setStyle(tabStyle);
        heads.at(i)->setAttribute(Qt::WA_Hover, true);
    }
    // 五个分区标题加展开的一页有固定的最小高度；放进可纵向滚动的区里，矮屏幕上停靠窗还能缩。
    const QFontMetrics metrics(font());
    QScrollArea* navigatorScroll = new QScrollArea(m_navigatorDock);
    navigatorScroll->setObjectName(QString::fromLatin1("navigator.scroll"));
    navigatorScroll->setFrameShape(QFrame::NoFrame);
    navigatorScroll->setWidgetResizable(true);
    navigatorScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    navigatorScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    navigatorScroll->setMinimumWidth(metrics.averageCharWidth() * 26);
    navigatorScroll->setWidget(m_navigator);
    m_navigatorDock->setTitleBarWidget(new DockTitle(m_navigatorDock, m_navigatorDock));
    m_navigatorDock->setWidget(navigatorScroll);
    addDockWidget(Qt::LeftDockWidgetArea, m_navigatorDock);
    m_viewMenu->addAction(m_navigatorDock->toggleViewAction());
    m_navigatorDock->toggleViewAction()->setObjectName(QString::fromLatin1("action.viewNavigator"));
}

void StudioWindow::buildCentral() {
    m_central = new QStackedWidget(this);
    m_central->setObjectName(QString::fromLatin1("central.stack"));

    // 没有打开任何页时的欢迎页：写明怎么开始；未登录时直接给「登录」。
    m_welcome = new QWidget(m_central);
    m_welcome->setObjectName(QString::fromLatin1("page.welcome"));
    m_welcomeTitle = new QLabel(m_welcome);
    m_welcomeTitle->setObjectName(QString::fromLatin1("welcome.title"));
    m_welcomeTitle->setFont(arp::ui::Metrics::font(arp::ui::Metrics::titlePointSize() + 5, true));
    m_welcomeTitle->setAlignment(Qt::AlignCenter);
    m_welcomeText = new arp::ui::WrapLabel(QString(), m_welcome);
    m_welcomeText->setObjectName(QString::fromLatin1("welcome.text"));
    m_welcomeText->setAlignment(Qt::AlignCenter);
    setInk(m_welcomeText, arp::ui::Palette::muted());
    m_welcomeLogin = new arp::ui::CommandButton(QString(), arp::ui::CommandRole::Primary, m_welcome);
    m_welcomeLogin->setObjectName(QString::fromLatin1("welcome.login"));
    connect(m_welcomeLogin, SIGNAL(clicked(bool)), this, SLOT(onLogin()));
    m_welcomeSource = new QLabel(m_welcome);
    m_welcomeSource->setObjectName(QString::fromLatin1("welcome.source"));
    m_welcomeSource->setAlignment(Qt::AlignCenter);
    m_welcomeSource->setFont(arp::ui::Metrics::font(arp::ui::Metrics::smallPointSize()));
    setInk(m_welcomeSource, arp::ui::Palette::muted());
    QVBoxLayout* welcomeLayout = new QVBoxLayout(m_welcome);
    const int gap = arp::ui::Metrics::gap();
    welcomeLayout->setContentsMargins(gap * 8, gap * 8, gap * 8, gap * 8);
    welcomeLayout->setSpacing(gap * 3);
    welcomeLayout->addStretch(2);
    welcomeLayout->addWidget(m_welcomeTitle);
    welcomeLayout->addWidget(m_welcomeText);
    QHBoxLayout* loginRow = new QHBoxLayout;
    loginRow->addStretch(1);
    loginRow->addWidget(m_welcomeLogin);
    loginRow->addStretch(1);
    welcomeLayout->addLayout(loginRow);
    welcomeLayout->addWidget(m_welcomeSource);
    welcomeLayout->addStretch(3);

    m_documents = new QTabWidget(m_central);
    m_documents->setObjectName(QString::fromLatin1("documents"));
    m_documents->setDocumentMode(true);
    m_documents->setTabsClosable(true);
    m_documents->setMovable(true);
    m_documents->setUsesScrollButtons(true);
    m_documents->setElideMode(Qt::ElideNone);
    connect(m_documents, SIGNAL(tabCloseRequested(int)), this, SLOT(onCloseTab(int)));
    connect(m_documents, SIGNAL(currentChanged(int)), this, SLOT(onDocumentChanged()));

    // 没打开的页挂在这个不显示的容器下，关页时也放回这里。
    m_pool = new QWidget(this);
    m_pool->setObjectName(QString::fromLatin1("page.pool"));
    m_pool->hide();
    buildPages();

    m_central->addWidget(m_welcome);
    m_central->addWidget(m_documents);
    m_central->setCurrentWidget(m_welcome);
    // 文档区的最窄、最矮按字体给定，不随最大的一页（如前置端口）撑大整窗；矮屏幕上页内自己收紧。
    const QFontMetrics metrics(font());
    m_central->setMinimumSize(metrics.averageCharWidth() * 30, arp::ui::Metrics::rowHeight(metrics) * 4);
    setCentralWidget(m_central);
}

void StudioWindow::buildOutput() {
    m_outputDock = new QDockWidget(this);
    m_outputDock->setObjectName(QString::fromLatin1("dock.output"));
    m_outputDock->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable);
    m_outputDock->setAllowedAreas(Qt::BottomDockWidgetArea | Qt::TopDockWidgetArea);
    m_outputView = new QTableView(m_outputDock);
    m_outputView->setObjectName(QString::fromLatin1("output.view"));
    m_outputView->setModel(m_output);
    StudioStyle::prepareView(m_outputView);
    m_outputView->setShowGrid(false);
    m_outputView->horizontalHeader()->setStretchLastSection(true);
    const QFontMetrics metrics(m_outputView->font());
    const int pad = arp::ui::Metrics::gap() * 4;
    m_outputView->setColumnWidth(OutputModel::ColumnSerial, metrics.averageCharWidth() * 6 + pad);
    m_outputView->setColumnWidth(OutputModel::ColumnTime, StudioStyle::textWidth(QStringLiteral("00:00:00")) + pad);
    m_outputView->setColumnWidth(OutputModel::ColumnLevel, StudioStyle::textWidth(StudioUi::tr("警告")) + pad * 2);
    m_outputView->setColumnWidth(OutputModel::ColumnModule, metrics.averageCharWidth() * 14 + pad);
    m_outputView->setMinimumHeight(arp::ui::Metrics::rowHeight(metrics) * 3);
    connect(m_outputView, SIGNAL(doubleClicked(QModelIndex)), this, SLOT(onOutputActivated(QModelIndex)));
    connect(m_output, &QAbstractItemModel::rowsInserted, m_outputView, &QTableView::scrollToBottom);
    m_outputDock->setTitleBarWidget(new DockTitle(m_outputDock, m_outputDock));
    m_outputDock->setWidget(m_outputView);
    addDockWidget(Qt::BottomDockWidgetArea, m_outputDock);
    m_viewMenu->addAction(m_outputDock->toggleViewAction());
    m_outputDock->toggleViewAction()->setObjectName(QString::fromLatin1("action.viewOutput"));
    m_viewMenu->addAction(m_clearOutputAction);
    m_viewMenu->addSeparator();
    m_viewMenu->addMenu(m_languageMenu);
}

void StudioWindow::buildStatusBar() {
    m_source = new QLabel(this);
    m_source->setObjectName(QString::fromLatin1("status.source"));
    m_userStatus = new QLabel(this);
    m_userStatus->setObjectName(QString::fromLatin1("status.user"));
    m_pageStatus = new QLabel(this);
    m_pageStatus->setObjectName(QString::fromLatin1("status.page"));
    m_current = new QLabel(this);
    m_current->setObjectName(QString::fromLatin1("status.selection"));
    QLabel* parts[] = {m_source, m_userStatus, m_pageStatus, m_current};
    for (int i = 0; i < 4; ++i) {
        parts[i]->setMargin(arp::ui::Metrics::gap());
        // 窗口窄时这几项先让位（文字从右边截掉），右侧的状态图例保持完整。
        parts[i]->setMinimumWidth(1);
        if (i > 0) {
            statusBar()->addWidget(statusDivider(this));
        }
        statusBar()->addWidget(parts[i], i == 3 ? 1 : 0);
    }

    QWidget* legend = new QWidget(this);
    legend->setObjectName(QString::fromLatin1("status.legend"));
    legend->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Preferred);
    QHBoxLayout* layout = new QHBoxLayout(legend);
    layout->setContentsMargins(0, 0, arp::ui::Metrics::gap(), 0);
    layout->setSpacing(arp::ui::Metrics::gap() * 3);
    arp::ui::StatusLamp* normalLamp = nullptr;
    arp::ui::StatusLamp* maintenanceLamp = nullptr;
    layout->addWidget(legendItem(&normalLamp, &m_legendNormal, "legend.normal", legend));
    layout->addWidget(legendItem(&m_alarmLamp, &m_legendAlarm, "legend.alarm", legend));
    layout->addWidget(legendItem(&maintenanceLamp, &m_legendMaintenance, "legend.maintenance", legend));
    normalLamp->setTone(arp::ui::StatusTone::Normal, true);
    maintenanceLamp->setTone(arp::ui::StatusTone::Maintenance, true);
    statusBar()->addPermanentWidget(legend);
}

QString StudioWindow::sectionTitle(int section) const {
    switch (section) {
    case SectionDatabase:
        return StudioUi::tr("数据库组态");
    case SectionGraphics:
        return StudioUi::tr("图形组态");
    case SectionComm:
        return StudioUi::tr("通讯组态");
    case SectionSequence:
        return StudioUi::tr("程序化操作组态");
    case SectionSystem:
        return StudioUi::tr("系统维护");
    default:
        return QString();
    }
}

QString StudioWindow::sectionNotice(int section) const {
    if (section == SectionGraphics) {
        return StudioUi::tr("画面编辑器还没有挂入组态工具。挂入后在这里按图形、信号、设备、模板列出画面和图元。");
    }
    if (section == SectionSequence) {
        return StudioUi::tr("操作票组态还没有提供。提供后在这里列出操作票和票项。");
    }
    return QString();
}

int StudioWindow::sectionOfPage(int page) {
    for (int section = 0; section < kStudioSectionCount; ++section) {
        for (int i = 0; i < 6 && kSectionPages[section][i] >= 0; ++i) {
            if (kSectionPages[section][i] == page) {
                return section;
            }
        }
    }
    return -1;
}

QSize StudioWindow::sizeHint() const {
    const QFontMetrics metrics(font());
    const int height = metrics.height();
    const int width = metrics.averageCharWidth();
    if (height < 1 || width < 1) {
        return QMainWindow::sizeHint();
    }
    return QSize(width * 170, height * 46);
}

QString StudioWindow::dbConnectError() const {
    return m_dbError;
}

StudioStore* StudioWindow::store() const {
    return m_store;
}

OutputModel* StudioWindow::output() const {
    return m_output;
}

void StudioWindow::report(OutputLevel level, const QString& module, const QString& text, int page) {
    m_output->append(level, module, text, page);
}

bool StudioWindow::activateOutput(int row) {
    if (row < 0 || row >= m_output->rowCount()) {
        return false;
    }
    const int page = m_output->entryAt(row).page;
    return page >= 0 && openPage(page);
}

bool StudioWindow::isLoggedIn() const {
    return m_loggedIn;
}

bool StudioWindow::loginWith(const QString& personName, const QString& password, QString* error) {
    const StudioLoginResult result = authenticateUser(m_store, personName, password);
    if (!result.accepted) {
        if (error != nullptr) {
            *error = result.error;
        }
        report(OutputLevel::Warning, StudioUi::tr("登录"), StudioUi::tr("登录失败：%1").arg(result.error));
        return false;
    }
    m_personId = result.personId;
    m_loggedIn = true;
    noteLogin(m_store, result);
    applyMenu();
    int visible = 0;
    int writable = 0;
    for (int i = 0; i < kStudioPageCount; ++i) {
        visible += m_grant.pages[i].visible ? 1 : 0;
        writable += m_grant.pages[i].writable ? 1 : 0;
    }
    const QString name = m_grant.personName.trimmed().isEmpty() ? m_grant.personId : m_grant.personName;
    report(OutputLevel::Info, StudioUi::tr("登录"),
           StudioUi::tr("已登录：%1，可见 %2 页，其中可改 %3 页").arg(name).arg(visible).arg(writable));
    // 登录后没有打开的页时，打开第一个可见的页，免得停在空白处。
    if (m_documents->count() == 0) {
        for (int i = 0; i < kStudioPageCount; ++i) {
            if (m_grant.pages[i].visible) {
                openPage(i);
                break;
            }
        }
    }
    return true;
}

void StudioWindow::logout() {
    const bool was = m_loggedIn;
    m_loggedIn = false;
    m_personId.clear();
    applyMenu();
    if (was) {
        report(OutputLevel::Info, StudioUi::tr("登录"), StudioUi::tr("已注销"));
    }
}

SessionDialog* StudioWindow::openLoginDialog() {
    if (m_login == nullptr) {
        m_login = new SessionDialog(m_store, this);
        if (QApplication::instance()->property("arp.studio.snap").toBool()) {
            m_login->setAttribute(Qt::WA_DontShowOnScreen, true);
        }
        connect(m_login, SIGNAL(loginRequested()), this, SLOT(onLoginRequested()));
    }
    m_login->reload();
    m_login->show();
    m_login->raise();
    m_login->activateWindow();
    return m_login;
}

void StudioWindow::onLogin() {
    openLoginDialog();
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
        m_login->showError(error.isEmpty() ? StudioUi::tr("登录失败") : error);
        return;
    }
    m_login->hide();
}

bool StudioWindow::pageAvailable(int page) const {
    return page >= 0 && page < kStudioPageCount && m_grant.pages[page].visible;
}

QWidget* StudioWindow::pageWidget(int page) const {
    return page >= 0 && page < kStudioPageCount ? m_pages[page] : nullptr;
}

int StudioWindow::pageIndexOf(QWidget* widget) const {
    for (int i = 0; i < kStudioPageCount; ++i) {
        if (widget != nullptr && m_pages[i] == widget) {
            return i;
        }
    }
    return -1;
}

bool StudioWindow::openPage(int page) {
    if (!pageAvailable(page) || m_pages[page] == nullptr) {
        return false;
    }
    QWidget* widget = m_pages[page];
    int index = m_documents->indexOf(widget);
    if (index < 0) {
        index = m_documents->addTab(widget, studioPageTitle(page));
        m_documents->setTabToolTip(index, sectionTitle(sectionOfPage(page)) + StudioUi::tr(" / ")
                                              + studioPageTitle(page));
        report(OutputLevel::Info, sectionTitle(sectionOfPage(page)),
               StudioUi::tr("打开「%1」").arg(studioPageTitle(page)), page);
    }
    m_documents->setCurrentIndex(index);
    m_central->setCurrentWidget(m_documents);
    refreshChrome();
    return true;
}

bool StudioWindow::closePage(int page) {
    QWidget* widget = pageWidget(page);
    const int index = widget == nullptr ? -1 : m_documents->indexOf(widget);
    if (index < 0) {
        return false;
    }
    m_documents->removeTab(index);
    widget->setParent(m_pool);
    if (m_documents->count() == 0) {
        m_central->setCurrentWidget(m_welcome);
    }
    refreshChrome();
    return true;
}

void StudioWindow::closeAllPages() {
    while (m_documents->count() > 0) {
        closePage(pageIndexOf(m_documents->widget(0)));
    }
}

bool StudioWindow::isPageOpen(int page) const {
    QWidget* widget = pageWidget(page);
    return widget != nullptr && m_documents->indexOf(widget) >= 0;
}

int StudioWindow::currentPage() const {
    if (m_central->currentWidget() != m_documents) {
        return -1;
    }
    return pageIndexOf(m_documents->currentWidget());
}

int StudioWindow::openPageCount() const {
    return m_documents->count();
}

TablePage* StudioWindow::currentTablePage() const {
    const int page = currentPage();
    PageSet* set = nullptr;
    if (page == PagePrimary) {
        set = m_primary;
    } else if (page == PagePoints) {
        set = m_points;
    } else if (page == PageUsers) {
        set = m_users;
    }
    return set == nullptr ? nullptr : set->currentTable();
}

void StudioWindow::onNavigatorItem(QListWidgetItem* item) {
    if (item != nullptr) {
        openPage(item->data(kPageRole).toInt());
    }
}

void StudioWindow::onTreeActivated(QTreeWidgetItem* item) {
    if (item == nullptr) {
        return;
    }
    // 双击装置打开四遥点表，其余节点打开一次设备；没有权限的页不打开。
    const int page = item->data(0, RoleKind).toInt() == AssetUnit ? PagePoints : PagePrimary;
    if (!openPage(page) && m_loggedIn) {
        report(OutputLevel::Warning, sectionTitle(SectionDatabase),
               StudioUi::tr("当前用户不能打开「%1」").arg(studioPageTitle(page)));
    }
}

void StudioWindow::onCloseTab(int index) {
    closePage(pageIndexOf(m_documents->widget(index)));
}

void StudioWindow::onCloseCurrent() {
    closePage(currentPage());
}

void StudioWindow::onCloseOthers() {
    const int keep = currentPage();
    for (int i = m_documents->count() - 1; i >= 0; --i) {
        const int page = pageIndexOf(m_documents->widget(i));
        if (page != keep) {
            closePage(page);
        }
    }
}

void StudioWindow::onCloseAll() {
    closeAllPages();
}

void StudioWindow::onWindowMenu() {
    for (int i = 0; i < m_windowEntries.size(); ++i) {
        m_windowMenu->removeAction(m_windowEntries.at(i));
        delete m_windowEntries.at(i);
    }
    m_windowEntries.clear();
    for (int i = 0; i < m_documents->count(); ++i) {
        QAction* entry = m_windowMenu->addAction(m_documents->tabText(i));
        entry->setCheckable(true);
        entry->setChecked(i == m_documents->currentIndex());
        entry->setData(i);
        connect(entry, SIGNAL(triggered()), this, SLOT(onWindowEntry()));
        m_windowEntries.append(entry);
    }
}

void StudioWindow::onWindowEntry() {
    QAction* entry = qobject_cast<QAction*>(sender());
    if (entry != nullptr) {
        m_documents->setCurrentIndex(entry->data().toInt());
    }
}

void StudioWindow::onDocumentChanged() {
    refreshChrome();
}

void StudioWindow::onAdd() {
    if (TablePage* table = currentTablePage()) {
        table->onAdd();
    }
}

void StudioWindow::onEdit() {
    if (TablePage* table = currentTablePage()) {
        table->onEdit();
    }
}

void StudioWindow::onRemove() {
    if (TablePage* table = currentTablePage()) {
        table->onRemove();
    }
}

void StudioWindow::onOutputActivated(const QModelIndex& index) {
    if (index.isValid()) {
        activateOutput(index.row());
    }
}

void StudioWindow::onClearOutput() {
    m_output->clear();
}

void StudioWindow::onAbout() {
    arp::ui::Notice::information(
        this, StudioUi::tr("关于组态工具"),
        StudioUi::tr("arp3000 组态工具：在一个程序里完成数据库、通讯和系统维护的组态。\n"
                     "运行画面在运行主程序里，不在本程序。\n数据来源：%1")
            .arg(m_store->dataSourceText()));
}

/* 当前页变了：编辑动作只对可改的表格页可用；状态栏写当前页和是否可改；导航里选中对应的项。 */
void StudioWindow::refreshChrome() {
    const int page = currentPage();
    TablePage* table = currentTablePage();
    const bool editable = table != nullptr && table->isWritable();
    m_addAction->setEnabled(editable);
    m_editAction->setEnabled(editable);
    m_removeAction->setEnabled(editable);
    const bool open = m_documents->count() > 0;
    m_closeAction->setEnabled(open);
    m_closeOthersAction->setEnabled(m_documents->count() > 1);
    m_closeAllAction->setEnabled(open);
    if (page < 0) {
        m_pageStatus->setText(StudioUi::tr("当前页：无"));
    } else {
        m_pageStatus->setText(StudioUi::tr("当前页：%1 · %2")
                                  .arg(studioPageTitle(page))
                                  .arg(m_grant.pages[page].writable ? StudioUi::tr("可改") : StudioUi::tr("只读")));
    }
    for (int i = 0; i < kStudioPageCount; ++i) {
        if (m_navItems[i] != nullptr) {
            m_navItems[i]->setSelected(i == page);
        }
    }
    if (page >= 0) {
        const int section = sectionOfPage(page);
        if (section >= 0 && m_navigator->currentIndex() != section && section != SectionDatabase) {
            m_navigator->setCurrentIndex(section);
        }
    }
}

void StudioWindow::refreshWelcome() {
    m_welcomeTitle->setText(StudioUi::tr("组态工具"));
    if (!m_loggedIn) {
        m_welcomeText->setText(StudioUi::tr("登录后按用户组权限，在左侧「配置导航」里列出可以打开的配置页。"));
    } else {
        m_welcomeText->setText(StudioUi::tr("从左侧「配置导航」选择要打开的页；双击厂站树的节点，直接打开对应的表。"));
    }
    m_welcomeLogin->setText(StudioUi::tr("登录"));
    m_welcomeLogin->setMinimumWidth(StudioStyle::textWidth(m_welcomeLogin->text()) + arp::ui::Metrics::gap() * 12);
    m_welcomeLogin->setMinimumHeight(fontMetrics().height() + arp::ui::Metrics::gap() * 3);
    m_welcomeLogin->setVisible(!m_loggedIn);
    m_welcomeSource->setText(StudioUi::tr("数据来源：%1").arg(m_store->dataSourceText()));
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
    for (int i = 0; i < kStudioPageCount; ++i) {
        if (m_navItems[i] != nullptr) {
            m_navItems[i]->setHidden(!m_grant.pages[i].visible);
        }
    }
    for (int section = 0; section < kStudioSectionCount; ++section) {
        int total = 0;
        int shown = 0;
        for (int i = 0; i < 6 && kSectionPages[section][i] >= 0; ++i) {
            ++total;
            shown += m_grant.pages[kSectionPages[section][i]].visible ? 1 : 0;
        }
        QListWidget* list = m_sectionLists[section];
        const int rowHeight = list->count() > 0 ? list->item(0)->sizeHint().height() : 0;
        list->setFixedHeight(rowHeight * shown + list->frameWidth() * 2);
        list->setVisible(shown > 0);
        QString empty;
        if (total > 0 && shown == 0) {
            empty = m_loggedIn ? StudioUi::tr("当前用户没有这一组的权限。") : StudioUi::tr("登录后显示这一组的配置页。");
        }
        m_sectionEmpty[section]->setText(empty);
        m_sectionEmpty[section]->setVisible(!empty.isEmpty());
    }
    // 权限变了，已打开但不再可见的页随即关掉，并写进信息输出。
    for (int i = m_documents->count() - 1; i >= 0; --i) {
        const int page = pageIndexOf(m_documents->widget(i));
        if (page >= 0 && !m_grant.pages[page].visible) {
            closePage(page);
            report(OutputLevel::Info, StudioUi::tr("登录"),
                   StudioUi::tr("权限变化，已关闭「%1」").arg(studioPageTitle(page)));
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
    if (!m_grant.loggedIn) {
        m_userStatus->setText(StudioUi::tr("未登录"));
    } else if (m_grant.personName.trimmed().isEmpty()) {
        m_userStatus->setText(StudioUi::tr("当前用户 人员编号=%1").arg(m_grant.personId));
    } else {
        m_userStatus->setText(StudioUi::tr("当前用户 %1").arg(m_grant.personName));
    }
    m_loginAction->setEnabled(!m_loggedIn);
    m_logoutAction->setEnabled(m_loggedIn);
    refreshWelcome();
    refreshChrome();
}

void StudioWindow::showEvent(QShowEvent* event) {
    QMainWindow::showEvent(event);
    if (!m_initialSize) {
        m_initialSize = true;
        const QSize hint = sizeHint();
        if (hint.width() > 0 && hint.height() > 0) {
            resize(hint);
        }
        // 版面（停靠位置和大小）只在正常运行时恢复；自检和截图用固定的初始版面。
        if (!QApplication::instance()->property("arp.studio.check").toBool()) {
            QSettings settings;
            const QByteArray geometry = settings.value(QLatin1String(kGeometryKey)).toByteArray();
            const QByteArray state = settings.value(QLatin1String(kStateKey)).toByteArray();
            if (!geometry.isEmpty()) {
                restoreGeometry(geometry);
            }
            if (!state.isEmpty() && restoreState(state)) {
                m_docksSized = true;
            }
        }
    }
    applyDockSizes();
}

void StudioWindow::closeEvent(QCloseEvent* event) {
    if (!QApplication::instance()->property("arp.studio.check").toBool()) {
        QSettings settings;
        settings.setValue(QLatin1String(kGeometryKey), saveGeometry());
        settings.setValue(QLatin1String(kStateKey), saveState());
    }
    QMainWindow::closeEvent(event);
}

/* 首次显示：配置导航约占五分之一宽，信息输出约八行高，都按字体量出。 */
void StudioWindow::applyDockSizes() {
    if (m_docksSized) {
        return;
    }
    m_docksSized = true;
    const QFontMetrics metrics(font());
    const int navigatorWidth = qMax(metrics.averageCharWidth() * 34, width() / 5);
    const int outputHeight = arp::ui::Metrics::rowHeight(metrics) * 8;
    resizeDocks(QList<QDockWidget*>() << m_navigatorDock, QList<int>() << navigatorWidth, Qt::Horizontal);
    resizeDocks(QList<QDockWidget*>() << m_outputDock, QList<int>() << outputHeight, Qt::Vertical);
}

void StudioWindow::buildPages() {
    m_primary = new PageSet(StudioUi::tr("一次设备：维护厂站、间隔、设备。表头用中文，数据仍对应原列。"), m_pool);
    m_primary->setObjectName(QString::fromLatin1("page.primary"));
    m_primary->addTable(m_store, QLatin1String("CFGSITE"), FilterPrimary);
    m_primary->addTable(m_store, QLatin1String("CFGBAY"), FilterPrimary);
    m_primary->addTable(m_store, QLatin1String("CFGEQUIP"), FilterPrimary);

    m_points = new PageSet(StudioUi::tr("四遥点表按当前装置过滤。"), m_pool);
    m_points->setObjectName(QString::fromLatin1("page.points"));
    m_points->addTable(m_store, QLatin1String("RTANALOG"), FilterPoints);
    m_points->addTable(m_store, QLatin1String("RTDIGITAL"), FilterPoints);
    m_points->addTable(m_store, QLatin1String("RTCONTROL"), FilterPoints);
    m_points->addTable(m_store, QLatin1String("RTPOWER"), FilterPoints);
    m_points->addTable(m_store, QLatin1String("ARPSET"), FilterPoints);

    m_ports = createPortMount(m_pool);
    m_nodes = new NodePage(m_store, m_pool);
    m_messages = createMessageMount(m_pool);

    m_users = new PageSet(
        StudioUi::tr("用户维护用户、用户组和标准组权限。口令只显示已设置或未设置。"),
        m_pool);
    m_users->setObjectName(QString::fromLatin1("page.users"));
    m_users->addTable(m_store, QLatin1String("CFGSYSUSER"), FilterNone);
    m_users->addTable(m_store, QLatin1String("CFGSYSUSERGROUP"), FilterNone);
    m_users->addTable(m_store, QLatin1String("STDUSERGROUPAUTHORITY"), FilterNone);

    m_access = new AccessPage(m_pool);
    m_database = createDatabaseMount(m_pool);
    m_dbmaint = createDbMaintMount(m_pool);
    m_realtime = createRealtimeMount(m_pool);

    QWidget* pages[kStudioPageCount] = {
        m_primary, m_points, m_ports, m_nodes, m_messages,
        m_users, m_access, m_database, m_dbmaint, m_realtime
    };
    for (int i = 0; i < kStudioPageCount; ++i) {
        m_pages[i] = pages[i];
    }
    PageSet* sets[] = {m_primary, m_points, m_users};
    for (int i = 0; i < 3; ++i) {
        connect(sets[i], SIGNAL(currentTableChanged()), this, SLOT(onDocumentChanged()));
    }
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

/* 状态栏的告警图例只在有未复归告警（CFGBAY / CFGEQUIP 的 ABNORMALFLASHFLAG 为 1）时变红并闪烁，
 * 没有时灯灭成灰色、字用淡色。 */
void StudioWindow::refreshAlarmLegend() {
    if (m_legendAlarm == nullptr || m_alarmLamp == nullptr) {
        return;
    }
    const bool unrestored = hasUnrestoredAlarm(m_store);
    if (unrestored) {
        StudioStyle::applyTone(m_legendAlarm, StudioTone::Alarm);
        m_alarmLamp->setTone(arp::ui::StatusTone::Alarm, true);
        m_legendAlarm->setToolTip(StudioUi::tr("有未复归的告警（设备或间隔的异常闪烁标志）"));
    } else {
        StudioStyle::applyTone(m_legendAlarm, StudioTone::None);
        setInk(m_legendAlarm, arp::ui::Palette::muted());
        m_alarmLamp->setTone(arp::ui::StatusTone::CommBreak, true);
        m_legendAlarm->setToolTip(StudioUi::tr("没有未复归的告警"));
    }
    m_alarmLamp->setBlinking(unrestored);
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
    setWindowTitle(StudioUi::tr("组态工具"));
    m_fileMenu->setTitle(StudioUi::tr("文件(&F)"));
    m_editMenu->setTitle(StudioUi::tr("编辑(&E)"));
    m_viewMenu->setTitle(StudioUi::tr("视图(&V)"));
    m_languageMenu->setTitle(StudioUi::tr("语言"));
    m_windowMenu->setTitle(StudioUi::tr("窗口(&W)"));
    m_helpMenu->setTitle(StudioUi::tr("帮助(&H)"));
    m_loginAction->setText(StudioUi::tr("登录"));
    m_logoutAction->setText(StudioUi::tr("注销"));
    m_addAction->setText(StudioUi::tr("新增"));
    m_addAction->setToolTip(StudioUi::tr("在当前表新增一条记录（Insert）"));
    m_editAction->setText(StudioUi::tr("修改"));
    m_editAction->setToolTip(StudioUi::tr("修改当前表选中的记录（F2）"));
    m_removeAction->setText(StudioUi::tr("删除"));
    m_removeAction->setToolTip(StudioUi::tr("删除当前表选中的记录（Delete）"));
    m_closeAction->setText(StudioUi::tr("关闭当前页"));
    m_closeOthersAction->setText(StudioUi::tr("关闭其他页"));
    m_closeAllAction->setText(StudioUi::tr("关闭全部页"));
    m_quitAction->setText(StudioUi::tr("退出"));
    m_clearOutputAction->setText(StudioUi::tr("清空信息输出"));
    m_aboutAction->setText(StudioUi::tr("关于组态工具"));
    m_toolBar->setWindowTitle(StudioUi::tr("常用工具条"));
    const QString code = StudioI18n::instance() == nullptr
        ? QString::fromLatin1("zh_CN")
        : StudioI18n::instance()->language();
    m_chineseAction->setText(StudioUi::tr("中文"));
    m_chineseAction->setChecked(code == QLatin1String("zh_CN"));
    m_englishAction->setText(StudioUi::tr("英文"));
    m_englishAction->setChecked(code == QLatin1String("en_US"));

    m_navigatorDock->setWindowTitle(StudioUi::tr("配置导航"));
    m_outputDock->setWindowTitle(StudioUi::tr("信息输出"));
    QDockWidget* docks[] = {m_navigatorDock, m_outputDock};
    for (int i = 0; i < 2; ++i) {
        if (QLabel* caption = findChild<QLabel*>(docks[i]->objectName() + QStringLiteral(".title"))) {
            caption->setText(docks[i]->windowTitle());
        }
    }
    m_navigatorDock->toggleViewAction()->setText(StudioUi::tr("配置导航"));
    m_outputDock->toggleViewAction()->setText(StudioUi::tr("信息输出"));
    for (int section = 0; section < kStudioSectionCount; ++section) {
        m_navigator->setItemText(section, sectionTitle(section));
        const QString notice = sectionNotice(section);
        m_sectionNotice[section]->setText(notice);
        m_sectionNotice[section]->setVisible(!notice.isEmpty());
    }
    for (int i = 0; i < kStudioPageCount; ++i) {
        if (m_navItems[i] != nullptr) {
            m_navItems[i]->setText(studioPageTitle(i));
            m_navItems[i]->setToolTip(sectionTitle(sectionOfPage(i)) + StudioUi::tr(" / ") + studioPageTitle(i));
        }
        const int tab = m_pages[i] == nullptr ? -1 : m_documents->indexOf(m_pages[i]);
        if (tab >= 0) {
            m_documents->setTabText(tab, studioPageTitle(i));
        }
    }
    m_treeCaption->setText(StudioUi::tr("厂站 / 间隔 / 设备 / 装置"));
    m_legendNormal->setText(StudioUi::tr("正常"));
    m_legendAlarm->setText(StudioUi::tr("告警"));
    m_legendMaintenance->setText(StudioUi::tr("检修"));
    refreshAlarmLegend();
    if (m_primary != nullptr) {
        m_primary->setHint(StudioUi::tr("一次设备：维护厂站、间隔、设备。表头用中文，数据仍对应原列。"));
    }
    if (m_users != nullptr) {
        m_users->setHint(StudioUi::tr("用户维护用户、用户组和标准组权限。口令只显示已设置或未设置。"));
    }
    m_output->headerDataChanged(Qt::Horizontal, 0, OutputModel::kColumnCount - 1);
    pushSelection();
    applyMenu();
}

}  // namespace studio
}  // namespace arp
