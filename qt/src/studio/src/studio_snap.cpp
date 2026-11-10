#include "studio_snap.h"

#include "arp/studio/config_page.h"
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

}  // namespace

int runStudioSnap(const QString &file, const QSize &size) {
    StudioApp app;
    QString error;
    if (!app.loadFixture(&error)) {
        printError(error);
        return 1;
    }
    app.registerModules();
    StudioWindow *window = app.createWindow();
    window->setPersistLayout(false);
    window->setAttribute(Qt::WA_DontShowOnScreen, true);
    /* size 是屏幕的物理像素；逻辑尺寸要除以设备像素比，截出的图才正好是 size（同 arp_client）。 */
    const qreal ratio = qApp->devicePixelRatio();
    const QRect logical(0, 0, qRound(size.width() / ratio), qRound(size.height() / ratio));
    window->adaptToScreen(logical.size());
    window->setGeometry(logical);
    window->show();
    window->setGeometry(logical);
    app.login(QStringLiteral("维护"), QString(), &error);

    /* 每类页开一个代表页：画面编辑页最后打开，整窗截图停在它上面，导航也切到图形组态。 */
    const QStringList keys = QStringList()
                             << QStringLiteral("db.unit:1") << QStringLiteral("db.sys:client")
                             << QStringLiteral("maint.users") << QStringLiteral("seq.ticket:1")
                             << QStringLiteral("comm.node:1") << QStringLiteral("picture:1");
    for (int i = 0; i < keys.size(); ++i) {
        if (app.registry()->canCreate(keys.at(i))) {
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
    window->setCloseAnswer(CloseAnswer::Discard);
    window->close();
    return 0;
}

}  // namespace studio
}  // namespace arp
