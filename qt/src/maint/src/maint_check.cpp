#include "maint_check.h"

#include "maint_product.h"

#include "arp/studio/config_page.h"
#include "arp/studio/navigator_tree.h"
#include "arp/studio/studio_app.h"
#include "arp/studio/studio_snapshot.h"
#include "arp/studio/studio_window.h"
#include "arp/ui/layout_audit.h"
#include "arp/ui/session.h"
#include "arp/ui/session_publisher.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QLineEdit>
#include <QStackedWidget>
#include <QStringList>
#include <QTabWidget>
#include <QTextStream>
#include <QToolBox>
#include <QTreeWidget>

#include <functional>

namespace arp {
namespace maint {

namespace {

using arp::studio::StudioApp;
using arp::studio::StudioWindow;

int g_passes = 0;
int g_failures = 0;

void expect(bool condition, const QString &what) {
    if (condition) {
        ++g_passes;
        return;
    }
    ++g_failures;
    QTextStream err(stderr);
    err.setCodec("UTF-8");
    err << QStringLiteral("arp_maint: 自检失败：") << what << QStringLiteral("\n");
}

void printError(const QString &text) {
    QTextStream err(stderr);
    err.setCodec("UTF-8");
    err << QStringLiteral("arp_maint: ") << text << QStringLiteral("\n");
}

bool waitFor(const std::function<bool()> &done, int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

/* 系统维护的三页，截图和版面检查都开这几页。数据导入在组态工具里做，这里没有
 * （用户 2026-11-26）。 */
QStringList maintKeys() {
    return QStringList() << QStringLiteral("maint.users") << QStringLiteral("maint.dbmaint")
                         << QStringLiteral("maint.connection");
}

/* 数据库维护下面的六项，顺序同页里的页栈。 */
QStringList dbmaintItems() {
    return QStringList() << QStringLiteral("配置库导入") << QStringLiteral("配置库导出")
                         << QStringLiteral("版本升级") << QStringLiteral("备份恢复")
                         << QStringLiteral("历史清理") << QStringLiteral("历史记录");
}

/* 六项的键（交给数据库维护页的 focusObject），顺序同上。 */
QStringList dbmaintItemKeys() {
    return QStringList() << QStringLiteral("import") << QStringLiteral("export")
                         << QStringLiteral("upgrade") << QStringLiteral("backup")
                         << QStringLiteral("cleanup") << QStringLiteral("history");
}

/* 截图和版面检查只看得到每个页签的当前项：数据库维护的六项逐项切过去，各做一次 visit。 */
bool visitDbmaintItems(StudioApp *app, const std::function<bool(const QString &)> &visit) {
    const QStringList keys = dbmaintItemKeys();
    for (int i = 0; i < keys.size(); ++i) {
        app->context()->requestOpen(QStringLiteral("maint.dbmaint"), keys.at(i));
        arp::studio::settleEvents();
        if (!visit(keys.at(i))) {
            return false;
        }
    }
    return true;
}

arp::studio::NavigatorTree *maintNavigator(StudioWindow *window) {
    if (window->sectionCount() == 0) {
        return nullptr;
    }
    arp::studio::NavigatorTree *tree =
        window->sectionWidget(0)->findChild<arp::studio::NavigatorTree *>();
    return tree != nullptr ? tree
                           : qobject_cast<arp::studio::NavigatorTree *>(window->sectionWidget(0));
}

/* 外框：标题是「系统维护」，导航里只有「系统维护」一个分区，三个节点都在，数据库维护下面挂六项。 */
void checkFrame(StudioWindow *window) {
    expect(window->windowTitle().startsWith(QStringLiteral("系统维护")),
           QStringLiteral("窗口标题是「系统维护」：") + window->windowTitle());
    QStringList sections;
    for (int i = 0; i < window->sectionCount(); ++i) {
        sections << window->sectionTitle(i);
    }
    expect(sections == QStringList(QStringLiteral("系统维护")),
           QStringLiteral("导航只有系统维护一个分区：") + sections.join(QLatin1Char(' ')));
    QStringList nodes;
    arp::studio::NavigatorTree *tree = maintNavigator(window);
    for (int i = 0; tree != nullptr && i < tree->tree()->topLevelItemCount(); ++i) {
        nodes << tree->tree()->topLevelItem(i)->text(0);
    }
    expect(nodes == QStringList() << QStringLiteral("用户与权限") << QStringLiteral("数据库维护")
                                  << QStringLiteral("连接配置"),
           QStringLiteral("系统维护的三个节点：") + nodes.join(QLatin1Char(' ')));
    QStringList items;
    QTreeWidgetItem *dbmaint = tree != nullptr ? tree->tree()->topLevelItem(1) : nullptr;
    for (int i = 0; dbmaint != nullptr && i < dbmaint->childCount(); ++i) {
        items << dbmaint->child(i)->text(0);
    }
    expect(items == dbmaintItems(),
           QStringLiteral("数据库维护下的六项：") + items.join(QLatin1Char(' ')));
    expect(qApp->styleSheet().isEmpty(), QStringLiteral("没有样式表"));
}

/* 只给维护角色：没登录时导航不能用；监视用户登录被拒；维护用户登录后三页都能开、能改，导航里的
 * 数据库维护六项切到页里对应的一项；注销后页全关、导航又不能用。 */
void checkAccess(StudioApp *app, StudioWindow *window) {
    expect(!window->navigator()->isEnabled(), QStringLiteral("没登录时配置导航不能用"));
    QString error;
    expect(!app->login(QStringLiteral("监视"), QString(), &error) &&
               error.contains(QStringLiteral("没有系统维护权限")),
           QStringLiteral("监视用户登录被拒：") + error);
    expect(!app->context()->session().isLoggedIn(), QStringLiteral("被拒后仍未登录"));
    error.clear();
    expect(app->login(QStringLiteral("维护"), QString(), &error),
           QStringLiteral("维护用户登录：") + error);
    expect(window->navigator()->isEnabled(), QStringLiteral("维护用户登录后导航能用"));
    const QStringList keys = maintKeys();
    for (int i = 0; i < keys.size(); ++i) {
        arp::studio::ConfigPage *page = window->openPage(keys.at(i));
        expect(page != nullptr && !page->pageTitle().isEmpty(),
               QStringLiteral("打开 ") + keys.at(i));
    }
    expect(window->documentTabs()->count() == keys.size(), QStringLiteral("三页各一个页签"));
    arp::studio::ConfigPage *users = window->findPage(QStringLiteral("maint.users"));
    expect(users != nullptr && users->isEditable(), QStringLiteral("维护用户可以改用户与权限"));
    // 在导航里激活「备份恢复」：开着的数据库维护页切到第四项，不另开页签。
    arp::studio::NavigatorTree *tree = maintNavigator(window);
    QTreeWidgetItem *backup =
        tree != nullptr ? tree->findNode(QStringLiteral("maint.dbmaint/backup")) : nullptr;
    if (backup != nullptr) {
        emit tree->tree()->itemActivated(backup, 0);
        arp::studio::settleEvents();
    }
    arp::studio::ConfigPage *dbmaint = window->findPage(QStringLiteral("maint.dbmaint"));
    QStackedWidget *items =
        dbmaint != nullptr ? dbmaint->findChild<QStackedWidget *>(QStringLiteral("dbmaint.pages"))
                           : nullptr;
    expect(backup != nullptr && items != nullptr && items->currentIndex() == 3 &&
               window->documentTabs()->count() == keys.size(),
           QStringLiteral("导航里的「备份恢复」切到数据库维护页的备份恢复"));
    // 连接配置页能填库名和账号（口令不在页上填）。
    arp::studio::ConfigPage *connection = window->findPage(QStringLiteral("maint.connection"));
    expect(
        connection != nullptr &&
            connection->findChild<QLineEdit *>(QStringLiteral("connection.database")) != nullptr &&
            connection->findChild<QLineEdit *>(QStringLiteral("connection.user")) != nullptr,
        QStringLiteral("连接配置页有数据库名和账号"));
    bool secretField = false;
    const QList<QLineEdit *> edits =
        connection != nullptr ? connection->findChildren<QLineEdit *>() : QList<QLineEdit *>();
    for (int i = 0; i < edits.size(); ++i) {
        secretField = secretField || edits.at(i)->echoMode() != QLineEdit::Normal;
    }
    expect(!secretField, QStringLiteral("连接配置页不收口令"));
    app->logout();
    arp::studio::settleEvents();
    expect(window->documentTabs()->count() == 0 && !window->navigator()->isEnabled(),
           QStringLiteral("注销后页全关、导航不能用"));
}

/* 任务栏的登录：监视角色的不算，维护角色的带进来。通道名带进程号（自检隔离）。 */
void checkTaskbarSession(StudioApp *app) {
    const QString channel =
        QStringLiteral("arp_maint_check_%1").arg(QCoreApplication::applicationPid());
    arp::ui::SessionPublisher publisher;
    QString error;
    expect(publisher.listen(channel, &error), QStringLiteral("会话发布方监听：") + error);
    app->startSessionChannel(channel);
    arp::ui::Session monitor;
    monitor.begin(QStringLiteral("监视"), arp::ui::Role::Monitor);
    publisher.publish(monitor);
    waitFor([]() { return false; }, 500);
    expect(!app->context()->session().isLoggedIn(), QStringLiteral("任务栏的监视角色登录不算"));
    arp::ui::Session maintenance;
    maintenance.begin(QStringLiteral("维护"), arp::ui::Role::Maintenance);
    publisher.publish(maintenance);
    expect(waitFor([app]() { return app->context()->session().isLoggedIn(); }, 3000),
           QStringLiteral("任务栏的维护角色登录带进系统维护"));
    publisher.publish(arp::ui::Session());
    expect(waitFor([app]() { return !app->context()->session().isLoggedIn(); }, 3000),
           QStringLiteral("任务栏注销后系统维护也注销"));
    publisher.close();
}

}  // namespace

int runMaintCheck() {
    StudioApp app(maintProduct());
    QString error;
    expect(app.loadFixture(&error), QStringLiteral("合成数据：") + error);
    app.registerModules();
    StudioWindow *window = app.createWindow();
    window->setPersistLayout(false);
    window->setAttribute(Qt::WA_DontShowOnScreen, true);
    window->resize(1600, 900);
    window->show();
    arp::studio::settleEvents();

    checkFrame(window);
    checkAccess(&app, window);
    checkTaskbarSession(&app);

    arp::studio::closeSampleWindow(window);
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QStringLiteral("arp_maint --check: %1 项通过，%2 项失败\n")
               .arg(g_passes)
               .arg(g_failures);
    return g_failures == 0 ? 0 : 1;
}

int runMaintSnap(const QString &file, const QSize &physical) {
    StudioApp app(maintProduct());
    QString error;
    StudioWindow *window = arp::studio::openSampleWindow(&app, physical, maintKeys(),
                                                         QStringLiteral("系统维护"), &error);
    if (window == nullptr) {
        printError(error);
        return 1;
    }
    window->documentTabs()->setCurrentIndex(0);
    arp::studio::settleEvents();
    bool saved = arp::studio::saveWindowSnaps(window, file, &error);
    // 数据库维护的六项另存 <文件>-dbmaint-<键>.png。
    const QFileInfo info(file);
    saved = saved && visitDbmaintItems(&app, [&](const QString &key) {
                const QString path = QDir(info.absolutePath())
                                         .filePath(info.completeBaseName() +
                                                   QStringLiteral("-dbmaint-%1.png").arg(key));
                if (!window->grab().save(path, "PNG")) {
                    error = QStringLiteral("无法写入截图 ") + path;
                    return false;
                }
                return true;
            });
    if (!saved) {
        printError(error);
    }
    arp::studio::closeSampleWindow(window);
    return saved ? 0 : 1;
}

int runMaintLayoutCheck(const QSize &physical) {
    StudioApp app(maintProduct());
    QString error;
    StudioWindow *window = arp::studio::openSampleWindow(&app, physical, maintKeys(),
                                                         QStringLiteral("系统维护"), &error);
    if (window == nullptr) {
        printError(error);
        return 1;
    }
    QStringList problems = arp::studio::auditWindowPages(window, physical);
    visitDbmaintItems(&app, [&](const QString &key) {
        const QStringList found =
            arp::ui::LayoutAudit::findProblems(window, arp::studio::snapLogicalSize(physical));
        for (int k = 0; k < found.size(); ++k) {
            const QString line = QStringLiteral("［数据库维护 %1］%2").arg(key, found.at(k));
            if (!problems.contains(line)) {
                problems.append(line);
            }
        }
        return true;
    });
    arp::studio::closeSampleWindow(window);
    const QString where = QStringLiteral("%1x%2 缩放 %3")
                              .arg(physical.width())
                              .arg(physical.height())
                              .arg(qApp->devicePixelRatio());
    if (!problems.isEmpty()) {
        for (int i = 0; i < problems.size(); ++i) {
            printError(where + QStringLiteral("：") + problems.at(i));
        }
        printError(QStringLiteral("版面检查发现 %1 处问题").arg(problems.size()));
        return 1;
    }
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QStringLiteral("arp_maint: 版面检查通过（%1）\n").arg(where);
    return 0;
}

}  // namespace maint
}  // namespace arp
