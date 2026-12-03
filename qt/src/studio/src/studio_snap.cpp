#include "studio_snap.h"

#include "arp/canvas/canvas_document.h"
#include "arp/canvas/picture_page.h"
#include "arp/studio/config_page.h"
#include "arp/symbols/symbol_kind.h"
#include "arp/studio/studio_snapshot.h"
#include "arp/ui/layout_audit.h"
#include "arp/studio/studio_app.h"
#include "studio_modules.h"
#include "arp/studio/studio_window.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDialog>
#include <QPair>
#include <QDir>
#include <QFileInfo>
#include <QItemSelection>
#include <QItemSelectionModel>
#include <QPixmap>
#include <QTabWidget>
#include <QTableView>
#include <QTextStream>
#include <QToolBox>

#include <functional>

namespace arp {
namespace studio {

namespace {

void settle() { settleEvents(); }

void printError(const QString &text) {
    QTextStream err(stderr);
    err.setCodec("UTF-8");
    err << QStringLiteral("arp_studio: ") << text << QStringLiteral("\n");
}

QSize logicalSize(const QSize &size) { return snapLogicalSize(size); }

/* 截图里看得出表格的选中效果：网络配置整行选中第二行，间隔配置 Ctrl 选中 PT 变比一列的三格。 */
void selectSampleCells(StudioWindow *window) {
    ConfigPage *network = window->findPage(QStringLiteral("db.network"));
    QTableView *nodes =
        network != nullptr ? network->findChild<QTableView *>(QStringLiteral("grid.RTNODEINFO"))
                           : nullptr;
    if (nodes != nullptr && nodes->model()->rowCount() > 1) {
        nodes->selectRow(1);
    }
    ConfigPage *bays = window->findPage(QStringLiteral("db.bays:1"));
    QTableView *bayView =
        bays != nullptr ? bays->findChild<QTableView *>(QStringLiteral("grid.CFGBAY")) : nullptr;
    if (bayView != nullptr && bayView->model()->rowCount() > 3) {
        QAbstractItemModel *model = bayView->model();
        bayView->setCurrentIndex(model->index(1, 2));
        QItemSelection cells(model->index(1, 2), model->index(3, 2));
        bayView->selectionModel()->select(cells, QItemSelectionModel::ClearAndSelect);
    }
}

/* 每类页开一个代表页。画面编辑页最后打开，整窗停在它上面，导航也切到图形组态。 */
StudioWindow *openSamplePages(StudioApp *app, const QSize &size, QString *error) {
    const QStringList keys = QStringList()
                             << QStringLiteral("db.unit:1") << QStringLiteral("db.bays:1")
                             << QStringLiteral("db.sites") << QStringLiteral("db.units:1")
                             << QStringLiteral("db.sys:client") << QStringLiteral("db.network")
                             << QStringLiteral("seq.ticket:1") << QStringLiteral("agvc.object:1")
                             << QStringLiteral("comm.node:10")
                             << QStringLiteral("comm.port:1") << QStringLiteral("picture:1");
    StudioWindow *window = openSampleWindow(app, size, keys, QStringLiteral("图形组态"), error);
    if (window != nullptr) {
        selectSampleCells(window);
    }
    return window;
}

/* 画面页上几种图元的属性窗、断路器名称的文字属性窗和画面属性窗：断路器（设备）、遥测文本框
 * （数值量）、信号灯、实时曲线，逐个打开，交给 visit 截图或查版面，然后关掉。 */
void visitSampleDialogs(StudioWindow *window,
                        const std::function<void(const QString &, QDialog *)> &visit) {
    arp::canvas::PicturePage *page =
        qobject_cast<arp::canvas::PicturePage *>(window->findPage(QStringLiteral("picture:1")));
    if (page == nullptr) {
        return;
    }
    window->documentTabs()->setCurrentWidget(page);
    settle();
    QString breaker;
    const QList<arp::canvas::CanvasElement> &elements = page->document()->sceneData().elements();
    for (int i = 0; i < elements.size() && breaker.isEmpty(); ++i) {
        if (elements.at(i).graId == arp::symbols::SymbolKindBreaker) {
            breaker = elements.at(i).id;
        }
    }
    const QString analog = page->insertShape(QStringLiteral("analog"), QPointF(200.0, 120.0));
    const QString lamp =
        page->insertSymbol(arp::symbols::SymbolKindSignalLamp, QString(), QPointF(260.0, 120.0));
    const QString chart = page->insertSymbol(arp::symbols::SymbolKindRealtimeCurve, QString(),
                                             QPointF(600.0, 400.0));
    settle();
    const QPair<QString, QString> targets[] = {
        qMakePair(QStringLiteral("device"), breaker), qMakePair(QStringLiteral("analog"), analog),
        qMakePair(QStringLiteral("lamp"), lamp), qMakePair(QStringLiteral("chart"), chart)};
    for (size_t i = 0; i < sizeof(targets) / sizeof(targets[0]); ++i) {
        if (targets[i].second.isEmpty() || !page->showElementProperties(targets[i].second)) {
            continue;
        }
        settle();
        QDialog *dialog = page->findChild<QDialog *>(QStringLiteral("element.dialog"));
        if (dialog != nullptr) {
            visit(targets[i].first, dialog);
            dialog->reject();
            settle();
        }
    }
    // 断路器名称的文字属性窗。
    if (!breaker.isEmpty() && page->showLabelProperties(breaker)) {
        settle();
        QDialog *dialog = page->findChild<QDialog *>(QStringLiteral("label.dialog"));
        if (dialog != nullptr) {
            visit(QStringLiteral("label"), dialog);
            dialog->reject();
            settle();
        }
    }
    page->showPictureProperties();
    settle();
    QDialog *props = page->findChild<QDialog *>(QStringLiteral("picture.propsDialog"));
    if (props != nullptr) {
        visit(QStringLiteral("picture"), props);
        props->reject();
        settle();
    }
}

void closeWindow(StudioWindow *window) { closeSampleWindow(window); }

}  // namespace

int runStudioSnap(const QString &file, const QSize &size) {
    StudioApp app(studioProduct());
    QString error;
    StudioWindow *window = openSamplePages(&app, size, &error);
    if (window == nullptr) {
        printError(error);
        return 1;
    }
    if (!saveWindowSnaps(window, file, &error)) {
        printError(error);
        return 1;
    }
    // 属性窗另存 <文件>-dialog-<名字>.png。
    const QFileInfo info(file);
    bool saved = true;
    visitSampleDialogs(window, [&](const QString &name, QDialog *dialog) {
        const QString path =
            QDir(info.absolutePath())
                .filePath(info.completeBaseName() + QStringLiteral("-dialog-%1.png").arg(name));
        if (dialog->property("fullSize").isValid()) {
            dialog->resize(dialog->property("fullSize").toSize());
            settle();
        }
        if (!dialog->grab().save(path, "PNG")) {
            printError(QStringLiteral("无法写入截图 ") + path);
            saved = false;
        }
        // 有几个页签的属性窗，每个页签另存 <文件>-dialog-<名字>-<序号>.png。
        QTabWidget *pages = dialog->findChild<QTabWidget *>(QStringLiteral("element.tabs"));
        for (int i = 1; pages != nullptr && i < pages->count(); ++i) {
            pages->setCurrentIndex(i);
            settle();
            const QString tabPath =
                QDir(info.absolutePath())
                    .filePath(info.completeBaseName() +
                              QStringLiteral("-dialog-%1-%2.png").arg(name).arg(i + 1));
            if (!dialog->grab().save(tabPath, "PNG")) {
                printError(QStringLiteral("无法写入截图 ") + tabPath);
                saved = false;
            }
        }
    });
    if (!saved) {
        return 1;
    }
    closeWindow(window);
    return 0;
}

int runStudioLayoutCheck(const QSize &size) {
    StudioApp app(studioProduct());
    QString error;
    StudioWindow *window = openSamplePages(&app, size, &error);
    if (window == nullptr) {
        printError(error);
        return 1;
    }
    QStringList problems = auditWindowPages(window, size);
    // 属性窗也查：文字放得下、不超出屏幕。LayoutAudit 跳过看不见的控件，所以每个页签切过去
    // 排好版再查一遍（颜色决策、背景决策页不在当前页签时从来没被查过）。
    visitSampleDialogs(window, [&](const QString &name, QDialog *dialog) {
        QTabWidget *pages = dialog->findChild<QTabWidget *>(QStringLiteral("element.tabs"));
        const int count = pages != nullptr ? pages->count() : 1;
        for (int i = 0; i < count; ++i) {
            if (pages != nullptr) {
                pages->setCurrentIndex(i);
                settle();
            }
            const QString where =
                pages != nullptr ? QStringLiteral("%1 属性窗「%2」页").arg(name, pages->tabText(i))
                                 : QStringLiteral("%1 属性窗").arg(name);
            const QStringList found = ui::LayoutAudit::findProblems(dialog, logicalSize(size));
            for (int k = 0; k < found.size(); ++k) {
                problems.append(QStringLiteral("［%1］%2").arg(where, found.at(k)));
            }
        }
    });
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
