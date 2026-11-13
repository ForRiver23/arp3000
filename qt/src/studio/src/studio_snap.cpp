#include "studio_snap.h"

#include "arp/studio/config_page.h"
#include "arp/ui/layout_audit.h"
#include "studio_app.h"
#include "studio_window.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QPixmap>
#include <QTabWidget>
#include <QTextStream>
#include <QToolBox>

namespace arp {
namespace studio {

namespace {

void settle() {
    for (int i = 0; i < 5; ++i) {
        QCoreApplication::processEvents();
    }
}

void printError(const QString &text) {
    QTextStream err(stderr);
    err.setCodec("UTF-8");
    err << QStringLiteral("arp_studio: ") << text << QStringLiteral("\n");
}

QString pageFile(const QString &file, int index) {
    const QFileInfo info(file);
    return QDir(info.absolutePath()).filePath(info.completeBaseName() + QStringLiteral("-page-%1.png").arg(index));
}

/* size 是屏幕的物理像素；逻辑尺寸要除以设备像素比，截出的图才正好是 size（同 arp_client）。 */
QSize logicalSize(const QSize &size) {
    const qreal ratio = qApp->devicePixelRatio();
    return QSize(qRound(size.width() / ratio), qRound(size.height() / ratio));
}

/* 合成数据、维护身份，窗口不上屏，按屏幕摆好外框，每类页开一个代表页。画面编辑页最后打开，
 * 整窗停在它上面，导航也切到图形组态。 */
StudioWindow *openSamplePages(StudioApp *app, const QSize &size, QString *error) {
    if (!app->loadFixture(error)) {
        return nullptr;
    }
    app->registerModules();
    StudioWindow *window = app->createWindow();
    window->setPersistLayout(false);
    window->setAttribute(Qt::WA_DontShowOnScreen, true);
    const QRect logical(QPoint(0, 0), logicalSize(size));
    window->adaptToScreen(logical.size());
    window->setGeometry(logical);
    window->show();
    window->setGeometry(logical);
    app->login(QStringLiteral("维护"), QString(), error);

    const QStringList keys = QStringList()
                             << QStringLiteral("db.unit:1") << QStringLiteral("db.sys:client")
                             << QStringLiteral("maint.users") << QStringLiteral("seq.ticket:1")
                             << QStringLiteral("comm.node:1") << QStringLiteral("picture:1");
    for (int i = 0; i < keys.size(); ++i) {
        if (app->registry()->canCreate(keys.at(i))) {
            window->openPage(keys.at(i));
        }
    }
    for (int i = 0; i < window->sectionCount(); ++i) {
        if (window->sectionTitle(i) == QStringLiteral("图形组态")) {
            window->navigator()->setCurrentIndex(i);
        }
    }
    settle();
    /* 页都开好后再按屏幕收拢一次：画面页的最小尺寸比空外框大。 */
    window->adaptToScreen(logical.size());
    settle();
    window->setGeometry(logical);
    settle();
    return window;
}

void closeWindow(StudioWindow *window) {
    window->setCloseAnswer(CloseAnswer::Discard);
    window->close();
}

}  // namespace

int runStudioSnap(const QString &file, const QSize &size) {
    StudioApp app;
    QString error;
    StudioWindow *window = openSamplePages(&app, size, &error);
    if (window == nullptr) {
        printError(error);
        return 1;
    }
    if (!window->grab().save(file, "PNG")) {
        printError(QStringLiteral("无法写入截图 ") + file);
        return 1;
    }
    QTabWidget *tabs = window->documentTabs();
    for (int i = 0; i < tabs->count(); ++i) {
        tabs->setCurrentIndex(i);
        settle();
        if (!window->grab().save(pageFile(file, i + 1), "PNG")) {
            printError(QStringLiteral("无法写入截图 ") + pageFile(file, i + 1));
            return 1;
        }
    }
    closeWindow(window);
    return 0;
}

int runStudioLayoutCheck(const QSize &size) {
    StudioApp app;
    QString error;
    StudioWindow *window = openSamplePages(&app, size, &error);
    if (window == nullptr) {
        printError(error);
        return 1;
    }
    /* 每一页都切到前台查一遍：属性栏、页内工具条随页变。 */
    QStringList problems;
    QTabWidget *tabs = window->documentTabs();
    for (int i = 0; i < tabs->count(); ++i) {
        tabs->setCurrentIndex(i);
        settle();
        const QStringList found = ui::LayoutAudit::findProblems(window, logicalSize(size));
        for (int k = 0; k < found.size(); ++k) {
            const QString line = QStringLiteral("［%1］%2").arg(tabs->tabText(i), found.at(k));
            if (!problems.contains(line)) {
                problems.append(line);
            }
        }
    }
    closeWindow(window);

    const QString where =
        QStringLiteral("%1x%2 缩放 %3").arg(size.width()).arg(size.height()).arg(qApp->devicePixelRatio());
    if (!problems.isEmpty()) {
        for (int i = 0; i < problems.size(); ++i) {
            printError(where + QStringLiteral("：") + problems.at(i));
        }
        printError(QStringLiteral("版面检查发现 %1 处问题").arg(problems.size()));
        return 1;
    }
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QStringLiteral("arp_studio: 版面检查通过（%1）\n").arg(where);
    return 0;
}

}  // namespace studio
}  // namespace arp
