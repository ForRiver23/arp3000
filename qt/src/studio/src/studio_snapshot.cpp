#include "arp/studio/studio_snapshot.h"

#include "arp/studio/studio_app.h"
#include "arp/studio/studio_window.h"
#include "arp/ui/layout_audit.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QItemSelectionModel>
#include <QList>
#include <QPixmap>
#include <QTableView>
#include <QRect>
#include <QTabWidget>
#include <QToolBox>

namespace arp {
namespace studio {

namespace {

QString pageFile(const QString &file, int index) {
    const QFileInfo info(file);
    return QDir(info.absolutePath())
        .filePath(info.completeBaseName() + QStringLiteral("-page-%1.png").arg(index));
}

}  // namespace

void settleEvents() {
    for (int i = 0; i < 5; ++i) {
        QCoreApplication::processEvents();
    }
}

QSize snapLogicalSize(const QSize &physical) {
    const qreal ratio = qApp->devicePixelRatio();
    return QSize(qRound(physical.width() / ratio), qRound(physical.height() / ratio));
}

StudioWindow *openSampleWindow(StudioApp *app, const QSize &physical, const QStringList &keys,
                               const QString &section, QString *error) {
    if (!app->loadFixture(error)) {
        return nullptr;
    }
    app->registerModules();
    StudioWindow *window = app->createWindow();
    window->setPersistLayout(false);
    window->setAttribute(Qt::WA_DontShowOnScreen, true);
    const QRect logical(QPoint(0, 0), snapLogicalSize(physical));
    window->adaptToScreen(logical.size());
    window->setGeometry(logical);
    window->show();
    window->setGeometry(logical);
    app->login(QStringLiteral("维护"), QString(), error);
    for (int i = 0; i < keys.size(); ++i) {
        if (app->registry()->canCreate(keys.at(i))) {
            window->openPage(keys.at(i));
        }
    }
    for (int i = 0; i < window->sectionCount() && !section.isEmpty(); ++i) {
        if (window->sectionTitle(i) == section) {
            window->navigator()->setCurrentIndex(i);
        }
    }
    settleEvents();
    /* 页都开好后再按屏幕收拢一次：有的页（如画面页）的最小尺寸比空外框大。 */
    window->adaptToScreen(logical.size());
    settleEvents();
    window->setGeometry(logical);
    settleEvents();
    return window;
}

bool saveWindowSnaps(StudioWindow *window, const QString &file, QString *error) {
    if (!window->grab().save(file, "PNG")) {
        *error = QStringLiteral("无法写入截图 ") + file;
        return false;
    }
    QTabWidget *tabs = window->documentTabs();
    for (int i = 0; i < tabs->count(); ++i) {
        tabs->setCurrentIndex(i);
        // 页里有选中格的表格时把焦点给它，截图里看得到当前格的样子。
        const QList<QTableView *> views = tabs->widget(i)->findChildren<QTableView *>();
        for (int v = 0; v < views.size(); ++v) {
            if (views.at(v)->isVisible() && views.at(v)->selectionModel() != nullptr &&
                views.at(v)->selectionModel()->hasSelection()) {
                // 窗口不上屏，平台不会把它设成活动窗口，焦点就落不到表格上：截图时直接设。
                QApplication::setActiveWindow(window);
                views.at(v)->setFocus();
                break;
            }
        }
        settleEvents();
        if (!window->grab().save(pageFile(file, i + 1), "PNG")) {
            *error = QStringLiteral("无法写入截图 ") + pageFile(file, i + 1);
            return false;
        }
    }
    return true;
}

QStringList auditWindowPages(StudioWindow *window, const QSize &physical) {
    QStringList problems;
    QTabWidget *tabs = window->documentTabs();
    for (int i = 0; i < tabs->count(); ++i) {
        tabs->setCurrentIndex(i);
        settleEvents();
        const QStringList found =
            arp::ui::LayoutAudit::findProblems(window, snapLogicalSize(physical));
        for (int k = 0; k < found.size(); ++k) {
            const QString line = QStringLiteral("［%1］%2").arg(tabs->tabText(i), found.at(k));
            if (!problems.contains(line)) {
                problems.append(line);
            }
        }
    }
    return problems;
}

void closeSampleWindow(StudioWindow *window) {
    window->setCloseAnswer(CloseAnswer::Discard);
    window->close();
}

}  // namespace studio
}  // namespace arp
