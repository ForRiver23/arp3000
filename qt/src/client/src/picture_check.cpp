#include "picture_check.h"

#include "sld_view.h"
#include "task_bar.h"

#include "arp/canvas/canvas_document.h"
#include "arp/canvas/canvas_scene_data.h"
#include "arp/canvas/chart_style.h"
#include "arp/canvas/mock_canvas_data.h"
#include "arp/canvas/picture_store.h"
#include "arp/canvas/sld_binding.h"
#include "arp/canvas/wiring_scene.h"
#include "arp/db/database.h"
#include "arp/hisstore/relational_backend.h"
#include "arp/history/event_query.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/symbols/symbol_kind.h"

#include <QAction>
#include <QApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QMenu>
#include <QMouseEvent>
#include <QSize>
#include <QStringList>
#include <QTemporaryDir>
#include <QTextStream>
#include <QThread>

#include <cmath>

namespace arp {
namespace client {

namespace {

int g_checks = 0;
QStringList g_failures;

void expect(bool ok, const QString &what)
{
    ++g_checks;
    if (!ok) {
        g_failures << what;
    }
}

bool openDatabase(const QString &driver, const QString &schema, const QString &dir,
                  const QString &name, arp::db::Database *db, QString *error)
{
    const QString ini = dir + QStringLiteral("/") + name + QStringLiteral(".ini");
    QFile file(ini);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *error = QStringLiteral("无法写入临时配置");
        return false;
    }
    file.write(QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                   .arg(driver, dir + QStringLiteral("/") + name + QStringLiteral(".sqlite"))
                   .toUtf8());
    file.close();
    int statements = 0;
    return db->loadFromIni(ini, error) && db->open(error)
           && db->execScript(schema, &statements, error);
}

/* 画面上加一个跳转按钮（基本图形 button），指向 target。 */
QString addJumpButton(arp::canvas::CanvasDocument *document, const QString &id, qint64 target,
                      qreal x, qreal y)
{
    arp::canvas::CanvasElement button;
    button.id = id;
    button.kind = QLatin1String(arp::canvas::kShapeKindPrefix) + QStringLiteral("button");
    button.label = QStringLiteral("跳转");
    button.x = x;
    button.y = y;
    button.width = 120.0;
    button.height = 32.0;
    button.style.targetPicId = target;
    document->sceneData().elements().append(button);
    return id;
}

bool insertPicture(arp::db::Database *db, qint64 picId, const QString &fileName,
                   const QString &name, const arp::canvas::CanvasDocument *document, QString *error)
{
    QList<DbParam> params;
    params << DbParam::integerParam(picId) << DbParam::text(fileName)
           << DbParam::text(QStringLiteral("2026-11-17 00:00:00"));
    if (document != nullptr) {
        arp::canvas::CanvasDocument copy = *document;
        copy.syncQtContentFromScene();
        params << DbParam::bytes(copy.picFile().qtContent);
    } else {
        params << DbParam::nullParam();
    }
    if (!db->execParams(
            QStringLiteral(
                "INSERT INTO PICFILEINFO (PICID, PICFILENAME, LASTSAVETIME, SITEID, PICTYPE, "
                "QTCONTENT) VALUES (?, ?, ?, 1, 0, ?)"),
            params, error)) {
        return false;
    }
    QList<DbParam> scene;
    scene << DbParam::integerParam(picId) << DbParam::text(name);
    return db->execParams(
        QStringLiteral("INSERT INTO SCENEFILEINFO (PICID, PICNAME, SITEID) VALUES (?, ?, 1)"),
        scene, error);
}

bool insertSign(arp::db::Database *db, qint64 localId, const QString &picName, const QString &text,
                QString *error)
{
    QList<DbParam> params;
    params << DbParam::integerParam(localId) << DbParam::text(picName) << DbParam::text(text);
    return db->execParams(
        QStringLiteral(
            "INSERT INTO SIGNDATA (LOCALID, PICNAME, SIGNTYPE, POINTX, POINTY, TEXTNAME, "
            "NOACTIVE) VALUES (?, ?, 1, 100, 100, ?, 0)"),
        params, error);
}

void click(SldView *sld, const QPoint &viewPos)
{
    const QPoint global = sld->canvasViewport()->mapToGlobal(viewPos);
    QMouseEvent press(QEvent::MouseButtonPress, viewPos, global, Qt::LeftButton, Qt::LeftButton,
                      Qt::NoModifier);
    QApplication::sendEvent(sld->canvasViewport(), &press);
    QMouseEvent release(QEvent::MouseButtonRelease, viewPos, global, Qt::LeftButton, Qt::NoButton,
                        Qt::NoModifier);
    QApplication::sendEvent(sld->canvasViewport(), &release);
    QApplication::processEvents();
}

QAction *menuAction(TaskBar *bar, const QString &name) { return bar->findChild<QAction *>(name); }

/* 三幅画面：1 号样例接线图加一个跳转到 2 号的按钮；2 号小画面加一个跳回 1 号的按钮、两条挂牌；
 * 3 号只有清单行，没有在组态工具里存过。 */
bool fillPictures(arp::db::Database *db, QString *error)
{
    arp::canvas::CanvasDocument first;
    arp::canvas::MockCanvasData::fillSampleDocument(&first);
    addJumpButton(&first, QStringLiteral("jump.to2"), 2, 40.0, 40.0);
    arp::canvas::CanvasDocument second;
    addJumpButton(&second, QStringLiteral("jump.to1"), 1, 200.0, 200.0);
    addJumpButton(&second, QStringLiteral("jump.none"), 0, 400.0, 200.0);
    return insertPicture(db, 1, QStringLiteral("main.pic"), QStringLiteral("主接线图"), &first,
                         error)
           && insertPicture(db, 2, QStringLiteral("second.pic"), QStringLiteral("二号画面"),
                            &second, error)
           && insertPicture(db, 3, QStringLiteral("draft.pic"), QStringLiteral("未存过的画面"),
                            nullptr, error)
           && insertSign(db, 1, QStringLiteral("second.pic"), QStringLiteral("检修"), error)
           && insertSign(db, 2, QStringLiteral("second.pic"), QStringLiteral("接地"), error)
           && insertSign(db, 3, QStringLiteral("main.pic"), QStringLiteral("停用"), error);
}

void checkNavigation(arp::db::Database *db, const QString &settings)
{
    TaskBar bar;
    bar.setPictureSettingsPath(settings);
    bar.placeForSnap(QSize(1920, 1080));
    QString error;
    arp::canvas::RuntimeCatalog catalog;
    const bool attached = bar.attachPictures(db, 0, &catalog, &error);
    expect(attached, QStringLiteral("装入运行画面失败：") + error);
    if (!attached) {
        return;
    }
    bar.showAll();
    QApplication::processEvents();
    SldView *sld = bar.sldView();
    expect(bar.currentPicture() == 1, QStringLiteral("起始画面不是编号最小、存过的 1 号"));
    expect(sld->emptyNotice().isEmpty() && sld->itemCount() > 0,
           QStringLiteral("1 号画面没有画出来"));
    expect(catalog.tagMarks.size() == 1, QStringLiteral("起始画面的挂牌不是 1 号画面的那一条"));
    expect(bar.pictures().size() == 3, QStringLiteral("画面清单不是三幅"));

    QAction *second = menuAction(&bar, QStringLiteral("menu.picture.2"));
    QAction *draft = menuAction(&bar, QStringLiteral("menu.picture.3"));
    QAction *first = menuAction(&bar, QStringLiteral("menu.picture.1"));
    expect(second != nullptr && draft != nullptr && first != nullptr,
           QStringLiteral("开始菜单「画面」里没有三幅画面"));
    if (draft != nullptr && first != nullptr) {
        expect(!draft->isEnabled() && first->isChecked(),
               QStringLiteral("没存过的画面没灰，或当前画面没打勾"));
    }

    // 点 1 号画面上的跳转按钮，换到 2 号。
    const QPoint jump = sld->viewPosOf(QStringLiteral("jump.to2"));
    expect(jump.x() >= 0, QStringLiteral("1 号画面上找不到跳转按钮"));
    if (jump.x() >= 0) {
        click(sld, jump);
    }
    expect(bar.currentPicture() == 2, QStringLiteral("点跳转按钮没有换到 2 号画面"));
    expect(sld->document().sceneData().elements().size() == 2,
           QStringLiteral("换画面后显示的不是 2 号画面的内容"));

    // 目标为 0 的按钮不跳。
    const QPoint none = sld->viewPosOf(QStringLiteral("jump.none"));
    if (none.x() >= 0) {
        click(sld, none);
    }
    expect(bar.currentPicture() == 2, QStringLiteral("没有目标的按钮也换了画面"));

    // 空白处右键「返回上一幅画面」回到 1 号。
    QMenu *blank = sld->buildContextMenu(QString(), sld);
    QAction *back =
        blank != nullptr ? blank->findChild<QAction *>(QStringLiteral("sld.back")) : nullptr;
    expect(back != nullptr, QStringLiteral("空白处右键没有「返回上一幅画面」"));
    if (back != nullptr) {
        back->trigger();
    }
    delete blank;
    expect(bar.currentPicture() == 1, QStringLiteral("「返回上一幅画面」没有回到 1 号"));
    expect(!bar.backPicture(), QStringLiteral("回到起点后还能再返回"));

    // 开始菜单直接选 2 号；选没存过的 3 号时画面区提示没存过。
    if (second != nullptr) {
        menuAction(&bar, QStringLiteral("menu.picture.2"))->trigger();
    }
    expect(bar.currentPicture() == 2, QStringLiteral("开始菜单选 2 号没有换过去"));
    expect(
        bar.showPicture(3) && sld->emptyNotice().contains(QStringLiteral("没有在组态工具里保存过")),
        QStringLiteral("没存过的画面没有提示：") + sld->emptyNotice());
    expect(!bar.showPicture(99), QStringLiteral("不存在的画面也换过去了"));
    expect(bar.currentPicture() == 3, QStringLiteral("换不存在的画面失败后当前画面变了"));
    bar.showPicture(2);
}

/* 本机记住上一次的画面：上面最后停在 2 号，再起一个任务栏、不给起始画面时打开 2 号；
 * 给了起始画面时用给的。 */
void checkRemember(arp::db::Database *db, const QString &settings)
{
    QString error;
    arp::canvas::RuntimeCatalog catalog;
    TaskBar remembered;
    remembered.setPictureSettingsPath(settings);
    expect(remembered.attachPictures(db, 0, &catalog, &error) && remembered.currentPicture() == 2,
           QStringLiteral("没有打开本机记住的上一次画面（2 号）"));
    expect(catalog.tagMarks.size() == 2, QStringLiteral("2 号画面的挂牌不是两条"));
    TaskBar given;
    given.setPictureSettingsPath(settings);
    expect(given.attachPictures(db, 1, &catalog, &error) && given.currentPicture() == 1,
           QStringLiteral("给了起始画面 1 号却没打开它"));
}

/* 库里没有画面：画面区提示先在组态工具里画，不退回样例画面。 */
void checkEmptyDatabase(const QString &driver, const QString &schema, const QString &dir)
{
    arp::db::Database empty;
    QString error;
    if (!openDatabase(driver, schema, dir, QStringLiteral("empty"), &empty, &error)) {
        expect(false, QStringLiteral("建不了空库：") + error);
        return;
    }
    TaskBar bar;
    bar.setPictureSettingsPath(QString());
    arp::canvas::RuntimeCatalog catalog;
    expect(bar.attachPictures(&empty, 0, &catalog, &error),
           QStringLiteral("空库装入失败：") + error);
    expect(bar.currentPicture() == 0
               && bar.sldView()->emptyNotice().contains(QStringLiteral("还没有画面")),
           QStringLiteral("库里没有画面时没有提示：") + bar.sldView()->emptyNotice());
    expect(bar.sldView()->itemCount() == 0, QStringLiteral("库里没有画面时还画着样例画面"));
}

/* 按统一入口的写法记一个版本：CFGMODIFYINDEXLOG 一行，RTMODIFYONLINE 每张表一行。 */
bool recordVersion(arp::db::Database *db, qint64 version, const QStringList &tables, QString *error)
{
    QList<DbParam> index;
    index << DbParam::integerParam(version) << DbParam::integerParam(version);
    if (!db->execParams(QStringLiteral("INSERT INTO CFGMODIFYINDEXLOG (ID, INDEXID, MODIFYTIME, "
                                       "SAVEHISTORY, MODIFYUSER, SAVEUSER, INDEXTYPE) VALUES "
                                       "(?, ?, '2026-11-17 10:00:00', 1, 'check', 'check', 2)"),
                        index, error)) {
        return false;
    }
    for (int i = 0; i < tables.size(); ++i) {
        QList<DbParam> row;
        row << DbParam::integerParam(version * 100 + i) << DbParam::text(tables.at(i))
            << DbParam::integerParam(version);
        if (!db->execParams(QStringLiteral("INSERT INTO RTMODIFYONLINE (ID, TABLETYPE, TABLENAME, "
                                           "RECORDID, MODIFYTIME, UPDATEDBVERSION, MODIFYTYPE, "
                                           "DBTYPE) VALUES (?, 0, ?, 0, '2026-11-17 10:00:00', ?, "
                                           "2, 0)"),
                            row, error)) {
            return false;
        }
    }
    return true;
}

/* 在线改了配置后运行中重装：实时库段头（进程内实时库）的配置版本变了才看；改的表人机不用时不重装；
 * 改了画面（1 号画面多一个按钮、多一条挂牌、多一幅 4 号画面）时重载，仍停在 1 号画面。 */
void checkReload(arp::db::Database *db)
{
    arp::rtdb::RtdbMng &rtdb = arp::rtdb::RtdbMng::instance();
    arp::rtdb::Capacity capacity;
    capacity.analogPoints = 4;
    capacity.digitalPoints = 4;
    expect(rtdb.open(capacity) == arp::rtdb::kOk, QStringLiteral("建不了进程内实时库"));
    rtdb.publishConfigVersion(0);
    TaskBar bar;
    bar.setPictureSettingsPath(QString());
    bar.placeForSnap(QSize(1920, 1080));
    QString error;
    arp::canvas::RuntimeCatalog catalog;
    expect(bar.attachPictures(db, 1, &catalog, &error) && bar.currentPicture() == 1,
           QStringLiteral("重装自检装不进 1 号画面：") + error);
    const int elements = bar.sldView()->document().sceneData().elements().size();
    expect(!bar.pollConfiguration(), QStringLiteral("配置没改也重装了"));

    expect(recordVersion(db, 1, QStringList() << QStringLiteral("CFGWFRULE"), &error),
           QStringLiteral("记不了版本 1：") + error);
    rtdb.publishConfigVersion(1);
    expect(!bar.pollConfiguration() && bar.configReloads() == 0,
           QStringLiteral("改的表人机不用，也重装了"));

    arp::canvas::CanvasDocument changed;
    arp::canvas::MockCanvasData::fillSampleDocument(&changed);
    addJumpButton(&changed, QStringLiteral("jump.to2"), 2, 40.0, 40.0);
    addJumpButton(&changed, QStringLiteral("jump.extra"), 2, 120.0, 40.0);
    changed.syncQtContentFromScene();
    QList<DbParam> content;
    content << DbParam::bytes(changed.picFile().qtContent);
    const bool written =
        db->execParams(QStringLiteral("UPDATE PICFILEINFO SET QTCONTENT = ? WHERE PICID = 1"),
                       content, &error)
        && insertSign(db, 4, QStringLiteral("main.pic"), QStringLiteral("检修"), &error)
        && insertPicture(db, 4, QStringLiteral("new.pic"), QStringLiteral("新画面"), &changed,
                         &error)
        && recordVersion(db, 2,
                         QStringList() << QStringLiteral("PICFILEINFO")
                                       << QStringLiteral("SCENEFILEINFO")
                                       << QStringLiteral("SIGNDATA"),
                         &error);
    expect(written, QStringLiteral("改不了画面：") + error);
    // 实时数据窗口开过又藏起来：重装时不马上重读它的点表，打开时补读。
    expect(bar.openRealtime(), QStringLiteral("打不开实时数据窗口"));
    QWidget *realtime = bar.findChild<QWidget *>(QStringLiteral("realtime.window"));
    if (realtime != nullptr) {
        realtime->hide();
    }
    rtdb.publishConfigVersion(2);
    expect(bar.pollConfiguration() && bar.configReloads() == 1,
           QStringLiteral("改了画面没有重装"));
    expect(realtime != nullptr && bar.realtimeReloadPending(),
           QStringLiteral("实时数据窗口藏着时重装就重读了点表，应等打开时再读"));
    expect(bar.openRealtime() && !bar.realtimeReloadPending(),
           QStringLiteral("打开实时数据窗口时没有补读点表"));
    if (realtime != nullptr) {
        realtime->hide();
    }
    expect(bar.currentPicture() == 1, QStringLiteral("重装后换了画面"));
    expect(bar.sldView()->document().sceneData().elements().size() == elements + 1,
           QStringLiteral("重装后 1 号画面没有多出新按钮"));
    expect(bar.runtimeCatalog().tagMarks.size() == 2,
           QStringLiteral("重装后 1 号画面的挂牌不是两条"));
    expect(bar.pictures().size() == 4 && menuAction(&bar, QStringLiteral("menu.picture.4")) != nullptr,
           QStringLiteral("重装后画面清单里没有新画面"));
    expect(bar.messageText().contains(QStringLiteral("已按最新配置更新")),
           QStringLiteral("重装后信息区没有说明：") + bar.messageText());
    expect(!bar.pollConfiguration(), QStringLiteral("重装后同一版本又重装了一次"));

    // 记录级增量重装：只改 1 号厂站名并记 RECORDID=1，原地修补运行目录，不重载画面。
    const bool incWritten =
        db->exec(QStringLiteral("INSERT OR REPLACE INTO CFGSITE (SITEID, SITENAME, SITETYPE) "
                                "VALUES (1, '增量改名站', 1)"),
                 &error)
        && db->exec(QStringLiteral("INSERT INTO CFGMODIFYINDEXLOG (ID, INDEXID, MODIFYTIME, "
                                   "SAVEHISTORY, MODIFYUSER, SAVEUSER, INDEXTYPE) VALUES "
                                   "(3, 3, '2026-11-17 10:01:00', 1, 'check', 'check', 2)"),
                    &error)
        && db->exec(QStringLiteral("INSERT INTO RTMODIFYONLINE (ID, TABLETYPE, TABLENAME, "
                                   "RECORDID, MODIFYTIME, UPDATEDBVERSION, MODIFYTYPE, DBTYPE) "
                                   "VALUES (301, 0, 'CFGSITE', 1, '2026-11-17 10:01:00', 3, 2, 0)"),
                    &error);
    expect(incWritten, QStringLiteral("写记录级增量改动失败：") + error);
    rtdb.publishConfigVersion(3);
    expect(bar.pollConfiguration() && bar.configReloads() == 2,
           QStringLiteral("记录级增量重装没有触发"));
    expect(bar.runtimeCatalog().siteNames.value(1) == QStringLiteral("增量改名站"),
           QStringLiteral("记录级增量重装未更新厂站名：")
               + bar.runtimeCatalog().siteNames.value(1));
    expect(realtime != nullptr && bar.realtimeReloadPending(),
           QStringLiteral("记录级增量改厂站后藏着的实时数据窗口应标记待重读"));

    // 后台线程全量异步重装（pollConfigurationAsync）：新增 6 号画面，GUI 线程不阻塞并原子切换。
    const bool asyncWritten =
        insertPicture(db, 6, QStringLiteral("async.pic"), QStringLiteral("后台画面"), &changed,
                      &error)
        && recordVersion(db, 4, QStringList() << QStringLiteral("PICFILEINFO"), &error);
    expect(asyncWritten, QStringLiteral("写后台异步重装改动失败：") + error);
    rtdb.publishConfigVersion(4);
    expect(bar.pollConfigurationAsync(), QStringLiteral("后台异步重装未能启动"));
    QElapsedTimer waitClock;
    waitClock.start();
    while (bar.isConfigReloading() && waitClock.elapsed() < 10000) {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(5);
    }
    QApplication::processEvents(QEventLoop::AllEvents, 20);
    expect(!bar.isConfigReloading() && bar.configReloads() == 3 && bar.pictures().size() == 5
               && menuAction(&bar, QStringLiteral("menu.picture.6")) != nullptr,
           QStringLiteral("后台异步重装未原子更新画面清单（reloads=%1, pics=%2）")
               .arg(bar.configReloads())
               .arg(bar.pictures().size()));
    rtdb.close();
}

/* 历史查询双击操作记录（遥控号）：当前画面没有关联这个遥控的图元时，到别的画面里找，切过去再框出来。 */
void checkLocateOtherPicture(arp::db::Database *db)
{
    arp::canvas::CanvasDocument far;
    arp::canvas::CanvasSceneData &scene = far.sceneData();
    scene.ensureDefaultLayers();
    arp::canvas::CanvasElement button;
    button.id = QStringLiteral("far.control");
    button.layerId = scene.layers().first().id;
    button.graId = arp::symbols::SymbolKindRemoteControl;
    button.x = 200.0;
    button.y = 200.0;
    scene.elements().append(button);
    arp::canvas::PointBinding ctrl;
    ctrl.elementId = button.id;
    ctrl.tableKind = arp::canvas::PointTableKind::RtControl;
    ctrl.signalId = 777;
    scene.setBinding(ctrl);
    QString error;
    expect(insertPicture(db, 99, QStringLiteral("far.pic"), QStringLiteral("遥控画面"), &far, &error),
           QStringLiteral("写不进遥控画面：") + error);
    TaskBar bar;
    bar.setPictureSettingsPath(QString());
    bar.placeForSnap(QSize(1920, 1080));
    arp::canvas::RuntimeCatalog catalog;
    expect(bar.attachPictures(db, 1, &catalog, &error) && bar.currentPicture() == 1,
           QStringLiteral("定位自检装不进 1 号画面：") + error);
    bar.locateFromHistory(static_cast<int>(arp::history::PointKind::Control), 777);
    expect(bar.currentPicture() == 99 && bar.sldView()->framedElement() == button.id,
           QStringLiteral("双击操作记录没有切到用到遥控 777 的画面并框出按钮：画面 %1，图元 %2")
               .arg(bar.currentPicture())
               .arg(bar.sldView()->framedElement()));
}

/* 运行画面上的历史曲线与统计图：写 HTDAYSTORE 和 HTDAYSTORE_DATA，切换画面后图元拿到真实序列。 */
void checkHistoryCharts(arp::db::Database *db)
{
    QString error;
    const QDate day(2026, 6, 15);
    const QDateTime now(day, QTime(10, 0, 0));

    // 写一条 HTDAYSTORE 登记（遥测 6001，分钟级存储）和当天 HTDAYSTORE_DATA 段。
    QList<DbParam> regParams;
    regParams << DbParam::integerParam(801) << DbParam::integerParam(1)
              << DbParam::integerParam(6001) << DbParam::integerParam(1)
              << DbParam::integerParam(15) << DbParam::text(QStringLiteral("110kV主变有功"));
    const bool regOk = db->execParams(
        QStringLiteral("INSERT INTO HTDAYSTORE (ID, SIGTYPE, SIGID, STOREMODE, STOREPERIOD, "
                       "SIGNAME) VALUES (?, ?, ?, ?, ?, ?)"),
        regParams, &error);
    expect(regOk, QStringLiteral("写 HTDAYSTORE 失败：") + error);

    arp::hisstore::RelationalBackend backend(db);
    arp::hisstore::Segment seg;
    seg.linkId = 801;
    seg.storeMode = 1;
    seg.startMs = QDateTime(day, QTime(0, 0, 0)).toMSecsSinceEpoch();
    seg.periodMs = 15 * 60 * 1000LL;
    arp::hisstore::HistoryPoint p1;
    p1.timeMs = QDateTime(day, QTime(2, 0, 0)).toMSecsSinceEpoch();
    p1.value = 18.5;
    p1.quality = 0;
    arp::hisstore::HistoryPoint p2;
    p2.timeMs = QDateTime(day, QTime(2, 30, 0)).toMSecsSinceEpoch();
    p2.value = 42.5;
    p2.quality = 0;
    seg.points << p1 << p2;
    expect(backend.writeSegment(seg, &error), QStringLiteral("写 HTDAYSTORE_DATA 失败：") + error);

    arp::canvas::CanvasDocument chartDoc;
    chartDoc.sceneData().ensureDefaultLayers();
    const QString layer = chartDoc.sceneData().layers().first().id;

    arp::canvas::CanvasElement historyLine;
    historyLine.id = QStringLiteral("hist.line");
    historyLine.layerId = layer;
    historyLine.graId = arp::symbols::SymbolKindHistCurve;
    historyLine.x = 40.0;
    historyLine.y = 40.0;
    historyLine.width = 400.0;
    historyLine.height = 240.0;
    historyLine.chart.kind = arp::canvas::ChartElementKind::HistoryCurve;
    historyLine.chart.style = arp::canvas::defaultChartStyle(historyLine.graId);
    historyLine.chart.style.curveType = 1;
    historyLine.chart.style.curves[0].style = 0;
    historyLine.chart.style.curves[0].valueType = 0;
    historyLine.chart.style.curves[0].signalId = 6001;
    chartDoc.sceneData().elements().append(historyLine);

    arp::canvas::CanvasElement statBar;
    statBar.id = QStringLiteral("stat.bar");
    statBar.layerId = layer;
    statBar.graId = arp::symbols::SymbolKindStatChart;
    statBar.x = 480.0;
    statBar.y = 40.0;
    statBar.width = 400.0;
    statBar.height = 240.0;
    statBar.chart.kind = arp::canvas::ChartElementKind::StatisticChart;
    statBar.chart.style = arp::canvas::defaultChartStyle(statBar.graId);
    statBar.chart.style.curveType = 1;
    statBar.chart.style.curves[0].style = 2;
    statBar.chart.style.curves[0].valueType = 2;  // 最大值
    statBar.chart.style.curves[0].signalId = 6001;
    chartDoc.sceneData().elements().append(statBar);

    expect(insertPicture(db, 5, QStringLiteral("charts.pic"), QStringLiteral("曲线统计画面"),
                         &chartDoc, &error),
           QStringLiteral("写曲线统计测试画面失败：") + error);

    TaskBar bar;
    bar.setPictureSettingsPath(QString());
    bar.placeForSnap(QSize(1920, 1080));
    arp::canvas::RuntimeCatalog catalog;
    expect(bar.attachPictures(db, 5, &catalog, &error) && bar.currentPicture() == 5,
           QStringLiteral("打开曲线统计画面失败：") + error);
    bar.refreshHistoryCharts(now);

    arp::canvas::NodeGraphicsItem *lineNode = bar.sldView()->nodeOf(QStringLiteral("hist.line"));
    arp::canvas::NodeGraphicsItem *barNode = bar.sldView()->nodeOf(QStringLiteral("stat.bar"));
    expect(lineNode != nullptr && !lineNode->chartSeries().isEmpty(),
           QStringLiteral("历史曲线图元未收到历史数据"));
    expect(barNode != nullptr && !barNode->chartSeries().isEmpty(),
           QStringLiteral("统计图图元未收到历史数据"));
    if (lineNode != nullptr && !lineNode->chartSeries().isEmpty()) {
        const arp::canvas::ChartSeries &s = lineNode->chartSeries().first();
        bool found425 = false;
        for (int i = 0; i < s.size(); ++i) {
            if (std::fabs(s.at(i).x() - 2.5) < 1e-6 && std::fabs(s.at(i).y() - 42.5) < 1e-6) {
                found425 = true;
            }
        }
        expect(found425, QStringLiteral("历史曲线图元未包含 02:30 = 42.5 的样点"));
    }
    if (barNode != nullptr && !barNode->chartSeries().isEmpty()) {
        const arp::canvas::ChartSeries &s = barNode->chartSeries().first();
        bool foundHour2Max = false;
        for (int i = 0; i < s.size(); ++i) {
            if (std::fabs(s.at(i).x() - 2.5) < 1e-6 && !std::isnan(s.at(i).y())
                && std::fabs(s.at(i).y() - 42.5) < 1e-6) {
                foundHour2Max = true;
            }
        }
        expect(foundHour2Max, QStringLiteral("统计图小时 2 的最大值应为 42.5"));
    }
}

} // namespace

int runClientPicturesCheck(const QString &driver, const QString &schema)
{
    QApplication::instance()->setProperty("arp.client.check", true);
    QApplication::instance()->setProperty("arp.client.snap", true);
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    QTextStream err(stderr);
    err.setCodec("UTF-8");
    QTemporaryDir dir;
    arp::db::Database db;
    QString error;
    if (!dir.isValid()
        || !openDatabase(driver, schema, dir.path(), QStringLiteral("pictures"), &db, &error)
        || !fillPictures(&db, &error)) {
        err << QStringLiteral("arp_client: 画面自检建不了临时库：") << error
            << QStringLiteral("\n");
        return 1;
    }
    const QString settings = dir.filePath(QStringLiteral("sld_view.ini"));
    checkNavigation(&db, settings);
    checkRemember(&db, settings);
    checkEmptyDatabase(driver, schema, dir.path());
    checkReload(&db);
    checkHistoryCharts(&db);
    checkLocateOtherPicture(&db);
    if (!g_failures.isEmpty()) {
        err << QStringLiteral("arp_client: 画面自检失败 %1 项，共 %2 项：\n")
                   .arg(g_failures.size())
                   .arg(g_checks)
            << g_failures.join(QStringLiteral("\n")) << QStringLiteral("\n");
        return 1;
    }
    out << QStringLiteral("arp_client: 画面自检通过 %1 项\n").arg(g_checks);
    return 0;
}

} // namespace client
} // namespace arp
