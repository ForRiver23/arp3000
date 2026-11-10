#include "studio_check.h"

#include "arp/canvas/canvas_scene_data.h"
#include "arp/canvas/picture_page.h"
#include "arp/canvas/scene_editor.h"
#include "arp/studio/config_page.h"
#include "arp/studio/drag_mime.h"
#include "arp/symbols/symbol_kind.h"
#include "arp/studio/param_form.h"
#include "arp/studio/record_buffer.h"
#include "arp/studio/record_grid.h"
#include "arp/studio/record_page.h"
#include "arp/studio/schema.h"
#include "arp/ui/session_publisher.h"
#include "database_pages.h"
#include "studio_app.h"
#include "studio_window.h"
#include "synthetic_fixture.h"
#include "unit_model.h"

#include <QAbstractItemModel>
#include <QApplication>
#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QMenuBar>
#include <QTabWidget>
#include <QTableView>
#include <QTemporaryDir>
#include <QTextStream>
#include <QMenu>
#include <QToolBox>
#include <QUndoStack>

#include <functional>

namespace arp {
namespace studio {

namespace {

int g_failures = 0;
int g_passes = 0;

void expect(bool condition, const QString &what) {
    QTextStream err(stderr);
    err.setCodec("UTF-8");
    if (condition) {
        ++g_passes;
    } else {
        ++g_failures;
        err << QStringLiteral("arp_studio: 自检失败：") << what << QStringLiteral("\n");
    }
}

void settle() {
    for (int i = 0; i < 3; ++i) {
        QCoreApplication::processEvents();
    }
}

bool waitFor(const std::function<bool()> &done, int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

/* 每个页面前缀取一个合成数据里一定有的键。 */
QString sampleKey(const QString &prefix) {
    if (prefix == QLatin1String("db.sys")) {
        return QStringLiteral("db.sys:client");
    }
    if (prefix.startsWith(QLatin1String("seq.tickets")) || prefix == QLatin1String("seq.groups") ||
        prefix.startsWith(QLatin1String("maint."))) {
        return prefix;
    }
    return prefix + QStringLiteral(":1");
}

void checkFrame(StudioWindow *window) {
    expect(window->windowTitle().startsWith(QStringLiteral("组态工具")), QStringLiteral("窗口标题是「组态工具」"));
    const QStringList wanted = QStringList()
                               << QStringLiteral("文件(&F)") << QStringLiteral("编辑(&E)") << QStringLiteral("视图(&V)")
                               << QStringLiteral("插入(&I)") << QStringLiteral("排列(&A)") << QStringLiteral("工具(&T)")
                               << QStringLiteral("检查(&K)") << QStringLiteral("窗口(&W)") << QStringLiteral("帮助(&H)");
    QStringList menus;
    const QList<QAction *> actions = window->menuBar()->actions();
    for (int i = 0; i < actions.size(); ++i) {
        menus.append(actions.at(i)->text());
    }
    expect(menus == wanted, QStringLiteral("菜单顺序：") + menus.join(QLatin1Char(' ')));
    expect(qApp->styleSheet().isEmpty(), QStringLiteral("全程没有样式表"));
    expect(window->sectionCount() >= 3, QStringLiteral("配置导航至少有数据库组态、程序化操作组态、系统维护三个分区"));
    QStringList titles;
    for (int i = 0; i < window->sectionCount(); ++i) {
        titles.append(window->sectionTitle(i));
    }
    expect(titles.contains(QStringLiteral("数据库组态")) && titles.contains(QStringLiteral("系统维护")),
           QStringLiteral("分区标题：") + titles.join(QLatin1Char(' ')));
    expect(titles.indexOf(QStringLiteral("数据库组态")) == 0, QStringLiteral("数据库组态排在第一个"));
    expect(window->messageView()->model()->columnCount() == 5, QStringLiteral("信息输出五列"));
    expect(!window->pageMenuSlot(PageMenu::Insert)->menuAction()->isVisible(),
           QStringLiteral("没有页时「插入」菜单隐藏"));
}

void checkOpenAll(StudioApp *app, StudioWindow *window) {
    const QStringList prefixes = app->registry()->keyPrefixes();
    for (int i = 0; i < prefixes.size(); ++i) {
        const QString key = sampleKey(prefixes.at(i));
        const int before = window->documentTabs()->count();
        ConfigPage *page = window->openPage(key);
        expect(page != nullptr, QStringLiteral("打开 ") + key);
        if (page == nullptr) {
            continue;
        }
        expect(window->documentTabs()->count() == before + 1, QStringLiteral("新开一页：") + key);
        expect(window->openPage(key) == page && window->documentTabs()->count() == before + 1,
               QStringLiteral("再次打开切到已有页签：") + key);
        expect(!page->pageTitle().isEmpty(), QStringLiteral("页有标题：") + key);
        expect(!page->isEditable(), QStringLiteral("未登录时只读：") + key);
        settle();
    }
    expect(window->documentTabs()->count() == prefixes.size(), QStringLiteral("每类页各一个页签"));
}

void checkLoginAndUndo(StudioApp *app, StudioWindow *window) {
    QString error;
    expect(!app->login(QStringLiteral("不存在的用户"), QString(), &error), QStringLiteral("未知用户不能登录"));
    expect(app->login(QStringLiteral("维护"), QString(), &error), QStringLiteral("合成维护用户登录：") + error);
    expect(app->context()->canEdit(), QStringLiteral("维护角色可编辑"));
    RecordPage *unit = qobject_cast<RecordPage *>(window->openPage(QStringLiteral("db.unit:1")));
    expect(unit != nullptr && unit->isEditable(), QStringLiteral("登录后装置页可编辑"));
    if (unit == nullptr) {
        return;
    }
    expect(window->activePageToolBars().size() == 1, QStringLiteral("装置页激活时显示记录工具条"));
    RecordGrid *analog = unit->grids().value(0);
    expect(analog != nullptr && analog->buffer()->table() == QLatin1String("RTANALOG"),
           QStringLiteral("装置页第一张点表是遥测"));
    if (analog == nullptr) {
        return;
    }
    unit->tabs()->setCurrentWidget(analog);
    const int rows = analog->buffer()->count();
    expect(unit->supportsEdit(EditAction::New), QStringLiteral("点表页支持新建行"));
    window->editAction(EditAction::New)->trigger();
    expect(analog->buffer()->count() == rows + 1 && unit->isModified(), QStringLiteral("新建行后页面已修改"));
    expect(window->undoAction()->isEnabled(), QStringLiteral("修改后「撤销」可用"));
    window->undoAction()->trigger();
    expect(analog->buffer()->count() == rows && !unit->isModified(), QStringLiteral("撤销后回到原样"));
    window->redoAction()->trigger();
    expect(analog->buffer()->count() == rows + 1, QStringLiteral("重做恢复新建的行"));

    const int prompts = window->closePromptCount();
    window->setCloseAnswer(CloseAnswer::Cancel);
    expect(!window->closePage(unit) && window->findPage(QStringLiteral("db.unit:1")) == unit,
           QStringLiteral("关闭有修改的页时询问，取消后页还在"));
    expect(window->closePromptCount() == prompts + 1, QStringLiteral("关闭时问过一次"));
    window->setCloseAnswer(CloseAnswer::Discard);
    expect(window->closePage(unit), QStringLiteral("选「不保存」后关闭"));
    settle();
    expect(window->findPage(QStringLiteral("db.unit:1")) == nullptr, QStringLiteral("页已关闭"));
    expect(app->store()->rowCount(QStringLiteral("RTANALOG")) == 3, QStringLiteral("不保存时缓存不变"));
    window->setCloseAnswer(CloseAnswer::Ask);
}

void checkSaveAndLocate(StudioApp *app, StudioWindow *window) {
    RecordPage *system = qobject_cast<RecordPage *>(window->openPage(QStringLiteral("db.sys:system")));
    expect(system != nullptr && !system->forms().isEmpty(), QStringLiteral("系统参数页有表单"));
    if (system == nullptr || system->forms().isEmpty()) {
        return;
    }
    ParamForm *form = system->forms().first();
    QAbstractItemModel *model = form->view()->model();
    int row = -1;
    for (int r = 0; r < model->rowCount(); ++r) {
        if (model->index(r, 0).data(Qt::ToolTipRole).toString() == QLatin1String("PROJECTNAME")) {
            row = r;
        }
    }
    expect(row >= 0, QStringLiteral("系统参数表单有工程名称"));
    if (row < 0) {
        return;
    }
    expect(model->setData(model->index(row, 1), QStringLiteral("合成工程二"), Qt::EditRole),
           QStringLiteral("表单可以改值"));
    expect(system->isModified() && window->saveAction()->isEnabled(), QStringLiteral("改值后可以保存"));
    expect(window->saveCurrent(), QStringLiteral("保存系统参数"));
    const int sys = app->store()->findRow(QStringLiteral("SYSINFOTABLE"), QStringLiteral("ID"), QStringLiteral("1"));
    expect(app->store()->cell(QStringLiteral("SYSINFOTABLE"), sys, QStringLiteral("PROJECTNAME")) ==
               QStringLiteral("合成工程二"),
           QStringLiteral("保存后缓存里是新值"));
    expect(!system->isModified(), QStringLiteral("保存后不再是已修改"));

    /* 不合规的值：保存被拒，问题写到信息输出，双击定位到这一项。 */
    int range = -1;
    for (int r = 0; r < model->rowCount(); ++r) {
        if (model->index(r, 0).data(Qt::ToolTipRole).toString() == QLatin1String("NORMALDAYS")) {
            range = r;
        }
    }
    expect(range >= 0, QStringLiteral("系统参数表单有安全运行天数"));
    if (range >= 0) {
        model->setData(model->index(range, 1), QStringLiteral("不是数字"), Qt::EditRole);
        const int before = app->messages()->rowCount();
        expect(!window->saveCurrent(), QStringLiteral("不合规时保存被拒"));
        expect(app->messages()->rowCount() > before, QStringLiteral("保存被拒的原因写到信息输出"));
        const int last = app->messages()->rowCount() - 1;
        expect(app->messages()->entry(last).objectKey == QStringLiteral("SYSINFOTABLE#NORMALDAYS") ||
                   app->messages()->entry(last - 1).objectKey == QStringLiteral("SYSINFOTABLE#NORMALDAYS"),
               QStringLiteral("信息带出处 SYSINFOTABLE#NORMALDAYS"));
        system->undoStack()->undo();
    }

    window->openPage(QStringLiteral("db.site:1"));
    app->context()->report(MessageLevel::Warning, QStringLiteral("自检"), QStringLiteral("定位到遥测 2"),
                           QStringLiteral("db.unit:1"), QStringLiteral("RTANALOG:2"));
    expect(window->activateMessage(app->messages()->rowCount() - 1), QStringLiteral("信息输出双击打开出处"));
    RecordPage *unit = qobject_cast<RecordPage *>(window->currentPage());
    expect(unit != nullptr && unit->pageKey() == QLatin1String("db.unit:1"), QStringLiteral("切到装置页"));
    if (unit != nullptr) {
        RecordGrid *grid = unit->currentGrid();
        expect(grid != nullptr && grid->buffer()->table() == QLatin1String("RTANALOG") &&
                   grid->currentKey() == QLatin1String("2"),
               QStringLiteral("定位到遥测 2 这一行"));
    }

    const int before = app->messages()->rowCount();
    window->checkAll();
    expect(app->messages()->rowCount() > before, QStringLiteral("检查(K) 的结果写到信息输出"));
}

void checkTemplates(StudioApp *app) {
    QTemporaryDir dir;
    expect(dir.isValid(), QStringLiteral("临时目录"));
    const QString path = dir.filePath(QStringLiteral("model.txt"));
    QString error;
    expect(exportUnitModel(app->context(), QStringLiteral("1"), path, &error), QStringLiteral("导出模板：") + error);
    UnitModelFile file;
    expect(readUnitModelFile(path, &file, &error) && file.points.size() == 4,
           QStringLiteral("读回模板文件有 4 个点：") + error);
    expect(!importUnitModel(app->context(), path, nullptr, &error), QStringLiteral("同名模板导入被拒"));
    QHash<QString, QString> unit;
    unit.insert(QStringLiteral("UNITID"), QStringLiteral("9"));
    unit.insert(QStringLiteral("UNITNAME"), QStringLiteral("合成新装置"));
    const QList<GeneratedPoints> generated = generateUnitPoints(app->store(), file.points, unit);
    int analog = 0;
    int digital = 0;
    int control = 0;
    for (int i = 0; i < generated.size(); ++i) {
        const int count = generated.at(i).rows.size();
        if (generated.at(i).table == QLatin1String("RTANALOG")) {
            analog = count;
        } else if (generated.at(i).table == QLatin1String("RTDIGITAL")) {
            digital = count;
        } else if (generated.at(i).table == QLatin1String("RTCONTROL")) {
            control = count;
        }
    }
    expect(analog == 2 && digital == 1 && control == 1, QStringLiteral("按模板生成 2 遥测 1 遥信 1 遥控"));
}

int elementCount(arp::canvas::PicturePage *page) {
    return page->document()->sceneData().elements().size();
}

QString firstOfKind(arp::canvas::PicturePage *page, qint64 graId) {
    const QList<arp::canvas::CanvasElement> &elements = page->document()->sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        if (elements.at(i).graId == graId) {
            return elements.at(i).id;
        }
    }
    return QString();
}

void checkGraphics(StudioApp *app, StudioWindow *window) {
    arp::canvas::PicturePage *page =
        qobject_cast<arp::canvas::PicturePage *>(window->openPage(QStringLiteral("picture:1")));
    expect(page != nullptr && page->isLoaded(), QStringLiteral("打开合成主接线图"));
    if (page == nullptr) {
        return;
    }
    settle();
    expect(page->isEditable(), QStringLiteral("登录后画面可编辑"));
    expect(window->pageMenuSlot(PageMenu::Insert)->menuAction()->isVisible() &&
               window->pageMenuSlot(PageMenu::Arrange)->menuAction()->isVisible(),
           QStringLiteral("画面页激活时显示「插入」「排列」"));
    expect(window->activePageToolBars().size() == 2, QStringLiteral("画面页有排列、视图两条工具条"));

    const int before = elementCount(page);
    const QString rect = page->insertShape(QStringLiteral("rect"), QPointF(100.0, 100.0));
    settle();
    expect(!rect.isEmpty() && elementCount(page) == before + 1 && page->isModified(), QStringLiteral("插入矩形"));
    window->undoAction()->trigger();
    settle();
    expect(elementCount(page) == before && !page->isModified(), QStringLiteral("撤销插入后回到原样"));

    expect(page->dropData(QLatin1String(kSignalMimeType), signalMimeData(QStringLiteral("RTDIGITAL"), QStringLiteral("1")),
                          QPointF(300.0, 300.0), QString()),
           QStringLiteral("遥信拖到空白处生成状态灯并关联"));
    settle();
    const arp::canvas::CanvasElement lamp = page->document()->sceneData().elements().last();
    const arp::canvas::PointBinding *binding = page->document()->sceneData().bindingForElement(lamp.id);
    expect(lamp.graId == arp::symbols::SymbolKindSignalLamp && binding != nullptr && binding->signalId == 1 &&
               binding->tableKind == arp::canvas::PointTableKind::RtDigital,
           QStringLiteral("新图元是状态灯，关联到遥信 1"));

    const QString breaker = firstOfKind(page, arp::symbols::SymbolKindBreaker);
    expect(!breaker.isEmpty(), QStringLiteral("样例画面里有断路器"));
    const int messages = app->messages()->rowCount();
    expect(!page->dropData(QLatin1String(kSignalMimeType), signalMimeData(QStringLiteral("RTANALOG"), QStringLiteral("1")),
                           QPointF(), breaker),
           QStringLiteral("遥测拖到断路器上被拒绝"));
    expect(app->messages()->rowCount() > messages &&
               app->messages()->entry(app->messages()->rowCount() - 1).level == MessageLevel::Warning,
           QStringLiteral("拒绝的原因写到信息输出"));

    page->dropData(QLatin1String(kSignalMimeType), signalMimeData(QStringLiteral("RTDIGITAL"), QStringLiteral("999")),
                   QPointF(400.0, 300.0), QString());
    settle();
    const QString orphan = page->document()->sceneData().elements().last().id;
    expect(page->checkAssociations(false) > 0, QStringLiteral("关联检查发现问题"));
    window->checkCurrent();
    int located = -1;
    for (int r = app->messages()->rowCount() - 1; r >= 0 && located < 0; --r) {
        if (app->messages()->entry(r).objectKey == orphan) {
            located = r;
        }
    }
    expect(located >= 0, QStringLiteral("点不存在的图元写进信息输出"));
    page->selectElements(QStringList());
    expect(located >= 0 && window->activateMessage(located) && page->selectedElements() == QStringList() << orphan,
           QStringLiteral("双击信息输出选中出问题的图元"));

    page->selectElements(QStringList() << lamp.id);
    const int count = elementCount(page);
    window->editAction(EditAction::Copy)->trigger();
    window->editAction(EditAction::Paste)->trigger();
    settle();
    expect(elementCount(page) == count + 1, QStringLiteral("复制粘贴图元"));
    page->selectElements(QStringList() << lamp.id);
    expect(page->editor()->rotate90(page->selectedElements()), QStringLiteral("旋转 90°"));
    settle();

    page->setPreview(true);
    expect(page->isPreviewing() && !page->supportsEdit(EditAction::Delete), QStringLiteral("运行预览时不能编辑"));
    page->setPreviewValue(true, 1, 1.0);
    page->setPreview(false);
    expect(!page->isPreviewing(), QStringLiteral("关掉运行预览"));

    const QByteArray content = page->document()->sceneData().toQtContent();
    arp::canvas::CanvasSceneData reread;
    QString error;
    expect(reread.loadFromQtContent(content, &error) && reread.elements().size() == elementCount(page),
           QStringLiteral("画面内容（格式 10）读回：") + error);
    expect(window->saveCurrent() && !page->isModified(), QStringLiteral("保存画面"));
    const int saved = elementCount(page);
    window->closePage(page);
    settle();
    arp::canvas::PicturePage *again =
        qobject_cast<arp::canvas::PicturePage *>(window->openPage(QStringLiteral("picture:1")));
    expect(again != nullptr && elementCount(again) == saved, QStringLiteral("关掉再打开，保存的图元都在"));
}

void checkTaskbarSession(StudioApp *app) {
    app->logout();
    const QString channel = QStringLiteral("arp_studio_check_%1_%2")
                                .arg(QCoreApplication::applicationPid())
                                .arg(QDateTime::currentMSecsSinceEpoch() % 100000);
    arp::ui::SessionPublisher publisher;
    QString error;
    expect(publisher.listen(channel, &error), QStringLiteral("会话发布方监听：") + error);
    app->startSessionChannel(channel);
    arp::ui::Session session;
    session.begin(QStringLiteral("维护"), arp::ui::Role::Maintenance);
    publisher.publish(session);
    expect(waitFor([app]() { return app->context()->sessionOrigin() == SessionOrigin::Taskbar; }, 3000),
           QStringLiteral("任务栏登录带进组态工具"));
    publisher.publish(arp::ui::Session());
    expect(waitFor([app]() { return !app->context()->session().isLoggedIn(); }, 3000),
           QStringLiteral("任务栏注销后组态工具只读"));
    publisher.close();
}

}  // namespace

int runStudioCheck() {
    StudioApp app;
    QString error;
    expect(app.loadFixture(&error), QStringLiteral("合成数据：") + error);
    app.registerModules();
    StudioWindow *window = app.createWindow();
    window->setPersistLayout(false);
    window->setAttribute(Qt::WA_DontShowOnScreen, true);
    window->resize(1600, 900);
    window->show();
    settle();

    checkFrame(window);
    checkOpenAll(&app, window);
    checkLoginAndUndo(&app, window);
    checkSaveAndLocate(&app, window);
    checkGraphics(&app, window);
    checkTemplates(&app);
    checkTaskbarSession(&app);

    window->setCloseAnswer(CloseAnswer::Discard);
    window->close();
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QStringLiteral("arp_studio --check: %1 项通过，%2 项失败\n").arg(g_passes).arg(g_failures);
    return g_failures == 0 ? 0 : 1;
}

}  // namespace studio
}  // namespace arp
