#include "client_check.h"

#include "alarm_feed.h"
#include "alarm_model.h"
#include "alarm_settings_dialog.h"
#include "alarm_sound.h"
#include "alarm_window.h"
#include "control_channel.h"
#include "control_dialog.h"
#include "duty_people.h"
#include "history_link.h"
#include "memory_user_directory.h"
#include "place_sign_dialog.h"
#include "ticket_window.h"
#include "wf_service.h"
#include "arp/ui/about.h"
#include "arp/wf/wf_config.h"
#include "arp/db/database.h"
#include "arp/operate/online_modify.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/realtime/live_data_source.h"
#include "arp/report/auto_printer.h"
#include "arp/history/event_page.h"
#include "arp/history/history_window.h"
#include "arp/history/sample_page.h"
#include "arp/trend/trend_window.h"
#include "arp/report/page.h"
#include "arp/ui/layout_audit.h"
#include "arp/ui/palette.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/tool_bar.h"
#include "arp/canvas/control_action.h"
#include "arp/canvas/element_info.h"
#include "arp/canvas/sld_binding.h"
#include "arp/canvas/wiring_scene.h"
#include "arp/launcher/status_server.h"
#include "process_guard.h"
#include "sld_view.h"
#include "task_bar.h"

#include "arp/realtime/page.h"
#include "arp/ui/session_subscriber.h"

#include <QAction>
#include <QStyleOptionGraphicsItem>
#include <QSet>
#include <QPainter>
#include <QImage>
#include <QApplication>
#include <QGraphicsView>
#include <QWheelEvent>
#include <QColor>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QMenu>
#include <QRegularExpression>
#include <QCoreApplication>
#include <QDateTime>
#include <QAbstractButton>
#include <QDialog>
#include <QLabel>
#include <QPushButton>
#include <QList>
#include <QMenuBar>
#include <QMouseEvent>
#include <QPalette>
#include <QPointer>
#include <QRandomGenerator>
#include <QRect>
#include <QSettings>
#include <QSize>
#include <QStringList>
#include <QStyle>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTextStream>
#include <QThread>
#include <QToolButton>
#include <QUuid>
#include <QWidgetAction>

#include <functional>
#include <memory>

namespace arp {
namespace client {

namespace {

bool failWith(QString *error, const QString &text)
{
    if (error != nullptr) {
        *error = text;
    }
    return false;
}

/* 启动：主接线图是独立的顶层窗口，只显示图元（不含菜单；唯一的按钮是通讯中断提示里的「定位」，
 * 用户 2026-11-13 要求，平时收起）；没有对话框；有未复归告警时告警窗已弹出、任务栏的告警灯已上色。
 */
bool checkStartup(TaskBar *bar, QString *error)
{
    const SldView *sld = bar->sldView();
    if (sld == nullptr || !sld->isWindow() || sld->windowTitle() != QObject::tr("主接线图")) {
        return failWith(error, QObject::tr("主接线图不是独立窗口"));
    }
    if (sld->itemCount() <= 0) {
        return failWith(error, QObject::tr("主接线图没有图元"));
    }
    // 主接线图上只许有提示条里的按钮：通讯中断的「定位」、模拟预演的「恢复实时断面」。
    const QList<QAbstractButton *> buttons = sld->findChildren<QAbstractButton *>();
    bool onlyNoticeButtons = true;
    for (int i = 0; i < buttons.size(); ++i) {
        const QString name = buttons.at(i)->objectName();
        onlyNoticeButtons = onlyNoticeButtons && (name == QLatin1String("sld.locate") ||
                                                  name == QLatin1String("sld.simulationExit"));
    }
    if (!onlyNoticeButtons || !sld->findChildren<QMenuBar *>().isEmpty()) {
        return failWith(error, QObject::tr("主接线图窗口里有按钮或菜单"));
    }
    const QList<QDialog *> dialogs = bar->findChildren<QDialog *>();
    for (int i = 0; i < dialogs.size(); ++i) {
        if (dialogs.at(i)->isVisible()) {
            return failWith(error, QObject::tr("启动时弹出了对话框"));
        }
    }
    if (!bar->hasUnrestoredAlarm() || !bar->alarmWindowVisible()) {
        return failWith(error, QObject::tr("有未复归告警时未打开告警窗口"));
    }
    const QWidget *alarm = bar->findChild<QWidget *>(QStringLiteral("taskbar.alarm"));
    const QColor alarmInk =
        ui::StatusColors::foreground(QApplication::palette(), ui::StatusTone::Alarm, true);
    if (alarm == nullptr || alarm->palette().color(QPalette::ButtonText) != alarmInk) {
        return failWith(error, QObject::tr("有未复归告警时任务栏告警灯未上色"));
    }
    return true;
}

/* 版面：任务栏贴在屏幕底部、与屏幕同宽，主接线图占满任务栏上方，两者不重叠。 */
bool checkLayout(TaskBar *bar, const QSize &pixels, QString *error) {
    // pixels 是物理像素，窗口几何是逻辑像素：按设备像素比换算（同
    // placeForSnap），与跑测试的机器的缩放无关。
    const qreal ratio = qApp->devicePixelRatio();
    const QSize screen(qRound(pixels.width() / ratio), qRound(pixels.height() / ratio));
    const QRect sld = bar->sldView()->geometry();
    const QRect strip = bar->geometry();
    if (strip.width() != screen.width() || sld.width() != screen.width() || strip.top() != sld.bottom() + 1
        || strip.bottom() != screen.height() - 1 || sld.top() != 0) {
        return failWith(error, QObject::tr("任务栏和主接线图的摆放不对"));
    }
    if (strip.height() <= 0 || strip.height() * 10 > screen.height()) {
        return failWith(error, QObject::tr("任务栏高度不合适：%1").arg(strip.height()));
    }
    return true;
}

/* 组态工具的门槛：未登录时「维护工具 → 组态工具」照样能点，但不启动进程，先转去登录。 */
bool checkStudioGate(TaskBar *bar, QString *error)
{
    if (bar->isLoggedIn() || !bar->studioActionEnabled()) {
        return failWith(error, QObject::tr("未登录时维护工具里的组态工具点不了"));
    }
    if (bar->launchStudio()) {
        return failWith(error, QObject::tr("未登录直接启动了组态工具"));
    }
    if (!bar->studioLaunchPending()) {
        return failWith(error, QObject::tr("未登录点组态工具没有转去登录"));
    }
    return true;
}

/* 接着门槛那一步：登录成功后组态工具接着打开（自检里不真的拉起进程）。 */
bool checkLoginAndStudio(TaskBar *bar, QString *error)
{
    QString loginError;
    if (!bar->loginWith(QObject::tr("维护"), QString(), &loginError)) {
        return failWith(error, loginError.isEmpty() ? QObject::tr("维护登录失败") : loginError);
    }
    QApplication::processEvents();
    if (bar->studioLaunchPending()) {
        return failWith(error, QObject::tr("登录后没有接着打开组态工具"));
    }
    if (!bar->isLoggedIn() || !bar->studioActionEnabled()) {
        return failWith(error, QObject::tr("登录后组态工具仍不可用"));
    }
    if (!bar->launchStudio()) {
        return failWith(error, QObject::tr("登录后无法打开组态工具"));
    }
    const QLabel *user = bar->findChild<QLabel *>(QStringLiteral("taskbar.user"));
    if (user == nullptr || !user->text().contains(QObject::tr("维护"))) {
        return failWith(error, QObject::tr("任务栏没有显示当前用户"));
    }
    return true;
}

/* 「维护工具 → 系统维护」（arp_maint）：门槛同组态工具，未登录时先转去登录，维护用户登录后接着打开
 * （自检里不真的拉起进程）。 */
bool checkMaintGate(TaskBar *bar, QString *error) {
    const QAction *menu = bar->findChild<QAction *>(QStringLiteral("menu.maint"));
    if (menu == nullptr || menu->text() != QObject::tr("系统维护")) {
        return failWith(error, QObject::tr("维护工具里没有系统维护"));
    }
    bar->logout();
    if (bar->launchMaint() || !bar->maintLaunchPending()) {
        return failWith(error, QObject::tr("未登录点系统维护没有转去登录"));
    }
    QString loginError;
    if (!bar->loginWith(QObject::tr("维护"), QString(), &loginError) || bar->maintLaunchPending()) {
        return failWith(error, QObject::tr("维护用户登录后没有接着打开系统维护"));
    }
    if (!bar->launchMaint()) {
        return failWith(error, QObject::tr("维护用户打不开系统维护"));
    }
    return true;
}

bool checkRealtime(TaskBar *bar, QString *error)
{
    if (!bar->openRealtime()) {
        return failWith(error, QObject::tr("无法打开实时数据"));
    }
    QApplication::processEvents();
    const arp::realtime::Window *rt = bar->findChild<arp::realtime::Window *>(QStringLiteral("realtime.window"));
    if (rt == nullptr || rt->page() == nullptr || rt->page()->tabCount() != 6
        || rt->page()->tableTabCount() != 6 || rt->page()->pointCheckVisible()) {
        return failWith(error, QObject::tr("面向用户的实时数据页应只含六张运行表，不开放对点页"));
    }
    const QStringList titles = QStringList()
        << QObject::tr("遥测") << QObject::tr("遥信") << QObject::tr("遥脉")
        << QObject::tr("遥控") << QObject::tr("计算量") << QObject::tr("越限告警");
    for (int i = 0; i < titles.size(); ++i) {
        if (rt->page()->tabTitle(i) != titles.at(i)) {
            return failWith(error, QObject::tr("实时页签名不符：") + rt->page()->tabTitle(i));
        }
    }
    // 调试对点归入「调试工具」且仅维护权限可打开。
    const QAction *pcAction = bar->findChild<QAction *>(QStringLiteral("menu.pointCheck"));
    if (pcAction == nullptr) {
        return failWith(error, QObject::tr("调试工具里缺少「调试对点」"));
    }
    bar->logout();
    if (bar->openPointCheck()) {
        return failWith(error, QObject::tr("未登录时不应允许打开调试对点"));
    }
    QString loginError;
    if (!bar->loginWith(QObject::tr("维护"), QString(), &loginError) || !bar->openPointCheck()) {
        return failWith(error, QObject::tr("维护用户无法打开调试对点"));
    }
    const arp::realtime::Window *pc =
        bar->findChild<arp::realtime::Window *>(QStringLiteral("pointcheck.window"));
    if (pc == nullptr || !pc->page()->pointCheckVisible() || pc->page()->tabCount() != 7
        || !pc->page()->manualSetEnabled() || rt->page()->manualSetEnabled()) {
        return failWith(error, QObject::tr("调试对点窗口未启用对点与人工置数，或普通实时数据误开启置数"));
    }
    const QAction *rtFilter = rt->findChild<QAction *>(QStringLiteral("realtimeManualOnly"));
    const QAction *pcFilter = pc->findChild<QAction *>(QStringLiteral("realtimeManualOnly"));
    if (rtFilter == nullptr || rtFilter->text() != QObject::tr("只看封锁点") || pcFilter == nullptr
        || pcFilter->text() != QObject::tr("只看置数/封锁点")) {
        return failWith(error, QObject::tr("实时数据与调试对点窗口的筛选按钮文案不符合运行态/调试态隔离"));
    }
    bar->logout();
    if (pc->isVisible()) {
        return failWith(error, QObject::tr("注销后调试对点窗口未自动关闭"));
    }
    if (bar->sldView()->windowTitle() != QObject::tr("主接线图")) {
        return failWith(error, QObject::tr("主接线图标题被实时页替换"));
    }
    return true;
}

/* 用户目录：维护无口令可登录并得到维护角色；无口令用户给口令被拒；不存在的用户被拒；
 * 值班员在环境变量未设时不能登录。 */
bool checkUserDirectory(QString *error)
{
    const MemoryUserDirectory directory;
    arp::ui::Role role = arp::ui::Role::Anonymous;
    QString detail;
    if (!directory.authenticate(QObject::tr("维护"), QString(), &role, &detail)
        || role != arp::ui::Role::Maintenance) {
        return failWith(error, QObject::tr("维护用户无口令登录失败"));
    }
    if (directory.authenticate(QObject::tr("维护"), QStringLiteral("not-a-password"), &role, &detail)) {
        return failWith(error, QObject::tr("无口令用户接受了口令"));
    }
    if (directory.authenticate(QObject::tr("不存在的用户"), QString(), &role, &detail)) {
        return failWith(error, QObject::tr("不存在的用户被接受"));
    }
    if (directory.authenticate(QObject::tr("值班员"), QStringLiteral("not-a-password"), &role, &detail)) {
        return failWith(error, QObject::tr("值班员口令错误时被接受"));
    }
    return true;
}

/* 告警分类：遥信的信号类型只有三个进页签（事故、预告、告知），空值与其它值只进 COS。 */
bool checkAlarmCategory(QString *error)
{
    if (categoryOfCos(false, 0) != AlarmCategory::Cos
        || categoryOfCos(true, kSignalTypeAccident) != AlarmCategory::Accident
        || categoryOfCos(true, kSignalTypeForecast) != AlarmCategory::Forecast
        || categoryOfCos(true, kSignalTypeNotice) != AlarmCategory::Notice
        || categoryOfCos(true, 7) != AlarmCategory::Cos) {
        return failWith(error, QObject::tr("告警信号类型分类不对"));
    }
    return true;
}

/* 在另一个线程里按同一份配置再起一份守护，结果在线程结束后读。 */
class GuardProbe : public QThread {
public:
    explicit GuardProbe(const QString &ini) : started(false), guarding(true), m_ini(ini) {}

    bool started;
    bool guarding;
    QString error;

protected:
    void run() override {
        ProcessGuard second;
        started = second.start(m_ini, &error);
        guarding = second.isGuarding();
    }

private:
    QString m_ini;
};

/* 报表接入：配置库连接交给报表页，没有连接就不交；自动打印只在本机设置打开时启动。
 * 这里的库没有打开，报表页查清单会报「连接未打开」，据此判断连接确实交过去了。
 * 设置用临时文件，不碰用户的设置；收尾时拆掉自动打印、把连接收回，免得之后的自检经过悬空指针。 */
bool checkReportDatabase(TaskBar *bar, QString *error) {
    QTemporaryDir dir;
    if (!dir.isValid()) {
        return failWith(error, QObject::tr("无法建立自检用的临时目录"));
    }
    QSettings off(dir.filePath(QStringLiteral("off.ini")), QSettings::IniFormat);
    QSettings on(dir.filePath(QStringLiteral("on.ini")), QSettings::IniFormat);
    arp::report::AutoPrinter::setEnabledOnThisMachine(false, &off);
    arp::report::AutoPrinter::setEnabledOnThisMachine(true, &on);
    QString problem;
    arp::report::Page *page = nullptr;
    arp::history::HistoryWindow *history = nullptr;
    arp::trend::TrendWindow *trend = nullptr;
    {
        arp::db::Database db;
        bar->attachReportDatabase(&db, &off);
        if (bar->findChild<arp::report::AutoPrinter *>() != nullptr) {
            problem = QObject::tr("设置关闭时自动打印也启动了");
        }
        bar->attachReportDatabase(&db, &on);
        if (problem.isEmpty() && bar->findChild<arp::report::AutoPrinter *>() == nullptr) {
            problem = QObject::tr("设置打开时没有启动自动打印");
        }
        if (problem.isEmpty()) {
            QAction *open = bar->findChild<QAction *>(QStringLiteral("menu.report"));
            if (open != nullptr) {
                open->trigger();
            }
            page = bar->findChild<arp::report::Page *>();
            history = bar->openHistory();
            trend = bar->openTrend();
            QString listError;
            if (page == nullptr || history == nullptr || trend == nullptr) {
                problem = QObject::tr("报表、历史查询或曲线窗口没有打开");
            } else if (page->refreshReportList(&listError)) {
                // 清单成功读出，说明页面没拿到连接（没有连接时直接返回成功）。
                problem = QObject::tr("报表页没有拿到配置库连接");
            } else {
                // 历史采样页拿到连接后 QueryWorker 处于有库状态，未勾点时报错为「先在左边勾选」而非「没有接入数据库」。
                QString sampleErr;
                const bool sampleQueried = history->samplePage()->startQuery(&sampleErr);
                if (sampleQueried || sampleErr.contains(QObject::tr("没有接入数据库"))) {
                    problem = QObject::tr("历史采样页没有拿到配置库连接：%1").arg(sampleErr);
                }
            }
            if (problem.isEmpty()) {
                // 报表窗口是运行态：维护登录了也改不了报表，改报表在组态工具的报表组态。
                QString loginError;
                const bool maintOk = bar->loginWith(QObject::tr("维护"), QString(), &loginError);
                const bool viewer =
                    page->role() == arp::report::Page::Role::Viewer &&
                    page->findChild<QWidget *>(QStringLiteral("report.save")) == nullptr;
                bar->logout();
                if (!maintOk || !viewer) {
                    problem = QObject::tr("客户端的报表窗口不是只看的运行态");
                }
            }
        }
        // UI-12 回归：attachReportDatabase(nullptr) 必须同步解绑报表、历史与曲线窗口，随后销毁 db 不触发 UAF。
        bar->attachReportDatabase(nullptr, nullptr);
    }
    if (problem.isEmpty()) {
        QString listError;
        QString eventErr;
        QString sampleErr;
        QString trendErr;
        if (!page->refreshReportList(&listError)) {
            problem = QObject::tr("断库后报表页仍持有旧连接：%1").arg(listError);
        } else if (history->eventPage()->runQuery(&eventErr) ||
                   !eventErr.contains(QObject::tr("没有接入数据库")) ||
                   !history->eventPage()->statusText().contains(QObject::tr("没有接入数据库"))) {
            problem = QObject::tr("断库后历史事件页未解绑旧连接：%1").arg(eventErr);
        } else if (history->samplePage()->startQuery(&sampleErr) ||
                   !sampleErr.contains(QObject::tr("没有接入数据库")) ||
                   !history->samplePage()->statusText().contains(QObject::tr("没有接入数据库"))) {
            problem = QObject::tr("断库后历史采样页未解绑旧连接：%1").arg(sampleErr);
        } else if (!trend->statusText().contains(QObject::tr("没有接入数据库")) ||
                   !trend->reload(&trendErr)) {
            problem = QObject::tr("断库后曲线窗口未解绑旧连接：%1").arg(trend->statusText());
        }
    }
    return problem.isEmpty() ? true : failWith(error, problem);
}

/* 人工操作出口：正常运行态「实时数据」右键只留封锁/解除封锁（无人工置数），未登录说明「请先登录」；
 * 维护用户打开「调试工具 → 调试对点」后，监视表与对点页才提供人工置数/取消置数/封锁/解除封锁。 */
bool checkManualPort(TaskBar *bar, QString *error)
{
    bar->logout();
    if (!bar->openRealtime()) {
        return failWith(error, QObject::tr("无法打开实时数据"));
    }
    arp::realtime::Window *rt = bar->findChild<arp::realtime::Window *>(QStringLiteral("realtime.window"));
    if (rt == nullptr || rt->page() == nullptr) {
        return failWith(error, QObject::tr("实时页不存在"));
    }
    QMenu *menu = rt->page()->makeRowMenu(0, 0);
    QString reason;
    bool hasSet = false;
    bool hasCancel = false;
    bool blockEnabled = true;
    const QList<QAction *> actions = menu->actions();
    for (int i = 0; i < actions.size(); ++i) {
        const QString name = actions.at(i)->objectName();
        if (name == QLatin1String("manual.reason")) {
            reason = actions.at(i)->text();
        } else if (name == QLatin1String("manual.1")) {
            hasSet = true;
        } else if (name == QLatin1String("manual.2")) {
            hasCancel = true;
        } else if (name == QLatin1String("manual.3")) {
            blockEnabled = actions.at(i)->isEnabled();
        }
    }
    delete menu;
    if (reason != QObject::tr("请先登录") || hasSet || hasCancel || blockEnabled) {
        return failWith(error,
                        QObject::tr("正常运行态实时数据菜单不符合预期（应无人工置数且封锁置灰）：")
                            + reason);
    }

    QString loginError;
    if (!bar->loginWith(QObject::tr("维护"), QString(), &loginError) || !bar->openPointCheck()) {
        return failWith(error, QObject::tr("维护用户无法打开调试对点以核对人工置数入口"));
    }
    arp::realtime::Window *pc =
        bar->findChild<arp::realtime::Window *>(QStringLiteral("pointcheck.window"));
    if (pc == nullptr || pc->page() == nullptr) {
        return failWith(error, QObject::tr("调试对点窗口不存在"));
    }
    std::unique_ptr<QMenu> pcMenu(pc->page()->makeRowMenu(0, 0));
    std::unique_ptr<QMenu> checkMenu(pc->page()->makeCheckRowMenu(0));
    const auto hasAction = [](QMenu *m, const char *name) {
        return m != nullptr && m->findChild<QAction *>(QLatin1String(name)) != nullptr;
    };
    if (!hasAction(pcMenu.get(), "manual.1") || !hasAction(pcMenu.get(), "manual.2")
        || !hasAction(pcMenu.get(), "manual.3") || !hasAction(checkMenu.get(), "manual.1")) {
        return failWith(error, QObject::tr("调试对点窗口缺少人工置数右键入口"));
    }
    bar->logout();
    return true;
}

/* 进程守护由任务栏负责：任务栏上不显示守护状态；按 launcher.ini
 * 拉起后台进程，配置里的任务栏自己跳过，
 * 对它的依赖视为已满足；后台进程故障进信息区；同名状态套接字上已有守护时不重复拉起；停止后套接字关闭。
 * 受守护的是一个拉不起来的假程序（普通文本文件），启动失败即判故障，不会真的拉起进程。
 * 配置和日志放临时目录，套接字名带进程号和随机数（自检隔离）。 */
bool checkProcessGuard(TaskBar *bar, QString *error) {
    if (bar->findChild<QWidget *>(QStringLiteral("taskbar.process")) != nullptr) {
        return failWith(error, QObject::tr("任务栏仍显示进程守护状态"));
    }
    QTemporaryDir dir;
#if defined(Q_OS_WIN)
    const QString fake = dir.filePath(QStringLiteral("fake_child.exe"));
#else
    const QString fake = dir.filePath(QStringLiteral("fake_child"));
#endif
    QFile fakeFile(fake);
    if (!dir.isValid() || !fakeFile.open(QIODevice::WriteOnly) ||
        fakeFile.write("not a program\n") < 0) {
        return failWith(error, QObject::tr("无法准备临时目录"));
    }
    fakeFile.close();
    const QString statusName = QStringLiteral("arp_client_check_%1_%2")
                                   .arg(QCoreApplication::applicationPid())
                                   .arg(QRandomGenerator::global()->generate());
    const QString ini = dir.filePath(QStringLiteral("launcher.ini"));
    QFile iniFile(ini);
    if (!iniFile.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return failWith(error, QObject::tr("无法写临时配置"));
    }
    QTextStream text(&iniFile);
    text.setCodec("UTF-8");
    text << "[launcher]\nlog_dir=logs\nworkdir=.\nstop_timeout_ms=300\nbackoff_base_ms=50\n"
         << "backoff_max_ms=100\nrestart_window_ms=60000\nstatus_name=" << statusName << "\n\n"
         << "[arp_client]\nprogram=" << QCoreApplication::applicationFilePath()
         << "\nargs=--version\n\n"
         << "[fake]\nprogram=" << fake << "\ndepends=arp_client\nrestart_limit=0\n";
    text.flush();
    iniFile.close();

    if (!bar->startProcessGuard(ini)) {
        return failWith(error, QObject::tr("后台进程没有拉起：%1").arg(bar->messageText()));
    }
    ProcessGuard *guard = bar->processGuard();
    if (!guard->isGuarding() || guard->processNames() != QStringList(QStringLiteral("fake"))) {
        return failWith(error, QObject::tr("配置里的任务栏自己没有跳过：%1")
                                   .arg(guard->processNames().join(QLatin1Char(','))));
    }
    const QString expected = QObject::tr("后台进程 fake 故障");
    QElapsedTimer waited;
    waited.start();
    while (waited.elapsed() < 5000 && !bar->messageText().startsWith(expected)) {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    if (!bar->messageText().startsWith(expected)) {
        return failWith(error, QObject::tr("后台进程故障没有进信息区：%1").arg(bar->messageText()));
    }
    // 第二份守护在另一个线程里探测：状态套接字由本线程的事件循环应答，同一线程里同步读会读不到。
    GuardProbe probe(ini);
    probe.start();
    while (!probe.isFinished()) {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    probe.wait();
    if (!probe.started || probe.guarding) {
        return failWith(error, QObject::tr("本机已有守护时又拉起了一份：%1").arg(probe.error));
    }
    guard->stop();
    QStringList lines;
    QString readError;
    if (guard->isGuarding() || arp::launcher::readStatus(statusName, 500, &lines, &readError)) {
        return failWith(error, QObject::tr("停止后守护仍在"));
    }
    return true;
}
/* 记录确认写入的内存数据源：确认队列在这里就是确认记录列表。 */
class RecordingLiveSource : public arp::realtime::MemoryLiveDataSource {
public:
    RecordingLiveSource() : m_connected(true), m_dropManual(false) {}

    /* m_dropManual 为真时模拟「实时库收下了、scada 拒绝了」：返回已排队，断面不变。 */
    bool requestManual(const arp::realtime::ManualRequest &request, QString *error) override {
        m_manualRequests.append(request);
        return m_dropManual || MemoryLiveDataSource::requestManual(request, error);
    }

    bool acknowledge(qint64 yxSignalId, qint64 timeTag, const QString &person) override
    {
        m_acknowledged.append(yxSignalId);
        m_persons.append(person);
        return MemoryLiveDataSource::acknowledge(yxSignalId, timeTag, person);
    }

    /* 自检里模拟整库断链。 */
    bool connected() const override { return m_connected; }

    QList<qint64> m_acknowledged;
    QStringList m_persons;
    bool m_connected;
    bool m_dropManual;
    QList<arp::realtime::ManualRequest> m_manualRequests;
};

RecordingLiveSource &liveSource() {
    static RecordingLiveSource source;
    return source;
}

bool waitUntil(const std::function<bool()> &done, int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < timeoutMs) {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

/* 图元单独画一张图，数图形一圈（白底块的范围）里纯白的像素；名称的白字不算。 */
int whitePixels(arp::canvas::NodeGraphicsItem *node) {
    QGraphicsItem *item = node;
    const QRectF bounds = item->boundingRect();
    const QRect block =
        node->symbolRect().adjusted(-4.0, -4.0, 4.0, 4.0).translated(-bounds.topLeft()).toRect();
    QImage image(bounds.size().toSize() + QSize(2, 2), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::black);
    QPainter painter(&image);
    painter.translate(-bounds.topLeft());
    QStyleOptionGraphicsItem option;
    option.exposedRect = bounds;
    item->paint(&painter, &option, nullptr);
    painter.end();
    int white = 0;
    for (int y = qMax(0, block.top()); y <= qMin(image.height() - 1, block.bottom()); ++y) {
        for (int x = qMax(0, block.left()); x <= qMin(image.width() - 1, block.right()); ++x) {
            white += image.pixel(x, y) == qRgb(255, 255, 255) ? 1 : 0;
        }
    }
    return white;
}

/* 单击确认：样例里 844 的变位未确认，模拟单击它，确认队列里应有这一条，确认人为未登录时的「值班员」。 */
bool checkSwitchConfirm(TaskBar *bar, QString *error)
{
    SldView *sld = bar->sldView();
    if (sld == nullptr) {
        return failWith(error, QObject::tr("缺少主接线图"));
    }
    QString elementId;
    QString signalName;
    const QList<arp::canvas::PointBinding> &bindings = sld->document().sceneData().bindings();
    for (int i = 0; i < bindings.size(); ++i) {
        if (bindings.at(i).tableKind == arp::canvas::PointTableKind::RtDigital
            && bindings.at(i).signalId == 4) {
            elementId = bindings.at(i).elementId;
            signalName = bindings.at(i).signalName;
        }
    }
    if (elementId.isEmpty()) {
        return failWith(error, QObject::tr("样例里没有 844 的遥信绑定"));
    }
    /* 运行画面不给悬停提示，鼠标停住弹信息卡，卡上写信号描述，不写信号号。 */
    const arp::canvas::ElementInfo sample = sld->describe(elementId);
    if (signalName.isEmpty() || !sld->toolTipOf(elementId).isEmpty() || sample.lines.isEmpty() ||
        sample.lines.first().name != signalName) {
        return failWith(error,
                        QObject::tr("主接线图信息卡不是信号描述：%1")
                            .arg(sample.lines.isEmpty() ? QString() : sample.lines.first().name));
    }
    /* 确认变位要值班员或维护登录，确认人记登录的用户；先退出登录，核对没登录时不能确认。 */
    bar->logout();
    RecordingLiveSource &source = liveSource();
    arp::realtime::LivePoint point;
    point.value = 1.0;
    point.status = 0;
    point.timeTag = QDateTime::currentMSecsSinceEpoch();
    point.unacked = true;
    source.setDigital(4, point);
    /* 接入运行目录后用库里的描述（RTDIGITAL.YXSIGNALNAME）。 */
    arp::canvas::RuntimeCatalog catalog;
    catalog.digitalNames.insert(4, QStringLiteral("844 断路器位置"));
    bar->attachSource(&source, catalog);
    QApplication::processEvents();
    const arp::canvas::ElementInfo named = sld->describe(elementId);
    if (named.lines.isEmpty() || named.lines.first().name != catalog.digitalNames.value(4)) {
        return failWith(error, QObject::tr("接入运行目录后信息卡不是库里的描述"));
    }
    if (!bar->isSwitchUnconfirmed(elementId)) {
        return failWith(error, QObject::tr("变位未确认的开关没有标为未确认"));
    }
    /* 模拟单击：与场景发出的选择变化走同一条信号。没登录时不确认。 */
    sld->elementClicked(elementId);
    if (!bar->isSwitchUnconfirmed(elementId) || !source.m_acknowledged.isEmpty()) {
        return failWith(error, QObject::tr("没登录时单击开关也确认了变位"));
    }
    QString loginError;
    if (!bar->loginWith(QObject::tr("维护"), QString(), &loginError)) {
        return failWith(error, loginError);
    }
    sld->elementClicked(elementId);
    if (bar->isSwitchUnconfirmed(elementId)) {
        return failWith(error, QObject::tr("单击确认后仍为未确认"));
    }
    if (source.m_acknowledged != QList<qint64>() << 4
        || source.m_persons.size() != 1 || source.m_persons.at(0) != QObject::tr("维护")) {
        return failWith(error, QObject::tr("确认队列里没有这条确认"));
    }
    return true;
}

/* 通讯中断（sld-runtime 第 2～5 节）：只有遥信 4
 * 有值时其余关联的点都中断，画面顶部显示点数和「定位」，
 * 定位依次跳到中断的图元；开关画在白底块上，数值量显示 ***；全部恢复后提示收起；一个遥测品质无效时
 * 提示 1 个点；整库断链时只显示「实时数据中断」。 */
bool checkInterruption(TaskBar *bar, QString *error) {
    SldView *sld = bar->sldView();
    RecordingLiveSource &source = liveSource();
    const QList<arp::canvas::ElementBinding> bindings =
        arp::canvas::compileBindings(sld->document().sceneData(), arp::canvas::RuntimeCatalog());
    QSet<qint64> digital;
    QSet<qint64> analog;
    QString switchId;
    QString valueId;
    for (int i = 0; i < bindings.size(); ++i) {
        const arp::canvas::ElementBinding &b = bindings.at(i);
        if (b.kind == arp::canvas::RuntimeKind::Switch ||
            b.kind == arp::canvas::RuntimeKind::Indicator) {
            digital.insert(b.closedPointId);
            if (b.kind == arp::canvas::RuntimeKind::Switch && b.closedPointId != 4 &&
                switchId.isEmpty()) {
                switchId = b.elementId;
            }
        } else if (b.kind == arp::canvas::RuntimeKind::Telemetry) {
            analog.insert(b.analogPointId);
            valueId = valueId.isEmpty() ? b.elementId : valueId;
        } else if (b.kind == arp::canvas::RuntimeKind::Gauge && b.analogPointId > 0) {
            // 动态元件（样例上的主变档位）的遥测也算本画面的点。
            analog.insert(b.analogPointId);
        }
    }
    const int expected = digital.size() + analog.size() - (digital.contains(4) ? 1 : 0);
    const QString notice = QObject::tr("本画面 %1 个点通讯中断").arg(expected);
    if (!waitUntil(
            [sld, notice]() {
                return sld->interruptNoticeVisible() && sld->interruptNoticeText() == notice;
            },
            3000)) {
        return failWith(error, QObject::tr("部分点读不到时画面顶部没有「%1」：%2")
                                   .arg(notice, sld->interruptNoticeText()));
    }
    const QString first = sld->locateNextInterrupted();
    const QString second = sld->locateNextInterrupted();
    if (first.isEmpty() || second.isEmpty() || first == second || sld->framedElement() != second) {
        return failWith(error,
                        QObject::tr("「定位」没有依次框出中断的图元：%1、%2").arg(first, second));
    }
    arp::canvas::NodeGraphicsItem *breaker = sld->nodeOf(switchId);
    if (breaker == nullptr || !breaker->displayState().interrupted || whitePixels(breaker) < 30) {
        return failWith(error, QObject::tr("通讯中断的开关没有画在白底块上"));
    }
    if (valueId.isEmpty() || sld->shownStateOf(valueId).text != QStringLiteral("***")) {
        return failWith(error, QObject::tr("通讯中断的数值量没有显示 ***"));
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    arp::realtime::LivePoint fresh;
    fresh.value = 0.0;
    fresh.status = 0;
    fresh.timeTag = now;
    for (QSet<qint64>::const_iterator it = digital.constBegin(); it != digital.constEnd(); ++it) {
        if (*it != 4) {
            source.setDigital(*it, fresh);
        }
    }
    fresh.value = 12.5;
    for (QSet<qint64>::const_iterator it = analog.constBegin(); it != analog.constEnd(); ++it) {
        source.setAnalog(*it, fresh);
    }
    if (!waitUntil([sld]() { return !sld->interruptNoticeVisible(); }, 3000)) {
        return failWith(error, QObject::tr("全部恢复后通讯中断提示没有收起"));
    }
    if (whitePixels(breaker) > 0 || breaker->displayState().interrupted) {
        return failWith(error, QObject::tr("恢复后开关还画着白底块"));
    }
    fresh.status = arp::realtime::kLiveQualityInvalid;
    source.setAnalog(*analog.constBegin(), fresh);
    const QString one = QObject::tr("本画面 1 个点通讯中断");
    if (!waitUntil(
            [sld, one]() {
                return sld->interruptNoticeVisible() && sld->interruptNoticeText() == one;
            },
            3000)) {
        return failWith(
            error,
            QObject::tr("一个遥测品质无效时没有「%1」：%2").arg(one, sld->interruptNoticeText()));
    }
    source.m_connected = false;
    if (!waitUntil(
            [sld]() { return sld->offlineNoticeVisible() && !sld->interruptNoticeVisible(); },
            3000)) {
        return failWith(error, QObject::tr("整库断链时没有只显示「实时数据中断」"));
    }
    source.m_connected = true;
    fresh.status = 0;
    fresh.timeTag = QDateTime::currentMSecsSinceEpoch();
    source.setAnalog(*analog.constBegin(), fresh);
    if (!waitUntil(
            [sld]() { return !sld->offlineNoticeVisible() && !sld->interruptNoticeVisible(); },
            4000)) {
        return failWith(error, QObject::tr("重新连上后提示没有收起"));
    }
    return true;
}

/* 记下任务栏发出的声音命令（编码后的一行）。 */
class RecordingSoundSink : public SoundSink {
public:
    void send(const arp::soundplay::SoundCommand &command) override {
        lines << QString::fromUtf8(command.encode()).trimmed();
    }

    QStringList lines;
};

/* 告警分级接到任务栏上（alarm-window.md 第 6 节）：来了事故（关联遥信
 * 4）就响、告警灯闪、告警窗弹出；
 * 在主接线图上点这个开关确认变位后，告警窗里这条事故一并确认，停响停闪；静音开关按下后不再响。 */
bool checkAlarmSound(TaskBar *bar, QString *error) {
    SldView *sld = bar->sldView();
    AlarmWindow *window = bar->findChild<AlarmWindow *>(QStringLiteral("alarm.window"));
    QToolButton *mute = bar->findChild<QToolButton *>(QStringLiteral("taskbar.mute"));
    if (window == nullptr || mute == nullptr || mute->isChecked()) {
        return failWith(error, QObject::tr("任务栏没有静音开关"));
    }
    QString elementId;
    const QList<arp::canvas::PointBinding> &bindings = sld->document().sceneData().bindings();
    for (int i = 0; i < bindings.size(); ++i) {
        if (bindings.at(i).tableKind == arp::canvas::PointTableKind::RtDigital &&
            bindings.at(i).signalId == 4) {
            elementId = bindings.at(i).elementId;
        }
    }
    /* 先把样例告警全部确认，告警窗收起，从安静状态开始。 */
    window->model()->setFilter(AlarmCategory::Overview);
    window->model()->ackAllVisible();
    window->hide();
    RecordingSoundSink sink;
    bar->setSoundSink(&sink);
    const QStringList initLines = QStringList()
                                  << QStringLiteral("mute off")
                                  << QStringLiteral("volume %1")
                                         .arg(AlarmSoundSettings::kDefaultVolume);
    if (bar->alarmFlashing() || sink.lines != initLines) {
        return failWith(
            error,
            QObject::tr("全部确认后告警灯还在闪或音量未同步：%1")
                .arg(sink.lines.join(QStringLiteral(" | "))));
    }
    sink.lines.clear();
    // 告警音量调节：界面调节同步到声音命令，并能正常存入与读回本机 ini。
    bar->alarmSound()->setVolume(55);
    if (bar->alarmSound()->volume() != 55 ||
        sink.lines != QStringList(QStringLiteral("volume 55"))) {
        return failWith(error, QObject::tr("告警音量调节没有同步到音频后端：%1")
                                   .arg(sink.lines.join(QStringLiteral(" | "))));
    }
    {
        QTemporaryDir volDir;
        AlarmSoundSettings saved;
        saved.setVolume(42);
        QString saveErr;
        AlarmSoundSettings loaded;
        if (!saved.save(volDir.filePath(QStringLiteral("alarm_sound.ini")), &saveErr) ||
            !loaded.load(volDir.filePath(QStringLiteral("alarm_sound.ini"))) ||
            loaded.volume() != 42) {
            return failWith(error, QObject::tr("告警音量配置没有正确读写：%1").arg(saveErr));
        }
        AlarmSettingsDialog dlg(saved);
        if (dlg.settings().volume() != 42) {
            return failWith(error, QObject::tr("告警设置弹窗没有回显已保存的音量"));
        }
    }
    bar->alarmSound()->setVolume(AlarmSoundSettings::kDefaultVolume);
    sink.lines.clear();

    // 告警窗最小化后点击任务栏告警窗按钮应完整恢复，不再丢失。
    QToolButton *alarmBtn = bar->findChild<QToolButton *>(QStringLiteral("taskbar.alarm"));
    if (alarmBtn == nullptr) {
        return failWith(error, QObject::tr("找不到任务栏告警按钮"));
    }
    alarmBtn->click();
    QApplication::processEvents();
    window->showMinimized();
    QApplication::processEvents();
    alarmBtn->click();
    QApplication::processEvents();
    if (!window->isVisible() || window->isMinimized()) {
        return failWith(error, QObject::tr("告警窗最小化后未能经任务栏恢复显示"));
    }
    window->hide();

    RecordingLiveSource &source = liveSource();
    arp::realtime::LivePoint point;
    point.value = 0.0;
    point.status = 0;
    point.timeTag = QDateTime::currentMSecsSinceEpoch();
    point.unacked = true;
    source.setDigital(4, point);
    if (!waitUntil([bar, elementId]() { return bar->isSwitchUnconfirmed(elementId); }, 3000)) {
        return failWith(error, QObject::tr("开关变位没有标为未确认"));
    }
    AlarmEvent accident;
    accident.id = 900001;
    accident.time = QDateTime::currentDateTime();
    accident.text = QObject::tr("844 断路器 事故跳闸");
    accident.category = AlarmCategory::Accident;
    accident.signalId = 4;
    bar->deliverAlarms(QList<AlarmEvent>() << accident);
    if (sink.lines != QStringList(QStringLiteral("play accident 0")) || !bar->alarmFlashing() ||
        !bar->alarmWindowVisible()) {
        return failWith(error, QObject::tr("来了事故没有长鸣、闪烁、弹出告警窗：%1")
                                   .arg(sink.lines.join(QStringLiteral(" | "))));
    }
    sink.lines.clear();
    if (!bar->confirmSwitch(elementId)) {
        return failWith(error, QObject::tr("确认开关变位失败"));
    }
    if (sink.lines != QStringList(QStringLiteral("stop")) || bar->alarmFlashing() ||
        window->model()->unackedCount(AlarmCategory::Accident) != 0) {
        return failWith(error, QObject::tr("在画面上确认后事故没有停响停闪：%1")
                                   .arg(sink.lines.join(QStringLiteral(" | "))));
    }
    sink.lines.clear();
    mute->click();
    accident.id = 900002;
    bar->deliverAlarms(QList<AlarmEvent>() << accident);
    if (sink.lines != QStringList(QStringLiteral("mute on")) || !bar->alarmFlashing()) {
        return failWith(
            error,
            QObject::tr("静音后还在响或不闪：%1").arg(sink.lines.join(QStringLiteral(" | "))));
    }
    mute->click();
    window->model()->ackAllVisible();
    bar->setSoundSink(nullptr);
    return true;
}

/* 画面控件的系统量（用户 2026-11-17，NS3000「动态数据连接」）：事故试音、报警试音各响一遍，清音
 * 停响；画面清闪确认本画面的变位（变位告警一并确认）；全站清闪另确认全部遥信变位告警，别的告警
 * 不动；全站总复归全部告警确认并停响。画面上点控件经 systemFunctionRequested 走同一条路。 */
bool checkSystemFunctions(TaskBar *bar, QString *error) {
    using arp::canvas::SystemFunction;
    SldView *sld = bar->sldView();
    AlarmWindow *window = bar->findChild<AlarmWindow *>(QStringLiteral("alarm.window"));
    QString elementId;
    const QList<arp::canvas::PointBinding> &bindings = sld->document().sceneData().bindings();
    for (int i = 0; i < bindings.size(); ++i) {
        if (bindings.at(i).tableKind == arp::canvas::PointTableKind::RtDigital &&
            bindings.at(i).signalId == 4) {
            elementId = bindings.at(i).elementId;
        }
    }
    if (window == nullptr || elementId.isEmpty()) {
        return failWith(error, QObject::tr("系统量自检：找不到告警窗或关联遥信 4 的开关"));
    }
    window->model()->setFilter(AlarmCategory::Overview);
    window->model()->ackAllVisible();
    window->hide();
    RecordingSoundSink sink;
    bar->setSoundSink(&sink);
    sink.lines.clear();
    bar->runSystemFunction(static_cast<int>(SystemFunction::AccidentSoundTest));
    bar->runSystemFunction(static_cast<int>(SystemFunction::AlarmSoundTest));
    emit sld->systemFunctionRequested(static_cast<int>(SystemFunction::Silence));
    const QStringList sounds = QStringList()
                               << QStringLiteral("play accident 1")
                               << QStringLiteral("play forecast 1") << QStringLiteral("stop");
    if (sink.lines != sounds) {
        bar->setSoundSink(nullptr);
        return failWith(error, QObject::tr("事故试音、报警试音、清音发的声音命令不对：%1")
                                   .arg(sink.lines.join(QStringLiteral(" | "))));
    }

    RecordingLiveSource &source = liveSource();
    AlarmEvent accident;
    accident.id = 900101;
    accident.time = QDateTime::currentDateTime();
    accident.text = QObject::tr("844 断路器 事故跳闸");
    accident.category = AlarmCategory::Accident;
    accident.signalId = 4;
    AlarmEvent forecast;
    forecast.id = 900102;
    forecast.time = QDateTime::currentDateTime();
    forecast.text = QObject::tr("直流母线电压越下限");
    forecast.category = AlarmCategory::Forecast;
    const SystemFunction steps[] = {SystemFunction::PictureClearFlash,
                                    SystemFunction::StationClearFlash,
                                    SystemFunction::StationReset};
    for (int k = 0; k < 3; ++k) {
        arp::realtime::LivePoint point;
        point.value = k % 2 == 0 ? 0.0 : 1.0;
        point.status = 0;
        point.timeTag = QDateTime::currentMSecsSinceEpoch() + k;
        point.unacked = true;
        source.setDigital(4, point);
        if (!waitUntil([bar, elementId]() { return bar->isSwitchUnconfirmed(elementId); }, 3000)) {
            bar->setSoundSink(nullptr);
            return failWith(error, QObject::tr("系统量自检：开关变位没有标为未确认"));
        }
        accident.id += 10;
        forecast.id += 10;
        bar->deliverAlarms(QList<AlarmEvent>() << accident << forecast);
        sink.lines.clear();
        bar->runSystemFunction(static_cast<int>(steps[k]));
        const bool switchDone = !bar->isSwitchUnconfirmed(elementId);
        const int accidents = window->model()->unackedCount(AlarmCategory::Accident);
        const int forecasts = window->model()->unackedCount(AlarmCategory::Forecast);
        const bool forecastAcked = steps[k] == SystemFunction::StationReset;
        if (!switchDone || accidents != 0 || (forecasts == 0) != forecastAcked) {
            bar->setSoundSink(nullptr);
            return failWith(
                error,
                QObject::tr("系统量 %1 之后：开关%2确认，事故告警 %3 条、预告告警 %4 条未确认")
                    .arg(static_cast<int>(steps[k]))
                    .arg(switchDone ? QString() : QObject::tr("没"))
                    .arg(accidents)
                    .arg(forecasts));
        }
        if (forecastAcked && !sink.lines.contains(QStringLiteral("stop"))) {
            bar->setSoundSink(nullptr);
            return failWith(
                error,
                QObject::tr("全站总复归没有停响：%1").arg(sink.lines.join(QStringLiteral(" | "))));
        }
    }
    window->model()->ackAllVisible();
    bar->setSoundSink(nullptr);
    return true;
}

void hoverAt(SldView *sld, const QPoint &viewPos) {
    QMouseEvent move(QEvent::MouseMove, viewPos, sld->canvasViewport()->mapToGlobal(viewPos),
                     Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(sld->canvasViewport(), &move);
}

/* 主接线图的缩放与平移（用户 2026-11-17）：滚轮以鼠标处为中心放大，放大到 8 倍封顶，空白处拖动平移，
 * 拖过的松开不当点击，空白处双击和右键「全图显示」回到整图。 */
bool checkPanZoom(TaskBar *bar, QString *error) {
    SldView *sld = bar->sldView();
    QWidget *port = sld->canvasViewport();
    sld->showWholeDiagram();
    QApplication::processEvents();
    const auto wheelAt = [port](const QPoint &pos, int notches) {
        QWheelEvent wheel(QPointF(pos), QPointF(port->mapToGlobal(pos)), QPoint(),
                          QPoint(0, 120 * notches), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase,
                          false);
        QApplication::sendEvent(port, &wheel);
    };
    const auto mouse = [port](QEvent::Type type, const QPoint &pos, Qt::MouseButton button,
                              Qt::MouseButtons buttons) {
        QMouseEvent event(type, QPointF(pos), QPointF(port->mapToGlobal(pos)), button, buttons,
                          Qt::NoModifier);
        QApplication::sendEvent(port, &event);
    };
    // 找一处空白：视口里从左上往里找第一个底下没有图元的点。
    QPoint blank(-1, -1);
    for (int y = 10; y < port->height() && blank.x() < 0; y += 15) {
        for (int x = 10; x < port->width(); x += 15) {
            if (sld->elementAtViewPos(QPoint(x, y)).isEmpty()) {
                blank = QPoint(x, y);
                break;
            }
        }
    }
    const QPoint center = port->rect().center();
    if (!qFuzzyCompare(sld->zoomFactor(), 1.0)) {
        *error = QStringLiteral("主接线图开始时不是整图");
        return false;
    }
    wheelAt(center, -3);
    if (!qFuzzyCompare(sld->zoomFactor(), 1.0)) {
        *error = QStringLiteral("整图时再往小缩不应变化");
        return false;
    }
    wheelAt(center, 2);
    if (sld->zoomFactor() < 1.4) {
        *error = QStringLiteral("滚轮两格应放大约 1.44 倍，实际 %1").arg(sld->zoomFactor());
        return false;
    }
    wheelAt(center, 40);
    if (qAbs(sld->zoomFactor() - SldView::kMaxZoom) > 0.01) {
        *error = QStringLiteral("放大应封顶在 %1 倍，实际 %2").arg(SldView::kMaxZoom).arg(sld->zoomFactor());
        return false;
    }
    wheelAt(center, -10);
    if (blank.x() < 0) {
        *error = QStringLiteral("放大后找不到空白处试拖动");
        return false;
    }
    QGraphicsView *view = qobject_cast<QGraphicsView *>(port->parentWidget());
    const QPointF before = view->mapToScene(port->rect().center());
    mouse(QEvent::MouseButtonPress, blank, Qt::LeftButton, Qt::LeftButton);
    mouse(QEvent::MouseMove, blank + QPoint(40, 30), Qt::NoButton, Qt::LeftButton);
    mouse(QEvent::MouseButtonRelease, blank + QPoint(40, 30), Qt::LeftButton, Qt::NoButton);
    const QPointF after = view->mapToScene(port->rect().center());
    if ((before - after).manhattanLength() < 1.0) {
        *error = QStringLiteral("放大后在空白处拖动没有平移画面");
        return false;
    }
    QMenu *menu = sld->buildContextMenu(QString(), sld);
    QAction *whole = menu == nullptr ? nullptr : menu->findChild<QAction *>(QStringLiteral("sld.wholeDiagram"));
    if (whole == nullptr) {
        delete menu;
        *error = QStringLiteral("放大后空白处右键没有「全图显示」");
        return false;
    }
    whole->trigger();
    delete menu;
    if (!qFuzzyCompare(sld->zoomFactor(), 1.0)) {
        *error = QStringLiteral("「全图显示」没有回到整图");
        return false;
    }
    wheelAt(center, 3);
    mouse(QEvent::MouseButtonDblClick, blank, Qt::LeftButton, Qt::LeftButton);
    if (!qFuzzyCompare(sld->zoomFactor(), 1.0)) {
        *error = QStringLiteral("空白处双击没有回到整图");
        return false;
    }
    return true;
}

/* 悬停信息卡（sld-runtime 第 6 节）：鼠标在有关联的图元上停约 0.5 s 弹出，卡上有信号描述、当前值、
 * 品质、时标和这个设备的未确认告警；品质变了卡跟着变；移到没有关联的图元上不弹，移开即收。 */
bool checkHoverCard(TaskBar *bar, QString *error) {
    SldView *sld = bar->sldView();
    QString elementId;
    QString plainId;
    const arp::canvas::SceneData &scene = sld->document().sceneData();
    for (int i = 0; i < scene.bindings().size(); ++i) {
        if (scene.bindings().at(i).tableKind == arp::canvas::PointTableKind::RtDigital &&
            scene.bindings().at(i).signalId == 4) {
            elementId = scene.bindings().at(i).elementId;
        }
    }
    for (int i = 0; i < scene.elements().size() && plainId.isEmpty(); ++i) {
        const QString id = scene.elements().at(i).id;
        if (sld->describe(id).lines.isEmpty() && sld->viewPosOf(id).x() >= 0 &&
            sld->elementAtViewPos(sld->viewPosOf(id)) == id) {
            plainId = id;
        }
    }
    if (elementId.isEmpty() || plainId.isEmpty()) {
        return failWith(error, QObject::tr("样例里找不到有关联和没关联的图元"));
    }
    RecordingLiveSource &source = liveSource();
    arp::realtime::LivePoint point;
    point.value = 1.0;
    point.status = 0;
    point.timeTag = QDateTime::currentMSecsSinceEpoch();
    source.setDigital(4, point);
    AlarmEvent accident;
    accident.id = 900101;
    accident.time = QDateTime::currentDateTime();
    accident.text = QObject::tr("844 断路器 保护跳闸");
    accident.category = AlarmCategory::Accident;
    accident.signalId = 4;
    RecordingSoundSink quiet;
    bar->setSoundSink(&quiet);
    bar->deliverAlarms(QList<AlarmEvent>() << accident);
    // 等刷新器读到这一点（缺省周期 1 s）。
    waitUntil(
        [sld, elementId]() {
            const arp::canvas::ElementInfo info = sld->describe(elementId);
            return !info.lines.isEmpty() && info.lines.first().hasReading &&
                   info.lines.first().credibility == arp::canvas::Credibility::Normal;
        },
        3000);

    hoverAt(sld, sld->viewPosOf(elementId));
    if (sld->cardVisible()) {
        return failWith(error, QObject::tr("鼠标一停上去信息卡就弹出了，没有等 0.5 秒"));
    }
    QElapsedTimer waited;
    waited.start();
    if (!waitUntil([sld]() { return sld->cardVisible(); }, 2000) || waited.elapsed() < 400 ||
        sld->cardElement() != elementId) {
        return failWith(error, QObject::tr("鼠标停在有关联的图元上没有弹出信息卡"));
    }
    const QString text = sld->cardText();
    if (!text.contains(QStringLiteral("844 断路器位置")) || !text.contains(QObject::tr("正常")) ||
        !text.contains(accident.text) || !text.contains(QObject::tr("挂牌："))) {
        return failWith(error, QObject::tr("信息卡内容不全：%1").arg(text));
    }
    point.status = arp::realtime::kLiveQualityInvalid;
    point.timeTag = QDateTime::currentMSecsSinceEpoch();
    source.setDigital(4, point);
    if (!waitUntil([sld]() { return sld->cardText().contains(QObject::tr("无效")); }, 3000)) {
        return failWith(error,
                        QObject::tr("品质变成无效后信息卡没有刷新：%1").arg(sld->cardText()));
    }
    hoverAt(sld, sld->viewPosOf(plainId));
    if (sld->cardVisible() || waitUntil([sld]() { return sld->cardVisible(); }, 800)) {
        return failWith(error, QObject::tr("没有关联的图元也弹了信息卡"));
    }
    hoverAt(sld, sld->viewPosOf(elementId));
    waitUntil([sld]() { return sld->cardVisible(); }, 2000);
    hoverAt(sld, QPoint(2, 2));
    if (sld->cardVisible()) {
        return failWith(error, QObject::tr("鼠标移开后信息卡没有收起"));
    }
    point.status = 0;
    source.setDigital(4, point);
    AlarmWindow *window = bar->findChild<AlarmWindow *>(QStringLiteral("alarm.window"));
    if (window != nullptr) {
        window->model()->setFilter(AlarmCategory::Overview);
        window->model()->ackAllVisible();
    }
    bar->setSoundSink(nullptr);
    return true;
}

bool menuItemEnabled(QMenu *menu, const char *name) {
    const QAction *action =
        menu == nullptr ? nullptr : menu->findChild<QAction *>(QLatin1String(name));
    return action != nullptr && action->isEnabled();
}

/* 主接线图封锁与运行态隔离（sld-runtime 第 7 节）：正常运行态主接线图右键仅保留「封锁」「解除封锁」，
 * 不显示「置合」「置分」「人工置数…」「取消置数」，直接下发置数/取消置数也被拒绝；封锁/解除封锁可正常
 * 切换「封」标记与信息卡品质；若点在调试对点中被置数，主接线图与信息卡仍如实显示「置」标记与「置数」，
 * 置数中封锁被拒且 scada 拒绝原因写进信息区。 */
bool checkManual(TaskBar *bar, QString *error) {
    SldView *sld = bar->sldView();
    RecordingLiveSource &source = liveSource();
    QString switchId;
    const arp::canvas::SceneData &scene = sld->document().sceneData();
    for (int i = 0; i < scene.bindings().size(); ++i) {
        if (scene.bindings().at(i).tableKind == arp::canvas::PointTableKind::RtDigital &&
            scene.bindings().at(i).signalId == 4) {
            switchId = scene.bindings().at(i).elementId;
        }
    }
    const auto hasItem = [](QMenu *m, const char *name) {
        return m != nullptr && m->findChild<QAction *>(QLatin1String(name)) != nullptr;
    };
    arp::realtime::LivePoint point;
    point.value = 0.0;
    point.status = 0;
    point.timeTag = QDateTime::currentMSecsSinceEpoch();
    source.setDigital(4, point);
    bar->logout();
    QString reason;
    std::unique_ptr<QMenu> locked(sld->buildManualMenu(switchId, nullptr));
    if (locked == nullptr || hasItem(locked.get(), "manual.close") ||
        hasItem(locked.get(), "manual.open") || hasItem(locked.get(), "manual.set") ||
        hasItem(locked.get(), "manual.cancel") || menuItemEnabled(locked.get(), "manual.block") ||
        bar->requestManual(switchId, 3, 0.0, &reason)) {
        return failWith(error, QObject::tr("未登录时主接线图右键菜单含人工置数或仍允许封锁"));
    }
    QString loginError;
    bar->loginWith(QObject::tr("维护"), QString(), &loginError);
    std::unique_ptr<QMenu> menu(sld->buildManualMenu(switchId, nullptr));
    if (menu == nullptr || hasItem(menu.get(), "manual.close") ||
        hasItem(menu.get(), "manual.open") || hasItem(menu.get(), "manual.set") ||
        hasItem(menu.get(), "manual.cancel") || !menuItemEnabled(menu.get(), "manual.block") ||
        menuItemEnabled(menu.get(), "manual.unblock")) {
        return failWith(error, QObject::tr("正常运行态开关右键菜单不应含人工置数且应保留封锁/解除封锁"));
    }
    if (bar->requestManual(switchId, 1, 1.0, &reason) ||
        !reason.contains(QObject::tr("正常运行态不支持人工置数"))) {
        return failWith(error, QObject::tr("正常运行态主接线图仍允许人工置数：%1").arg(reason));
    }
    if (bar->requestManual(switchId, 2, 0.0, &reason) ||
        !reason.contains(QObject::tr("正常运行态不支持人工置数"))) {
        return failWith(error, QObject::tr("正常运行态主接线图仍允许取消置数：%1").arg(reason));
    }
    // 正常运行态封锁、解除封锁正常工作。
    if (!bar->requestManual(switchId, 3, 0.0, &reason) || source.manualState(2, 4) != 2 ||
        !waitUntil([sld, switchId]() { return sld->manualStateOf(switchId) == 2; }, 3000)) {
        return failWith(error, QObject::tr("封锁后图元上没有封锁标记：%1").arg(reason));
    }
    if (!sld->describe(switchId).lines.isEmpty() &&
        arp::canvas::qualityText(sld->describe(switchId).lines.first()) != QObject::tr("封锁")) {
        return failWith(error, QObject::tr("信息卡上没有写封锁"));
    }
    std::unique_ptr<QMenu> blockedMenu(sld->buildManualMenu(switchId, nullptr));
    if (menuItemEnabled(blockedMenu.get(), "manual.block") ||
        !menuItemEnabled(blockedMenu.get(), "manual.unblock")) {
        return failWith(error, QObject::tr("封锁后菜单的封锁/解除封锁状态不对"));
    }
    if (!bar->requestManual(switchId, 4, 0.0, &reason) ||
        !waitUntil([sld, switchId]() { return sld->manualStateOf(switchId) == 0; }, 3000)) {
        return failWith(error, QObject::tr("解除封锁后标记没有消失：%1").arg(reason));
    }

    // 模拟调试对点侧对该点置数：运行画面与信息卡仍如实提示「置」标记与「置数」，且封锁被拒并写出原因。
    arp::realtime::ManualRequest setReq;
    setReq.action = 1;
    setReq.pointType = 2;
    setReq.pointId = 4;
    setReq.value = 1.0;
    setReq.person = QObject::tr("维护");
    if (!source.requestManual(setReq, &reason) || source.manualState(2, 4) != 1 ||
        !waitUntil([sld, switchId]() { return sld->manualStateOf(switchId) == 1; }, 3000)) {
        return failWith(error, QObject::tr("调试侧置数后图元上没有置数标记：%1").arg(reason));
    }
    if (!sld->describe(switchId).lines.isEmpty() &&
        arp::canvas::qualityText(sld->describe(switchId).lines.first()) != QObject::tr("置数")) {
        return failWith(error, QObject::tr("信息卡上没有写置数"));
    }
    std::unique_ptr<QMenu> setMenu(sld->buildManualMenu(switchId, nullptr));
    if (hasItem(setMenu.get(), "manual.cancel") ||
        menuItemEnabled(setMenu.get(), "manual.block")) {
        return failWith(error, QObject::tr("置数态下主接线图菜单的封锁状态不对或误现取消置数"));
    }
    if (bar->requestManual(switchId, 3, 0.0, &reason) ||
        !bar->messageText().contains(QObject::tr("点已置数，先取消置数"))) {
        return failWith(error,
                        QObject::tr("置数中封锁没有被拒或没写原因：%1").arg(bar->messageText()));
    }
    source.m_dropManual = true;
    bar->setManualReasonLookup(
        [](int, qint64) { return QObject::tr("点已置数，先取消置数（操作记录）"); });
    if (!bar->requestManual(switchId, 3, 0.0, &reason) ||
        !bar->messageText().contains(QObject::tr("操作记录"))) {
        return failWith(
            error, QObject::tr("scada 拒绝时信息区没写操作记录的原因：%1").arg(bar->messageText()));
    }
    source.m_dropManual = false;
    arp::realtime::ManualRequest cancelReq;
    cancelReq.action = 2;
    cancelReq.pointType = 2;
    cancelReq.pointId = 4;
    cancelReq.value = 0.0;
    cancelReq.person = QObject::tr("维护");
    if (!source.requestManual(cancelReq, &reason) ||
        !waitUntil([sld, switchId]() { return sld->manualStateOf(switchId) == 0; }, 3000)) {
        return failWith(error, QObject::tr("取消置数后标记没有消失：%1").arg(reason));
    }
    return true;
}

/* 五防接到主接线图上（docs/ui/wf-client.md）：有关联遥控的开关右键有「遥控…」和「加入操作票」，
 * 遥控打开遥控确认对话框；没登录时这两项不能点；「应用功能 → 操作票」打开操作票窗口。
 * 五防配置用代码里的合成行（样例开关 844 的位置遥信 4 关联遥控 9001）。 */
bool checkWfMenu(TaskBar *bar, QString *error) {
    SldView *sld = bar->sldView();
    QString switchId;
    qint64 equipId = 0;
    const arp::canvas::SceneData &scene = sld->document().sceneData();
    for (int i = 0; i < scene.bindings().size(); ++i) {
        if (scene.bindings().at(i).tableKind == arp::canvas::PointTableKind::RtDigital &&
            scene.bindings().at(i).signalId == 4) {
            switchId = scene.bindings().at(i).elementId;
        }
    }
    for (int i = 0; i < scene.elements().size(); ++i) {
        if (scene.elements().at(i).id == switchId) {
            equipId = scene.elements().at(i).equipId;
        }
    }
    arp::wf::WfTables tables;
    arp::SYSINFOTABLE sys;
    sys.ISWFEXIST = 1;
    sys.WFTYPE = 1;
    tables.sysInfo << sys;
    arp::CFGEQUIP equip;
    equip.EQUIPID = equipId;
    equip.EQUIPNAME = QObject::tr("合成断路器");
    equip.EQUIPTYPE = 1;
    equip.STATEYXID = 4;
    tables.equips << equip;
    arp::RTDIGITAL digital;
    digital.YXSIGNALID = 4;
    digital.EQUIPID = equipId;
    digital.LINKCTRLID = 9001;
    tables.digitals << digital;
    arp::RTCONTROL control;
    control.CTRLSIGNALID = 9001;
    control.CTRLSIGNALNAME = QObject::tr("合成断路器遥控");
    control.EQUIPID = equipId;
    control.NEEDWFCHECK = 1;
    tables.controls << control;
    bar->wfService()->setTables(tables);

    bar->logout();
    std::unique_ptr<QMenu> locked(sld->buildContextMenu(switchId, nullptr));
    const QMenu *lockedTicket =
        locked == nullptr ? nullptr : locked->findChild<QMenu *>(QStringLiteral("wf.ticket"));
    if (locked == nullptr || menuItemEnabled(locked.get(), "wf.control") ||
        lockedTicket == nullptr || lockedTicket->isEnabled()) {
        return failWith(error, QObject::tr("没登录时遥控、开票的菜单项能点"));
    }
    QString loginError;
    bar->loginWith(QObject::tr("维护"), QString(), &loginError);
    std::unique_ptr<QMenu> menu(sld->buildContextMenu(switchId, nullptr));
    const QMenu *ticket =
        menu == nullptr ? nullptr : menu->findChild<QMenu *>(QStringLiteral("wf.ticket"));
    if (menu == nullptr || !menuItemEnabled(menu.get(), "wf.control") || ticket == nullptr ||
        !ticket->isEnabled() || ticket->actions().size() != 2) {
        return failWith(error, QObject::tr("开关的右键菜单没有遥控和加入操作票"));
    }
    if (!bar->openControl(switchId)) {
        return failWith(error, QObject::tr("遥控确认对话框没有打开"));
    }
    ControlDialog *dialog = sld->findChild<ControlDialog *>(QStringLiteral("control.dialog"));
    if (dialog == nullptr || dialog->lastCheck().RULEID != 0 ||
        dialog->stage() == ControlDialog::Stage::Selecting) {
        return failWith(error, QObject::tr("遥控确认对话框的状态不对"));
    }
    dialog->close();
    if (bar->openTickets() == nullptr ||
        bar->findChild<TicketWindow *>(QStringLiteral("ticket.window")) == nullptr) {
        return failWith(error, QObject::tr("操作票窗口没有打开"));
    }
    bar->wfService()->setTables(arp::wf::WfTables());
    return true;
}

/* 会话注销/降权安全回归（UI-10）：已打开的遥控确认窗在注销或切换为监视用户时，必须立刻撤销在途 SBO
 * 选择并强制关闭（含 Selecting 阶段不弹确认框），同时关闭操作票窗和挂牌窗且禁止重新打开遥控窗。 */
bool checkSessionControlSafety(TaskBar *bar, QString *error) {
    class StepRecorder : public ControlCommandWriter {
    public:
        bool write(const wf::ControlOrder &order, qint64 controlStep, qint64 *requestId,
                   QString *writeError) override {
            Q_UNUSED(writeError);
            orders.append(qMakePair(order, controlStep));
            *requestId = 8000 + orders.size();
            requestIds.append(*requestId);
            return true;
        }
        QList<QPair<wf::ControlOrder, qint64> > orders;
        QList<qint64> requestIds;
    };

    SldView *sld = bar->sldView();
    QString switchId;
    qint64 equipId = 0;
    const arp::canvas::SceneData &scene = sld->document().sceneData();
    for (int i = 0; i < scene.bindings().size(); ++i) {
        if (scene.bindings().at(i).tableKind == arp::canvas::PointTableKind::RtDigital &&
            scene.bindings().at(i).signalId == 4) {
            switchId = scene.bindings().at(i).elementId;
        }
    }
    for (int i = 0; i < scene.elements().size(); ++i) {
        if (scene.elements().at(i).id == switchId) {
            equipId = scene.elements().at(i).equipId;
        }
    }
    arp::wf::WfTables tables;
    arp::SYSINFOTABLE sys;
    sys.ISWFEXIST = 0;
    tables.sysInfo << sys;
    arp::CFGEQUIP equip;
    equip.EQUIPID = equipId;
    equip.EQUIPNAME = QObject::tr("合成断路器");
    equip.EQUIPTYPE = 1;
    equip.STATEYXID = 4;
    tables.equips << equip;
    arp::RTDIGITAL digital;
    digital.YXSIGNALID = 4;
    digital.EQUIPID = equipId;
    digital.LINKCTRLID = 9001;
    tables.digitals << digital;
    arp::RTCONTROL control;
    control.CTRLSIGNALID = 9001;
    control.CTRLSIGNALNAME = QObject::tr("合成断路器遥控");
    control.EQUIPID = equipId;
    control.NEEDWFCHECK = 0;
    tables.controls << control;

    ControlCommandWriter *const prevWriter = bar->wfService()->writer();
    ControlResultSource *const prevResults = bar->wfService()->results();
    StepRecorder recorder;
    MemoryResultSource results;
    bar->wfService()->setTables(tables);
    bar->wfService()->setWriter(&recorder);
    bar->wfService()->setResults(&results);

    const QByteArray prevEnv = qgetenv("ARP_CLIENT_SAMPLE_PASSWORD");
    const QString randomSecret = QUuid::createUuid().toString();
    qputenv("ARP_CLIENT_SAMPLE_PASSWORD", randomSecret.toUtf8());

    const auto restoreAll = [&]() {
        if (prevEnv.isNull()) {
            qunsetenv("ARP_CLIENT_SAMPLE_PASSWORD");
        } else {
            qputenv("ARP_CLIENT_SAMPLE_PASSWORD", prevEnv);
        }
        bar->wfService()->setWriter(prevWriter);
        bar->wfService()->setResults(prevResults);
        bar->wfService()->setTables(arp::wf::WfTables());
    };

    // 1. 遥控预置返校成功（Selected）后注销：立刻补发撤销选择并关闭遥控窗与操作票窗。
    QString loginError;
    if (!bar->loginWith(QObject::tr("维护"), QString(), &loginError)) {
        restoreAll();
        return failWith(error, QObject::tr("维护用户登录失败：%1").arg(loginError));
    }
    TicketWindow *ticketWin = bar->openTickets();
    if (!bar->openControl(switchId)) {
        restoreAll();
        return failWith(error, QObject::tr("维护用户无法打开遥控确认窗"));
    }
    QPointer<ControlDialog> dlg(sld->findChild<ControlDialog *>(QStringLiteral("control.dialog")));
    if (dlg.isNull()) {
        restoreAll();
        return failWith(error, QObject::tr("找不到已打开的遥控确认窗"));
    }
    dlg->setOperType(arp::wf::kOperTypeOpen);
    dlg->people()->fill(QString(), QObject::tr("值班员"), randomSecret);
    QString ctrlErr;
    if (!dlg->select(&ctrlErr) ||
        !waitUntil([dlg]() { return !dlg.isNull() && dlg->stage() == ControlDialog::Stage::Selecting; },
                   2000) ||
        recorder.orders.size() != 1 || recorder.orders.at(0).second != controlStepSelect()) {
        restoreAll();
        return failWith(error, QObject::tr("遥控预置选择未发出：%1").arg(ctrlErr));
    }
    ControlOutcome okSel;
    okSel.CTRLSIGNALID = 9001;
    okSel.controlStep = controlStepSelect();
    okSel.requestId = recorder.requestIds.at(0);
    okSel.resultCode = 0;
    results.push(okSel);
    if (!waitUntil([dlg]() { return !dlg.isNull() && dlg->canExecute(); }, 2000)) {
        restoreAll();
        return failWith(error, QObject::tr("遥控未进入返校成功状态"));
    }

    bar->logout();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QApplication::processEvents();
    if (!dlg.isNull() && dlg->isVisible()) {
        restoreAll();
        return failWith(error, QObject::tr("注销后已打开的遥控确认窗未关闭"));
    }
    if (recorder.orders.size() != 2 || recorder.orders.at(1).second != controlStepCancel()) {
        restoreAll();
        return failWith(error, QObject::tr("注销关闭已预置遥控窗时未补发撤销选择"));
    }
    if (ticketWin != nullptr && ticketWin->isVisible()) {
        restoreAll();
        return failWith(error, QObject::tr("注销后操作票窗未关闭"));
    }
    if (bar->openControl(switchId)) {
        restoreAll();
        return failWith(error, QObject::tr("未登录时仍允许打开遥控确认窗"));
    }

    // 2. 在 Selecting（等返校）阶段直接切换降权为监视用户：不弹关闭确认框，补发撤销并关闭遥控/挂牌/操作票窗。
    recorder.orders.clear();
    recorder.requestIds.clear();
    if (!bar->loginWith(QObject::tr("维护"), QString(), &loginError)) {
        restoreAll();
        return failWith(error, QObject::tr("维护用户二次登录失败：%1").arg(loginError));
    }
    ticketWin = bar->openTickets();
    if (!bar->openControl(switchId)) {
        restoreAll();
        return failWith(error, QObject::tr("第二次打开遥控确认窗失败"));
    }
    QPointer<ControlDialog> dlg2(sld->findChild<ControlDialog *>(QStringLiteral("control.dialog")));
    QPointer<PlaceSignDialog> signDlg(
        new PlaceSignDialog(bar->wfService(), equipId, QString(), QPointF(), sld));
    signDlg->setAttribute(Qt::WA_DeleteOnClose, true);
    signDlg->setAttribute(Qt::WA_DontShowOnScreen, true);
    signDlg->open();
    if (dlg2.isNull()) {
        restoreAll();
        return failWith(error, QObject::tr("第二次找不到遥控确认窗"));
    }
    dlg2->setOperType(arp::wf::kOperTypeOpen);
    dlg2->people()->fill(QString(), QObject::tr("值班员"), randomSecret);
    if (!dlg2->select(&ctrlErr) ||
        !waitUntil([dlg2]() { return !dlg2.isNull() && dlg2->stage() == ControlDialog::Stage::Selecting; },
                   2000)) {
        restoreAll();
        return failWith(error, QObject::tr("第二次遥控预置选择失败：%1").arg(ctrlErr));
    }

    if (!bar->loginWith(QObject::tr("监视"), QString(), &loginError)) {
        restoreAll();
        return failWith(error, QObject::tr("切换监视用户失败：%1").arg(loginError));
    }
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QApplication::processEvents();
    if ((!dlg2.isNull() && dlg2->isVisible()) || (!signDlg.isNull() && signDlg->isVisible()) ||
        (ticketWin != nullptr && ticketWin->isVisible())) {
        restoreAll();
        return failWith(error, QObject::tr("降权为监视用户后遥控/挂牌/操作票窗未全部关闭"));
    }
    if (recorder.orders.size() != 2 || recorder.orders.at(1).second != controlStepCancel()) {
        restoreAll();
        return failWith(error, QObject::tr("降权关闭等返校遥控窗时未补发撤销选择"));
    }
    if (bar->openControl(switchId)) {
        restoreAll();
        return failWith(error, QObject::tr("监视用户仍允许打开遥控确认窗"));
    }

    bar->loginWith(QObject::tr("维护"), QString(), &loginError);
    restoreAll();
    return true;
}

/* 开始菜单（NS3000 版式）：横幅、系统运行、应用功能、维护工具、调试工具、用户登录、退出系统。 */
bool checkStartMenu(TaskBar *bar, QString *error)
{
    const QList<QAction *> actions = bar->startMenu()->actions();
    QStringList titles;
    for (int i = 0; i < actions.size(); ++i) {
        if (!actions.at(i)->isSeparator() && !actions.at(i)->text().isEmpty()) {
            titles.append(actions.at(i)->text());
        }
    }
    const QStringList wanted = QStringList() << QObject::tr("系统运行") << QObject::tr("应用功能")
                                             << QObject::tr("维护工具") << QObject::tr("调试工具");
    for (int i = 0; i < wanted.size(); ++i) {
        if (!titles.contains(wanted.at(i))) {
            return failWith(error, QObject::tr("开始菜单缺少 %1").arg(wanted.at(i)));
        }
    }
    if (!titles.contains(QObject::tr("退出系统"))
        || (!titles.contains(QObject::tr("用户登录")) && !titles.contains(QObject::tr("用户注销")))) {
        return failWith(error, QObject::tr("开始菜单缺少登录或退出"));
    }
    // 「关于」：程序名、版本、编译时间、Qt 版本（arp_client 链了编译时间，不会是「未记录」）。
    if (bar->findChild<QAction *>(QStringLiteral("menu.about")) == nullptr) {
        return failWith(error, QObject::tr("开始菜单缺少「关于」"));
    }
    const QString about =
        arp::ui::aboutText(QObject::tr("运行主程序"), QStringLiteral("arp_client"), QString());
    if (!about.contains(QStringLiteral("arp_client")) || !about.contains(QObject::tr("编译时间："))
        || about.contains(QObject::tr("未记录")) || !about.contains(QStringLiteral("Qt"))) {
        return failWith(error, QObject::tr("「关于」的内容不对：%1").arg(about));
    }
    const QLabel *clock = bar->findChild<QLabel *>(QStringLiteral("taskbar.clock"));
    if (clock == nullptr || !QRegularExpression(QStringLiteral("^\\d{2}-\\d{2}-\\d{2} \\d{2}:\\d{2}:\\d{2}$"))
                                 .match(clock->text()).hasMatch()) {
        return failWith(error, QObject::tr("时钟格式不是 yy-MM-dd HH:mm:ss"));
    }
    return true;
}

/* 登录共享：订阅方连上任务栏的通道，登录后收到用户，注销后收到未登录。 */
bool checkSessionPublish(TaskBar *bar, QString *error)
{
    arp::ui::SessionSubscriber subscriber;
    subscriber.setChannelName(bar->sessionChannel());
    subscriber.start();
    QString loginError;
    bar->logout();
    if (!bar->loginWith(QObject::tr("维护"), QString(), &loginError)) {
        return failWith(error, loginError);
    }
    QElapsedTimer timer;
    timer.start();
    while (!subscriber.session().isLoggedIn() && timer.elapsed() < 3000) {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    if (subscriber.session().userName() != QObject::tr("维护")) {
        return failWith(error, QObject::tr("组态工具一侧没有收到任务栏的登录"));
    }
    bar->logout();
    timer.restart();
    while (subscriber.session().isLoggedIn() && timer.elapsed() < 3000) {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    if (subscriber.session().isLoggedIn()) {
        return failWith(error, QObject::tr("任务栏注销后组态工具一侧仍是登录状态"));
    }
    bar->loginWith(QObject::tr("维护"), QString(), &loginError);
    return true;
}

/* 历史查询：告警窗「历史查询」按当前分类打开事件页（类别、级别照 history_link.h 的对照表）；
 * 双击事件时主接线图框出绑这个点的第一个图元，没有图元用到这个点时在事件页底说明。 */
bool checkHistoryLink(TaskBar *bar, QString *error) {
    typedef arp::history::EventCategory E;
    QList<E> categories;
    arp::history::EventLevel level = arp::history::EventLevel::Any;
    historyFilterFor(AlarmCategory::Overview, &categories, &level);
    const bool overview = categories.size() == 7 && level == arp::history::EventLevel::Any;
    historyFilterFor(AlarmCategory::Protection, &categories, &level);
    const bool protection = categories == (QList<E>() << E::Protection << E::SelfCheck);
    historyFilterFor(AlarmCategory::Accident, &categories, &level);
    const bool accident = categories == (QList<E>() << E::Cos << E::Soe) &&
                          level == arp::history::EventLevel::Accident;
    if (!overview || !protection || !accident) {
        return failWith(error, QObject::tr("告警窗分类到历史查询类别的对照不对"));
    }
    AlarmWindow *alarms = bar->findChild<AlarmWindow *>();
    QAction *history = alarms->findChild<QAction *>(QStringLiteral("alarm.history"));
    if (history == nullptr || !history->isEnabled()) {
        return failWith(error, QObject::tr("告警窗的「历史查询」不可用"));
    }
    alarms->model()->setFilter(AlarmCategory::Soe);
    history->trigger();
    arp::history::HistoryWindow *window = bar->findChild<arp::history::HistoryWindow *>();
    if (window == nullptr || window->eventPage()->categories() != (QList<E>() << E::Soe)) {
        return failWith(error, QObject::tr("从告警窗 SOE 分类打开的历史查询没有只勾 SOE"));
    }
    alarms->model()->setFilter(AlarmCategory::Overview);
    const QList<arp::canvas::ElementBinding> bindings = arp::canvas::compileBindings(
        bar->sldView()->document().sceneData(), arp::canvas::RuntimeCatalog());
    qint64 point = 0;
    for (int i = 0; i < bindings.size() && point == 0; ++i) {
        if (bindings.at(i).kind == arp::canvas::RuntimeKind::Switch) {
            point = bindings.at(i).closedPointId;
        }
    }
    QString element;
    for (int i = 0; i < bindings.size() && element.isEmpty() && point > 0; ++i) {
        const arp::canvas::ElementBinding &b = bindings.at(i);
        if (b.closedPointId == point || b.openPointId == point || b.tagPointId == point ||
            b.hidePointId == point) {
            element = b.elementId;
        }
    }
    const int digital = static_cast<int>(arp::history::PointKind::Digital);
    bar->locateFromHistory(digital, point);
    if (element.isEmpty() || bar->sldView()->framedElement() != element) {
        return failWith(error, QObject::tr("双击遥信事件后主接线图没有框出图元 %1").arg(element));
    }
    bar->locateFromHistory(digital, 987654321);
    if (window->eventPage()->statusText() != QObject::tr("没有画面用到这个点")) {
        return failWith(
            error,
            QObject::tr("没有图元用到的点没有说明：%1").arg(window->eventPage()->statusText()));
    }
    // 操作记录（遥控号）：框出关联这个遥控的遥控按钮；没有图元关联的遥控照样说明。
    const arp::canvas::Document original = bar->sldView()->document();
    arp::canvas::Document withControl = original;
    arp::canvas::SceneData &scene = withControl.sceneData();
    arp::canvas::Element button;
    button.id = QStringLiteral("check.control");
    button.layerId = scene.layers().isEmpty() ? QString() : scene.layers().first().id;
    button.graId = arp::symbols::SymbolKindRemoteControl;
    button.x = 60.0;
    button.y = 60.0;
    scene.elements().append(button);
    arp::canvas::PointBinding ctrl;
    ctrl.elementId = button.id;
    ctrl.tableKind = arp::canvas::PointTableKind::RtControl;
    ctrl.signalId = 4321;
    scene.setBinding(ctrl);
    bar->sldView()->showDocument(withControl);
    const int control = static_cast<int>(arp::history::PointKind::Control);
    bar->locateFromHistory(control, 4321);
    const QString framed = bar->sldView()->framedElement();
    bar->locateFromHistory(control, 98765);
    const QString notice = window->eventPage()->statusText();
    bar->sldView()->showDocument(original);
    if (framed != button.id) {
        return failWith(error, QObject::tr("双击操作记录后主接线图没有框出关联遥控 4321 的按钮：%1")
                                   .arg(framed));
    }
    if (notice != QObject::tr("没有画面用到这个点")) {
        return failWith(error, QObject::tr("没有图元关联的遥控没有说明：%1").arg(notice));
    }
    return true;
}

/* 历史与曲线合并查询：同一窗口含「采样值」「事件」「曲线查询」三页签；「转到曲线」和主接线图遥测右键「曲线」
 * 都在同一窗口内切到「曲线查询」页签。 */
bool checkTrendLink(TaskBar *bar, QString *error) {
    arp::history::HistoryWindow *history = bar->openHistory();
    if (history->trendWidget() == nullptr || history->tabWidget()->count() != 3) {
        return failWith(error, QObject::tr("历史查询与曲线查询未合并为同一三页签窗口"));
    }
    QPushButton *toCurve = history->findChild<QPushButton *>(QStringLiteral("history.toCurve"));
    if (toCurve == nullptr || toCurve->isHidden()) {
        return failWith(error, QObject::tr("历史查询没有显示「转到曲线」"));
    }
    emit history->curveRequested(QList<qint64>(), QDateTime::currentDateTime().addDays(-1),
                                 QDateTime::currentDateTime(), 0);
    if (history->tabWidget()->currentWidget() != history->trendWidget()) {
        return failWith(error, QObject::tr("「转到曲线」没有切换到同窗曲线查询页签"));
    }
    const QList<arp::canvas::ElementBinding> bindings = arp::canvas::compileBindings(
        bar->sldView()->document().sceneData(), arp::canvas::RuntimeCatalog());
    QString telemetry;
    for (int i = 0; i < bindings.size() && telemetry.isEmpty(); ++i) {
        if (bindings.at(i).kind == arp::canvas::RuntimeKind::Telemetry &&
            bindings.at(i).analogPointId > 0) {
            telemetry = bindings.at(i).elementId;
        }
    }
    QMenu *menu = bar->sldView()->buildContextMenu(telemetry, bar);
    QAction *curve =
        menu == nullptr ? nullptr : menu->findChild<QAction *>(QStringLiteral("sld.curve"));
    if (telemetry.isEmpty() || curve == nullptr) {
        delete menu;
        return failWith(error, QObject::tr("遥测图元 %1 的右键菜单没有「曲线」").arg(telemetry));
    }
    curve->trigger();
    arp::trend::TrendWindow *trend =
        qobject_cast<arp::trend::TrendWindow *>(history->trendWidget());
    const QString status =
        trend != nullptr ? trend->findChild<QLabel *>(QStringLiteral("trend.status"))->text()
                         : QString();
    delete menu;
    if (!status.contains(QObject::tr("没有"))) {
        return failWith(error, QObject::tr("没有历史登记的点打开曲线时没有说明：%1").arg(status));
    }
    return true;
}

/* 统一组件：报表、报文监视、历史与曲线查询也打开后，全部窗口零样式表、整程序纸面调色板，工具条按钮都有悬停文字。 */
bool checkUnifiedUi(TaskBar *bar, QString *error) {
    const char *windows[] = {"menu.report", "menu.protocol", "menu.history"};
    for (int i = 0; i < 3; ++i) {
        QAction *open = bar->findChild<QAction *>(QLatin1String(windows[i]));
        if (open == nullptr) {
            return failWith(error, QObject::tr("开始菜单缺少：%1").arg(QLatin1String(windows[i])));
        }
        open->trigger();
    }
    bar->openTrend();
    QApplication::processEvents();
    if (bar->findChild<arp::realtime::Window *>() == nullptr || !qApp->styleSheet().isEmpty()) {
        return failWith(error, QObject::tr("界面使用了样式表"));
    }
    const QWidgetList widgets = QApplication::allWidgets();
    for (int i = 0; i < widgets.size(); ++i) {
        if (!widgets.at(i)->styleSheet().isEmpty()) {
            return failWith(error,
                            QObject::tr("界面使用了样式表：%1").arg(widgets.at(i)->objectName()));
        }
        const ui::ToolBar *toolBar = qobject_cast<ui::ToolBar *>(widgets.at(i));
        const QList<QAction *> actions =
            toolBar != nullptr ? toolBar->actions() : QList<QAction *>();
        for (int k = 0; k < actions.size(); ++k) {
            const QString tip = actions.at(k)->toolTip();
            const bool button = !actions.at(k)->isSeparator() &&
                                qobject_cast<QWidgetAction *>(actions.at(k)) == nullptr;
            if (button && (tip.isEmpty() || tip.contains(QLatin1Char('&')))) {
                return failWith(
                    error, QObject::tr("工具条按钮没有悬停文字：%1").arg(actions.at(k)->text()));
            }
        }
    }
    if (!ui::Palette::isPaper(qApp->palette())) {
        return failWith(error, QObject::tr("运行程序没有用统一的纸面调色板"));
    }
    return true;
}

QString findSqliteDriverForCheck()
{
    const QDir bin(QCoreApplication::applicationDirPath());
    const char *candidates[] = {
        "arp_db_sqlite.dll",
        "libarp_db_sqlite.so",
        "arp_db_sqlite.so",
        "../lib/libarp_db_sqlite.so",
        "../lib/arp_db_sqlite.so",
        "libarp_db_sqlite.dylib"
    };
    for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); ++i) {
        const QString candidate = QDir::cleanPath(bin.filePath(QLatin1String(candidates[i])));
        if (QFileInfo::exists(candidate)) {
            return candidate;
        }
    }
    return QString();
}

bool createClientConfigWatchTables(arp::db::Database &db, QString *error)
{
    const char *ddls[] = {
        "CREATE TABLE \"CFGMODIFYINDEXLOG\" (\"ID\" NUMERIC NOT NULL, \"INDEXID\" NUMERIC NOT NULL,"
        " \"MODIFYTIME\" TEXT, \"MODIFYCONTENT\" TEXT, \"SAVEHISTORY\" NUMERIC, \"MODIFYUSER\" TEXT,"
        " \"SAVEUSER\" TEXT, \"INDEXTYPE\" NUMERIC)",
        "CREATE TABLE \"CFGMODIFYLOG\" (\"ID\" NUMERIC NOT NULL, \"INDEXID\" NUMERIC NOT NULL,"
        " \"TABLETYPE\" NUMERIC NOT NULL, \"RECORDID\" NUMERIC NOT NULL, \"CONTENTBEFORE\" TEXT,"
        " \"CONTENTAFTER\" TEXT, \"RES\" TEXT)",
        "CREATE TABLE \"RTMODIFYONLINE\" (\"ID\" NUMERIC PRIMARY KEY, \"TABLETYPE\" NUMERIC,"
        " \"TABLENAME\" TEXT, \"RECORDID\" NUMERIC, \"MODIFYTIME\" TEXT,"
        " \"UPDATEDBVERSION\" NUMERIC, \"MODIFYTYPE\" NUMERIC, \"DBTYPE\" NUMERIC)",
        "CREATE TABLE \"TABLEMODIFYTIME\" (\"TABLEID\" NUMERIC, \"TABLENAME\" TEXT,"
        " \"MODIFYTIME\" TEXT)",
        "CREATE TABLE \"DBMODIFYVERSION\" (\"ID\" NUMERIC, \"MODIFYFLAG\" NUMERIC,"
        " \"DBVERSION\" TEXT, \"MODIFYRESULT\" NUMERIC)",
        "CREATE TABLE \"PICFILEINFO\" (\"PICID\" NUMERIC PRIMARY KEY, \"PICFILENAME\" TEXT,"
        " \"PICVERSIONINFO\" TEXT, \"LASTSAVETIME\" TEXT, \"SITEID\" NUMERIC, \"PICTYPE\" NUMERIC,"
        " \"CONTENT\" BLOB, \"QTCONTENT\" BLOB)",
        "CREATE TABLE \"SCENEFILEINFO\" (\"PICID\" NUMERIC PRIMARY KEY, \"PICNAME\" TEXT,"
        " \"SITEID\" NUMERIC, \"PICTYPE\" NUMERIC, \"CONTENT\" BLOB, \"LASTSAVETIME\" TEXT)",
        "CREATE TABLE \"STDVALUNIT\" (\"VALUNITID\" NUMERIC PRIMARY KEY, \"VALUNITNAME\" TEXT,"
        " \"TAGINFO\" TEXT)",
        "CREATE TABLE \"CFGSITE\" (\"SITEID\" NUMERIC, \"SITENAME\" TEXT, \"SITETYPE\" NUMERIC,"
        " \"SITEPARA\" NUMERIC, \"GDJNAME\" TEXT)",
        "CREATE TABLE \"CFGBAY\" (\"BAYID\" NUMERIC, \"BAYNAME\" TEXT, \"SITEID\" NUMERIC,"
        " \"ABNORMALFLASHFLAG\" NUMERIC, \"PT\" NUMERIC, \"CT\" NUMERIC,"
        " \"BREAKEROPENALARMMSG\" TEXT, \"BAYWFLOCKYXID\" NUMERIC)",
        "CREATE TABLE \"CFGEQUIP\" (\"EQUIPID\" NUMERIC, \"EQUIPNAME\" TEXT, \"BAYID\" NUMERIC,"
        " \"SEQINBAY\" NUMERIC, \"EQUIPTYPE\" NUMERIC, \"EQUIPMONLABEL\" TEXT,"
        " \"EQUIPDISPLABEL\" TEXT, \"CLOSETOTALSUM\" NUMERIC, \"TRIPTOTALSUM\" NUMERIC,"
        " \"FAULTTRIPTOTALSUM\" NUMERIC, \"CHECKSUM\" NUMERIC, \"USINGSTARTTIME\" TEXT,"
        " \"PRODUCER\" TEXT, \"MODEL\" TEXT, \"SN\" NUMERIC, \"FACTORYDATE\" TEXT,"
        " \"CLOSESUM\" NUMERIC, \"TRIPSUM\" NUMERIC, \"FAULTTRIPSUM\" NUMERIC,"
        " \"LASTCHECKTIME\" TEXT, \"ABNORMALFLASHFLAG\" NUMERIC, \"VOLTID\" NUMERIC,"
        " \"PROPERTY\" NUMERIC, \"WFEQUIPSN\" TEXT, \"STATEYXID\" NUMERIC,"
        " \"SHOWRUNTIMELINKYCID\" NUMERIC, \"REALTIMEINSPECTONFLAG\" NUMERIC,"
        " \"EQUIPRUNWARNTIME\" NUMERIC, \"EQUIPRUNWARNLINKYXID\" NUMERIC,"
        " \"ACCUMULATERUNTIME\" NUMERIC, \"LASTSTATISTICTIME\" TEXT,"
        " \"LASTSTATISTICEQUIPSTATE\" NUMERIC, \"APPENDINFO1\" TEXT, \"APPENDINFO2\" TEXT,"
        " \"SPECIALDXEQUIPID\" NUMERIC, \"RELATEDDKEQUIPID\" NUMERIC, \"MAINEQUIPFLAG\" NUMERIC,"
        " \"PATROLEQUIPFLAG\" NUMERIC, \"LINKUNITID\" NUMERIC)",
        "CREATE TABLE \"RTDIGITAL\" (\"YXSIGNALID\" NUMERIC, \"YXSIGNALNAME\" TEXT,"
        " \"SITEID\" NUMERIC, \"BAYID\" NUMERIC, \"EQUIPID\" NUMERIC, \"PROPERTY\" NUMERIC,"
        " \"TYPE\" NUMERIC, \"NODEALIAID\" NUMERIC, \"UNITID\" NUMERIC, \"UNITMODELID\" NUMERIC,"
        " \"POINTTYPE\" NUMERIC, \"POINTID\" NUMERIC, \"CLOSEPOINTID\" NUMERIC,"
        " \"OPENPOINTID\" NUMERIC, \"CTRLBYTE\" NUMERIC, \"ALARMFLAGOPEN\" NUMERIC,"
        " \"ALARMFLAGCLOSE\" NUMERIC, \"ALARMOPENPICID\" NUMERIC, \"ALARMCLOSEPICID\" NUMERIC,"
        " \"ALARMOPENMSG\" TEXT, \"ALARMCLOSEMSG\" TEXT, \"LINKCTRLID\" NUMERIC,"
        " \"CALCID\" NUMERIC, \"SEQINNODE\" NUMERIC, \"CLOSESEQINNODE\" NUMERIC,"
        " \"OPENSEQINNODE\" NUMERIC, \"VALUEOLD\" NUMERIC, \"REALVALUE\" NUMERIC,"
        " \"DVALUE\" NUMERIC, \"STATUS\" NUMERIC, \"ABNORMALTIMES\" NUMERIC,"
        " \"CURRENTTIMETAG\" TEXT, \"ALWAYSONOFF\" NUMERIC, \"OPENALWAYSONOFF\" NUMERIC,"
        " \"CLOSEALWAYSONOFF\" NUMERIC, \"ALARMCLOSECLOSEMSG\" TEXT, \"ALARMOPENOPENMSG\" TEXT,"
        " \"FILTERCOS\" NUMERIC, \"FILTERSOE\" NUMERIC, \"REALARMFLAG\" NUMERIC,"
        " \"SMSSENDFLAG\" NUMERIC, \"KEEPFROMCLOSETOOTHER\" NUMERIC,"
        " \"KEEPFROMOPENTOOTHER\" NUMERIC, \"SETVALUE\" NUMERIC, \"WFSTATUS\" NUMERIC,"
        " \"ALARMSIGNALTYPE\" NUMERIC, \"ALARMDELAYTIMER\" NUMERIC, \"ALARMTRIGGER\" NUMERIC,"
        " \"NOFILTERSETTINGCOUNT\" NUMERIC, \"COUNTSHOWLINKYCID\" NUMERIC,"
        " \"DELAYALARMONFLAG\" NUMERIC, \"FILTERALARMONFLAG\" NUMERIC,"
        " \"RELATIONFAULTYX\" NUMERIC, \"SPECCOMPSIGID\" NUMERIC, \"MMSVARNAME\" TEXT,"
        " \"UNITLOGICID\" NUMERIC, \"FUN\" NUMERIC, \"INF\" NUMERIC, \"CLOSEFUN\" NUMERIC,"
        " \"CLOSEINF\" NUMERIC, \"OPENFUN\" NUMERIC, \"OPENINF\" NUMERIC, \"CPUADR\" NUMERIC,"
        " \"CLOSECPUADR\" NUMERIC, \"OPENCPUADR\" NUMERIC, \"SHORTADDR61850\" TEXT)",
        "CREATE TABLE \"RTANALOG\" (\"YCSIGNALID\" NUMERIC, \"YCSIGNALNAME\" TEXT,"
        " \"SITEID\" NUMERIC, \"BAYID\" NUMERIC, \"EQUIPID\" NUMERIC, \"PROPERTY\" NUMERIC,"
        " \"SIGNALGRADE\" NUMERIC, \"TYPE\" NUMERIC, \"NODEALIAID\" NUMERIC, \"UNITID\" NUMERIC,"
        " \"UNITMODELID\" NUMERIC, \"POINTID\" NUMERIC, \"ALARMAVAILBLE\" NUMERIC,"
        " \"ALARMTOP\" NUMERIC, \"ALARMTOPDEATH\" NUMERIC, \"ALARMBOTTOM\" NUMERIC,"
        " \"ALARMBOTTOMDEATH\" NUMERIC, \"ALARMGRADE\" NUMERIC, \"ALARMHITOP\" NUMERIC,"
        " \"ALARMHITOPDEATH\" NUMERIC, \"ALARMLOWBOTTOM\" NUMERIC,"
        " \"ALARMLOWBOTTOMDEATH\" NUMERIC, \"ALARMCHANGEVALUE\" NUMERIC, \"ALARMPICID\" NUMERIC,"
        " \"ALARMFLASHFLAG\" NUMERIC, \"PTORCT\" NUMERIC, \"TIMESPARA\" NUMERIC,"
        " \"ADDPARA\" NUMERIC, \"SIGUNITNAMEID\" NUMERIC, \"SENSITY\" NUMERIC,"
        " \"CALCID\" NUMERIC, \"STOREMODE\" NUMERIC, \"STOREPERIOD\" NUMERIC,"
        " \"SEQINNODE\" NUMERIC, \"VALUEOLD\" NUMERIC, \"REALVALUE\" NUMERIC, \"DVALUE\" NUMERIC,"
        " \"STATUS\" NUMERIC, \"BREAKLIMIT\" NUMERIC, \"ABNORMALTIMES\" NUMERIC,"
        " \"CURRENTTIMETAG\" TEXT, \"LINKCTRLID\" NUMERIC, \"SCALE\" NUMERIC, \"SCOPE\" NUMERIC,"
        " \"YCMAXVALUE\" NUMERIC, \"YCPROPERTYNAME\" TEXT, \"ALARMDELAYTIMER\" NUMERIC,"
        " \"LOWVOLTRATING\" NUMERIC, \"CHANGELESSONFLAG\" NUMERIC, \"MMSVARNAME\" TEXT,"
        " \"UNITLOGICID\" NUMERIC, \"FUN\" NUMERIC, \"INF\" NUMERIC, \"YCSN\" TEXT,"
        " \"CPUADR\" NUMERIC, \"LINKYSID\" NUMERIC, \"SHORTADDR61850\" TEXT)",
        "CREATE TABLE \"RTCONTROL\" (\"CTRLSIGNALID\" NUMERIC, \"CTRLSIGNALNAME\" TEXT,"
        " \"SITEID\" NUMERIC, \"BAYID\" NUMERIC, \"EQUIPID\" NUMERIC, \"NODEALIAID\" NUMERIC,"
        " \"UNITID\" NUMERIC, \"UNITMODELID\" NUMERIC, \"CLOSEPOINTID\" NUMERIC,"
        " \"TRIPPOINTID\" NUMERIC, \"STOPPOINTID\" NUMERIC, \"CONTROLTYPE\" NUMERIC,"
        " \"OPERTYPE\" NUMERIC, \"CONDITIONEXPID\" NUMERIC, \"CLOSEDESCRIPTION\" TEXT,"
        " \"TRIPDESCRIPTION\" TEXT, \"SETTINGVALUE\" NUMERIC, \"CLOSESEQINNODE\" NUMERIC,"
        " \"TRIPSEQINNODE\" NUMERIC, \"STOPSEQINNODE\" NUMERIC, \"NEEDCHECKSTATE\" NUMERIC,"
        " \"NEEDWFCHECK\" NUMERIC, \"YKALLOWSTOP\" NUMERIC, \"WFINVALIDYK\" NUMERIC,"
        " \"MMSVARNAME\" TEXT, \"CHANNELTYPE\" NUMERIC, \"UNITLOGICID\" NUMERIC,"
        " \"CLOSEFUN\" NUMERIC, \"CLOSEINF\" NUMERIC, \"TRIPFUN\" NUMERIC, \"TRIPINF\" NUMERIC,"
        " \"STOPFUN\" NUMERIC, \"STOPINF\" NUMERIC, \"CLOSECPUADR\" NUMERIC,"
        " \"TRIPCPUADR\" NUMERIC, \"STOPCPUADR\" NUMERIC, \"SHORTADDR61850\" TEXT,"
        " \"CLOSERULEID\" NUMERIC, \"TRIPRULEID\" NUMERIC, \"YTSTOPMMSVARNAME\" TEXT)",
        "CREATE TABLE \"RTPOWER\" (\"YMSIGNALID\" NUMERIC, \"YMSIGNALNAME\" TEXT,"
        " \"SITEID\" NUMERIC, \"BAYID\" NUMERIC, \"EQUIPID\" NUMERIC, \"NODEALIAID\" NUMERIC,"
        " \"UNITID\" NUMERIC, \"UNITMODELID\" NUMERIC, \"POINTID\" NUMERIC, \"PROPERTY\" NUMERIC,"
        " \"TYPE\" NUMERIC, \"INITVALUE\" NUMERIC, \"MAXVALUE\" NUMERIC, \"PTORCT\" NUMERIC,"
        " \"TIMESPARA\" NUMERIC, \"ADDPARA\" NUMERIC, \"SIGUNITNAMEID\" NUMERIC,"
        " \"SENSITY\" NUMERIC, \"CALCID\" NUMERIC, \"STOREMODE\" NUMERIC,"
        " \"STOREPERIOD\" NUMERIC, \"SEQINNODE\" NUMERIC, \"VALUEOLD\" NUMERIC,"
        " \"REALVALUE\" NUMERIC, \"DVALUE\" NUMERIC, \"CUMULATEVALUE\" NUMERIC,"
        " \"STATUS\" NUMERIC, \"CURRENTTIMETAG\" TEXT, \"SCALE\" NUMERIC, \"MMSVARNAME\" TEXT,"
        " \"UNITLOGICID\" NUMERIC, \"SHORTADDR61850\" TEXT)",
        "CREATE TABLE \"RTCALCULATION\" (\"ID\" NUMERIC, \"SIGNALTYPE\" NUMERIC,"
        " \"SIGNALID\" NUMERIC, \"SITEID\" NUMERIC, \"FORMULA\" TEXT)",
        "CREATE TABLE \"ARPSET\" (\"YSSIGNALID\" NUMERIC PRIMARY KEY, \"YSSIGNALNAME\" TEXT,"
        " \"SITEID\" NUMERIC, \"BAYID\" NUMERIC, \"EQUIPID\" NUMERIC, \"CHANNELTYPE\" NUMERIC,"
        " \"NODEALIAID\" NUMERIC, \"UNITLOGICID\" NUMERIC, \"UNITID\" NUMERIC,"
        " \"UNITMODELID\" NUMERIC, \"CPUADR\" NUMERIC, \"MMSVARNAME\" TEXT,"
        " \"SEQINNODE\" NUMERIC, \"POINTID\" NUMERIC)",
        "CREATE TABLE \"SYMBOLGRPPOLICYINFO\" (\"ID\" NUMERIC, \"GRPID\" NUMERIC,"
        " \"POLID\" NUMERIC, \"REMARK\" TEXT)",
        "CREATE TABLE \"SIGNDATA\" (\"LOCALID\" NUMERIC PRIMARY KEY, \"PICNAME\" TEXT,"
        " \"SIGNTYPE\" NUMERIC, \"POINTX\" NUMERIC, \"POINTY\" NUMERIC, \"TEXTNAME\" TEXT,"
        " \"NOACTIVE\" NUMERIC)",
        "CREATE TABLE \"CFGSIGNMODEL\" (\"SIGNID\" NUMERIC, \"SIGNNAME\" TEXT,"
        " \"BANOBJECT\" NUMERIC, \"BANTYPE\" NUMERIC, \"ORGSIZEX\" NUMERIC, \"ORGSIZEY\" NUMERIC,"
        " \"BMPIMAGE\" BLOB, \"TXTCOLOR\" NUMERIC, \"BKCOLOR\" NUMERIC, \"FONTSIZE\" NUMERIC,"
        " \"FONTBOLD\" NUMERIC, \"FONTITALIC\" NUMERIC, \"FONTUNDERLINE\" NUMERIC,"
        " \"FONTFACENAME\" TEXT)",
        "CREATE TABLE \"HISSIGNDATA\" (\"ID\" NUMERIC, \"MODELID\" NUMERIC, \"EQUIPID\" NUMERIC,"
        " \"POINTX\" NUMERIC, \"POINTY\" NUMERIC, \"SIZEX\" NUMERIC, \"SIZEY\" NUMERIC,"
        " \"BEGINTIME\" TEXT, \"ENDTIME\" TEXT, \"STARTUSER\" TEXT, \"ENDUSER\" TEXT,"
        " \"REMARK\" TEXT)",
        "CREATE TABLE \"HTDAYSTORE\" (\"ID\" NUMERIC PRIMARY KEY, \"SIGTYPE\" NUMERIC,"
        " \"SIGID\" NUMERIC, \"STOREMODE\" NUMERIC, \"STOREPERIOD\" NUMERIC)",
        "CREATE TABLE \"SYSINFOTABLE\" (\"SERVERMODE\" NUMERIC, \"FRONTERMODE\" NUMERIC,"
        " \"NETMODE\" NUMERIC, \"DEFAULTMAINSERVER\" TEXT, \"VALLEY\" TEXT, \"PEAK\" TEXT,"
        " \"REMOTELOCALYXID\" NUMERIC, \"REMOTELOCALLOCK\" NUMERIC, \"WFLOCKYXID\" NUMERIC,"
        " \"WFLOCK\" NUMERIC, \"NORMALDAYS\" NUMERIC, \"FREQUENCEID\" NUMERIC,"
        " \"EVENTSIGNALID\" NUMERIC, \"PROJECTNAME\" TEXT, \"CFGVERSION\" NUMERIC,"
        " \"UPDATETIME\" TEXT, \"SAFETIMESTART\" TEXT, \"CURRENTGROUNDCFG\" BLOB,"
        " \"FAULTREMCFG\" TEXT, \"CHECKTIMEALIAFRONTER\" NUMERIC, \"ANETYXID\" NUMERIC,"
        " \"BNETYXID\" NUMERIC, \"CONTROLSTATE\" NUMERIC, \"GOONYT\" NUMERIC,"
        " \"SOECOSDELAY\" NUMERIC, \"AUTOACKCOSNUM\" NUMERIC, \"AUTOACKCOSTIME\" NUMERIC,"
        " \"AUTOACKSOENUM\" NUMERIC, \"AUTOACKSOETIME\" NUMERIC, \"AUTOACKRLYEVENTNUM\" NUMERIC,"
        " \"AUTOACKRLYEVENTTIME\" NUMERIC, \"AUTOACKOVERLIMITNUM\" NUMERIC,"
        " \"AUTOACKOVERLIMITTIME\" NUMERIC, \"AUTOACKSELFCHECKNUM\" NUMERIC,"
        " \"AUTOACKSELFCHECKTIME\" NUMERIC, \"AUTOACKSYSTEMERRORNUM\" NUMERIC,"
        " \"AUTOACKSYSTEMERRORTIME\" NUMERIC, \"AUTOACKVQCNUM\" NUMERIC,"
        " \"AUTOACKVQCTIME\" NUMERIC, \"AUTOACKOPERATIONNUM\" NUMERIC, \"STATIONZF\" NUMERIC,"
        " \"MAINUNITDATAVER\" NUMERIC, \"YCIDPANEL1\" NUMERIC, \"YCIDPANEL2\" NUMERIC,"
        " \"WFTYPE\" NUMERIC, \"WFCOMMNO\" NUMERIC, \"WFBAUDRATE\" NUMERIC, \"WFDATABIT\" NUMERIC,"
        " \"WFSTOPBIT\" NUMERIC, \"WFPARITYBIT\" NUMERIC, \"YKMON\" NUMERIC, \"YTMON\" NUMERIC,"
        " \"RLYSETMON\" NUMERIC, \"RLYRESETMON\" NUMERIC, \"DBCFGMON\" NUMERIC, \"VQCON\" NUMERIC,"
        " \"VQCDEBUG\" NUMERIC, \"OPERTIMEOUT\" NUMERIC, \"RELAYINFOUSECNET\" NUMERIC,"
        " \"RUNWFORDERBYBAY\" NUMERIC, \"BAYWFAUTORUNDELAY\" NUMERIC, \"PROTOCOLTYPE\" NUMERIC,"
        " \"PTCZFBNO\" NUMERIC, \"PTCCOMMNO\" NUMERIC, \"PTCDATABITS\" NUMERIC,"
        " \"PTCBAUD\" NUMERIC, \"PTCSTOPBITS\" NUMERIC, \"PTCPARITY\" NUMERIC,"
        " \"CVTHIGHTV\" NUMERIC, \"CVTLOWV\" NUMERIC, \"SYNREGULATECFG\" NUMERIC,"
        " \"ALALMAGAINDELAYTIME\" NUMERIC, \"CLEARDRAWOBJANDALARMVOICE\" NUMERIC,"
        " \"ALALMTABLESET\" NUMERIC, \"ACKALARMNEEDUSERCHECK\" NUMERIC, \"NETDISKIP\" TEXT,"
        " \"WAVENETDISKROOTDIR\" TEXT, \"WAVEUSENETDISK\" NUMERIC,"
        " \"COUNTSTATISTICSCALE\" NUMERIC, \"COUNTSTATISTICDAYSTARTTIME\" NUMERIC,"
        " \"CLASSIFICATIONONFLAG\" NUMERIC, \"SOECLASSIFICATIONON\" NUMERIC,"
        " \"COSCLASSIFICATIONON\" NUMERIC, \"OVERLIMITCLASSIFICATIONON\" NUMERIC,"
        " \"FAULTSOECOSCHANGEON\" NUMERIC, \"ADJCOMBAUD\" NUMERIC, \"ADJCOMCHECKBIT\" NUMERIC,"
        " \"ADJCOMDATABIT\" NUMERIC, \"ADJCOMCOMNO\" NUMERIC, \"ADJCOMSTOPBIT\" NUMERIC,"
        " \"CHECKCHANGELESS\" NUMERIC, \"MAINUNITTYPEINFOFILEDOWNITEMS\" NUMERIC,"
        " \"FRONTERVER\" NUMERIC, \"DUALCTRLID\" NUMERIC,"
        " \"TIMEOFFAULTYXCOSKEEPALIVE\" NUMERIC, \"RULECHECKYXID\" NUMERIC,"
        " \"YTYKOPERPERSONCHECK\" NUMERIC, \"YTYKMONPERSONCHECK\" NUMERIC,"
        " \"FORCEOPENORCLOSECHECK\" NUMERIC, \"HISTORYDATASTOREYEAR\" NUMERIC, \"ID\" NUMERIC,"
        " \"VERSION\" NUMERIC, \"ISCVTEXIST\" NUMERIC, \"ISWFEXIST\" NUMERIC,"
        " \"YKOPERCHECK\" NUMERIC, \"YTOPERCHECK\" NUMERIC, \"YSOPERCHECK\" NUMERIC,"
        " \"RLYSETOPERCHECK\" NUMERIC, \"RLYRESETOPERCHECK\" NUMERIC, \"YSMON\" NUMERIC,"
        " \"AGVCON\" NUMERIC)",
        "CREATE TABLE \"CFGSYSUSER\" (\"PERSONID\" NUMERIC PRIMARY KEY, \"PERSONNAME\" TEXT,"
        " \"PASSWORD\" TEXT, \"USERGROUPID\" NUMERIC, \"ALLOWOPER\" NUMERIC,"
        " \"ALLOWMON\" NUMERIC)",
        "CREATE TABLE \"CFGSYSUSERGROUP\" (\"ID\" NUMERIC PRIMARY KEY, \"GROUPNAME\" TEXT,"
        " \"SUPERUSERGROUP\" NUMERIC, \"ALLOWOPER\" NUMERIC, \"ALLOWMON\" NUMERIC)",
        "CREATE TABLE \"USERLOGINFO\" (\"LOGID\" NUMERIC, \"USERNAME\" TEXT, \"LOGTIME\" TEXT,"
        " \"LOGSTATUS\" NUMERIC, \"HOSTNAME\" TEXT)",
        "CREATE TABLE \"HTUSERLOG\" (\"LOCALID\" NUMERIC, \"REMOTEID\" NUMERIC,"
        " \"USERNAME\" TEXT, \"STARTTIME\" TEXT, \"LOGTYPE\" NUMERIC, \"HOST\" TEXT)",
        "CREATE TABLE \"RTUNITINFO\" (\"UNITID\" NUMERIC PRIMARY KEY, \"UNITNAME\" TEXT,"
        " \"SITEID\" NUMERIC, \"NODEALIAID\" NUMERIC, \"PORTLOGICID\" NUMERIC,"
        " \"UNITMODELID\" NUMERIC, \"POWERON\" NUMERIC)",
        "CREATE TABLE \"RTNODEINFO\" (\"NODEID\" NUMERIC PRIMARY KEY, \"NODEALIAID\" NUMERIC,"
        " \"NODENAME\" TEXT, \"NODEALIANAME\" TEXT, \"SITEID\" NUMERIC)",
        "CREATE TABLE \"CFGSECTION\" (\"SECTID\" NUMERIC PRIMARY KEY, \"SECTNAME\" TEXT,"
        " \"NODEALIAID\" NUMERIC, \"SEQINNODE\" NUMERIC, \"SITEID\" NUMERIC)",
        "CREATE TABLE \"CFGCOMMPORT\" (\"PORTID\" NUMERIC PRIMARY KEY, \"PORTNAME\" TEXT,"
        " \"PORTPROTOCOLID\" NUMERIC, \"NODEALIAID\" NUMERIC, \"PORTLOGICID\" NUMERIC,"
        " \"SITEID\" NUMERIC)",
        "CREATE TABLE \"CFGUNITMODEL\" (\"UNITMODELID\" NUMERIC PRIMARY KEY,"
        " \"UNITMODELNAME\" TEXT, \"UNITTYPE\" NUMERIC)",
        "CREATE TABLE \"PROTOCOLS\" (\"ID\" NUMERIC PRIMARY KEY, \"PROTOCOLID\" NUMERIC,"
        " \"PROTOCOLNAME\" TEXT)",
        "CREATE TABLE \"CFGDIAODU\" (\"DIAODUID\" NUMERIC PRIMARY KEY, \"DIAODUNAME\" TEXT,"
        " \"SITEID\" NUMERIC)",
        "CREATE TABLE \"CFGDIAODUSIG\" (\"ID\" NUMERIC PRIMARY KEY, \"DIAODUID\" NUMERIC,"
        " \"SITEID\" NUMERIC)",
        "CREATE TABLE \"CFGHOST\" (\"ID\" NUMERIC PRIMARY KEY, \"HOSTNAME\" TEXT,"
        " \"SITEID\" NUMERIC)",
        "CREATE TABLE \"CFGWFSYSPARAM\" (\"ID\" NUMERIC PRIMARY KEY, \"ISWFFORCEDINTO\" NUMERIC,"
        " \"ISHAVEMONITORMODE\" NUMERIC, \"WFINITIALSTATE\" NUMERIC,"
        " \"ISNEEDINPUTTICKETINFO\" NUMERIC, \"ISUSEDXKMANAGE\" NUMERIC,"
        " \"ISPICINTEGRATIVE\" NUMERIC, \"WFLAYER\" NUMERIC, \"MONITORLAYER\" NUMERIC,"
        " \"INFOONENTERTICKET\" TEXT, \"INFOONENDTICKET\" TEXT, \"ISSENDTIPINFO\" NUMERIC,"
        " \"ISUSEALARMVOICE\" NUMERIC, \"VOICETYPE\" NUMERIC,"
        " \"ISNEEDREHEARSEBEFOREEXE\" NUMERIC, \"ISNEEDCHECKAFTERTICKET\" NUMERIC,"
        " \"TICKETNAMEPATTERN\" TEXT, \"ISTIPINFOAUTOCOFIRM\" NUMERIC,"
        " \"ISPOPUPCOFIRMDLG\" NUMERIC)",
        "CREATE TABLE \"CFGWFRULE\" (\"ID\" NUMERIC PRIMARY KEY, \"RULEID\" NUMERIC,"
        " \"SITEID\" NUMERIC, \"WFEQUIPSN\" TEXT, \"RULETYPE\" NUMERIC, \"WFEXP\" TEXT,"
        " \"WFRULEMIDCODEFILEID\" NUMERIC, \"VALID\" NUMERIC, \"LASTMODIFYTIME\" TEXT)",
        "CREATE TABLE \"CFGWFRULEWARNINGTYPE\" (\"ID\" NUMERIC PRIMARY KEY,"
        " \"WARNINGTYPEID\" NUMERIC, \"WARNINGCODE\" NUMERIC, \"WARNINGINFO\" TEXT)",
        "CREATE TABLE \"CFGWFDEFAULTOPERTERM\" (\"ID\" NUMERIC PRIMARY KEY,"
        " \"OPERTERMID\" NUMERIC, \"EQUIPTYPEID\" NUMERIC, \"OPERTYPE\" NUMERIC,"
        " \"SITEID\" NUMERIC, \"VOLTAGEID\" NUMERIC, \"OPERTERMTYPE\" NUMERIC,"
        " \"STATUSBEFOREOPER\" NUMERIC, \"STATUSAFTEROPER\" NUMERIC,"
        " \"STATUSDESCBEFOREOPER\" TEXT, \"STATUSDESCAFTEROPER\" TEXT,"
        " \"OPERATEDESC\" TEXT, \"OPERTERM\" TEXT, \"INFOBEFOREOPER\" TEXT,"
        " \"INFOAFTEROPER\" TEXT, \"SELECTINFOBEFOREANDAFTEROPER\" TEXT,"
        " \"OTHERTIPINFO\" TEXT)",
        "CREATE TABLE \"CFGWFEQUIPOPERTERM\" (\"ID\" NUMERIC PRIMARY KEY,"
        " \"EQUIPOPERTERMID\" NUMERIC, \"EQUIPID\" NUMERIC, \"OPERTERMID\" NUMERIC,"
        " \"EQUIPOPERTERM\" TEXT, \"INFOBEFOREOPER\" TEXT, \"INFOAFTEROPER\" TEXT,"
        " \"SELECTINFOBEFOREANDAFTEROPER\" TEXT, \"OTHERTIPINFO\" TEXT)",
        "CREATE TABLE \"CFGWFLINKDEFINE\" (\"ID\" NUMERIC PRIMARY KEY, \"EQUIPID\" NUMERIC,"
        " \"OPERTERMID\" NUMERIC, \"OPERINSERTBEFORE\" TEXT, \"OPERINSERTAFTER\" TEXT)",
        "CREATE TABLE \"CFGWFTICKETTEMPLATEPARA\" (\"ID\" NUMERIC PRIMARY KEY,"
        " \"TICKETNO\" NUMERIC, \"TICKETNOLENGTH\" NUMERIC, \"PREFIXOFTICKETNO\" TEXT,"
        " \"TICKETNOGROWMODE\" NUMERIC, \"TASKNAMESHOW\" NUMERIC, \"UPFOLLOWPROP\" NUMERIC,"
        " \"UPFOLLOWDESC\" TEXT, \"DOWNFOLLOWPROP\" NUMERIC, \"DOWNFOLLOWDESC\" TEXT,"
        " \"TICKETPRINTFILEID\" NUMERIC)",
        "CREATE TABLE \"WFHOSTCFG\" (\"ID\" NUMERIC PRIMARY KEY, \"ISWFHOSTEXIST\" NUMERIC,"
        " \"PROTOCOLTYPE\" NUMERIC, \"COMMTYPE\" NUMERIC, \"COMNO\" NUMERIC,"
        " \"BAUDRATE\" NUMERIC, \"DATABITS\" NUMERIC, \"STOPBITS\" NUMERIC, \"PARITY\" NUMERIC,"
        " \"IP_A\" TEXT, \"IP_B\" TEXT, \"LOCALPORT\" NUMERIC, \"WFHOSTPORT\" NUMERIC,"
        " \"RELATEDWFUNITID\" NUMERIC, \"COMNAME\" TEXT)",
        "CREATE TABLE \"WFSIGMAP\" (\"WFKEY\" NUMERIC PRIMARY KEY, \"SEQNUM\" NUMERIC,"
        " \"UNITID\" NUMERIC, \"CHANNELID\" NUMERIC, \"MMSVARNAME\" TEXT,"
        " \"POINTTYPE\" NUMERIC, \"UNITLOGICID\" NUMERIC)",
        "CREATE TABLE \"CFGWFEQUIPLOCK\" (\"ID\" NUMERIC PRIMARY KEY, \"EQUIPLOCKID\" NUMERIC,"
        " \"EQUIPID\" NUMERIC, \"OPERTYPE\" NUMERIC, \"WFLOCKTYPEID\" NUMERIC,"
        " \"LOCKCODE\" NUMERIC, \"LOCKYKID\" NUMERIC, \"RFIDCODE\" TEXT,"
        " \"REPEATOPERCONTROLTIMES\" NUMERIC, \"TAGINFO\" TEXT)",
        "CREATE TABLE \"STDWFLOCKTYPE\" (\"ID\" NUMERIC PRIMARY KEY, \"WFLOCKTYPEID\" NUMERIC,"
        " \"WFLOCKTYPENAME\" TEXT, \"SHORTOFLOCKTYPE\" TEXT, \"WFLOCKTYPEVALUE\" NUMERIC,"
        " \"TAGINFO\" TEXT)",
        "CREATE TABLE \"CFGWFKEYCOMMPARAM\" (\"ID\" NUMERIC PRIMARY KEY, \"KEYID\" NUMERIC,"
        " \"HOSTNAME\" TEXT, \"KEYTYPEID\" NUMERIC, \"SERIALPORTNAME\" TEXT,"
        " \"BAUDRATE\" NUMERIC, \"STOPBIT\" NUMERIC, \"DATABIT\" NUMERIC,"
        " \"CHECKBIT\" NUMERIC)",
        "CREATE TABLE \"WFDEFAULTOPERTERM\" (\"ID\" NUMERIC PRIMARY KEY,"
        " \"EQUIPTYPEID\" NUMERIC, \"OPERTYPE\" NUMERIC, \"OPERTERM\" TEXT,"
        " \"INSERTBEFORE\" TEXT, \"INSERTAFTER\" TEXT)",
        "CREATE TABLE \"WFEQUIPOPERTERM\" (\"ID\" NUMERIC PRIMARY KEY, \"EQUIPID\" NUMERIC,"
        " \"OPERTYPE\" NUMERIC, \"OPERTERM\" TEXT, \"INSERTBEFORE\" TEXT,"
        " \"INSERTAFTER\" TEXT)",
        "CREATE TABLE \"WFEQUIPLOCK\" (\"ID\" NUMERIC PRIMARY KEY, \"EQUIPID\" NUMERIC,"
        " \"OPERTYPE\" NUMERIC, \"LOCKTYPE\" NUMERIC, \"LOCKCODE\" NUMERIC)",
        "CREATE TABLE \"WFTICKETTEMPLATEPARA\" (\"ID\" NUMERIC PRIMARY KEY,"
        " \"TEMPLATENAME\" TEXT, \"TEMPLATEDIR\" TEXT, \"PAGENOBEGINX\" NUMERIC,"
        " \"PAGENOBEGINY\" NUMERIC, \"ITEMNOBEGINX\" NUMERIC, \"ITEMNOBEGINY\" NUMERIC,"
        " \"PAGEROWS\" NUMERIC, \"PAGECOLS\" NUMERIC)",
        "CREATE TABLE \"WFTICKET\" (\"ID\" NUMERIC PRIMARY KEY, \"DIRID\" NUMERIC,"
        " \"NODETYPE\" NUMERIC, \"TICKETTYPE\" NUMERIC, \"NAME\" TEXT, \"CREATETIME\" TEXT,"
        " \"OPERTIME\" TEXT, \"OPERRESULT\" NUMERIC)",
        "CREATE TABLE \"WFTICKETITEM\" (\"ID\" NUMERIC PRIMARY KEY, \"TICKETID\" NUMERIC,"
        " \"ITEMINDEX\" NUMERIC, \"OPERTERM\" TEXT, \"YXID\" NUMERIC, \"OPERTYPE\" NUMERIC,"
        " \"OPERRESULT\" NUMERIC, \"EXECUTETYPE\" NUMERIC, \"OPERTIME\" TEXT)"
    };
    for (size_t i = 0; i < sizeof(ddls) / sizeof(ddls[0]); ++i) {
        if (!db.exec(QString::fromLatin1(ddls[i]), error)) {
            return false;
        }
    }
    return true;
}

/* SEAM-03 / CFG-04 回归：客户端未接五防时也订阅 SYSINFOTABLE、RTCALCULATION、RTUNITINFO、CFGCOMMPORT、
 * CFGSYSUSER/CFGSYSUSERGROUP 等；接入五防后另覆盖旧五防兼容表 WFDEFAULTOPERTERM/WFEQUIPOPERTERM/WFEQUIPLOCK
 * 与票面模板表 WFTICKETTEMPLATEPARA。 */
bool checkConfigWatchSubscriptions(QString *error)
{
    const QString driverPath = findSqliteDriverForCheck();
    if (driverPath.isEmpty()) {
        return failWith(error, QObject::tr("自检找不到 arp_db_sqlite 驱动"));
    }
    QTemporaryDir dir;
    if (!dir.isValid()) {
        return failWith(error, QObject::tr("无法创建配置订阅自检临时目录"));
    }
    arp::db::DatabaseConfig cfg;
    cfg.driver = QStringLiteral("sqlite");
    cfg.library = driverPath;
    cfg.database = dir.filePath(QStringLiteral("client_watch.sqlite"));
    arp::db::Database db;
    QString dbErr;
    if (!db.loadFromConfig(cfg, QString(), &dbErr) || !db.open(&dbErr)
        || !createClientConfigWatchTables(db, &dbErr)) {
        return failWith(error, QObject::tr("配置订阅自检建库失败：%1").arg(dbErr));
    }
    if (!db.exec(QStringLiteral("INSERT INTO \"SYSINFOTABLE\" (\"ID\", \"NORMALDAYS\", "
                                "\"ISWFEXIST\", \"WFTYPE\") VALUES (1, 10, 1, 1)"),
                 &dbErr)
        || !db.exec(QStringLiteral("INSERT INTO \"CFGSYSUSERGROUP\" (\"ID\", \"GROUPNAME\", "
                                   "\"SUPERUSERGROUP\", \"ALLOWOPER\", \"ALLOWMON\") "
                                   "VALUES (1, '维护组', 1, 1, 1)"),
                    &dbErr)
        || !db.exec(QStringLiteral("INSERT INTO \"CFGSYSUSER\" (\"PERSONID\", \"PERSONNAME\", "
                                   "\"PASSWORD\", \"USERGROUPID\", \"ALLOWOPER\", \"ALLOWMON\") "
                                   "VALUES (1, '维护甲', '', 1, 1, 1)"),
                    &dbErr)) {
        return failWith(error, QObject::tr("写入初始系统参数或用户失败：%1").arg(dbErr));
    }

    arp::rtdb::RtdbMng &rtdb = arp::rtdb::RtdbMng::instance();
    struct RtdbGuard {
        ~RtdbGuard() { arp::rtdb::RtdbMng::instance().close(); }
    } guard;
    Q_UNUSED(guard);
    arp::rtdb::Capacity cap;
    cap.analogPoints = 4;
    cap.digitalPoints = 4;
    if (rtdb.open(cap) != arp::rtdb::kOk) {
        return failWith(error, QObject::tr("配置订阅自检无法打开进程内实时库"));
    }
    rtdb.publishConfigVersion(0);

    TaskBar watchBar;
    watchBar.setPictureSettingsPath(QString());
    watchBar.useDatabaseUsers(&db, true);
    arp::canvas::RuntimeCatalog catalog;
    if (!watchBar.attachPictures(&db, 0, &catalog, &dbErr)) {
        return failWith(error, QObject::tr("attachPictures 失败：%1").arg(dbErr));
    }
    const QLabel *safeLabel = watchBar.findChild<QLabel *>(QStringLiteral("taskbar.safe"));
    if (safeLabel == nullptr || !safeLabel->text().contains(QStringLiteral("10"))) {
        return failWith(error, QObject::tr("初始安全运行天数未显示 10"));
    }

    arp::operate::OnlineModifyLog modLog(&db);
    auto commitTable = [&](const QString &table, qint64 recordId,
                           const std::function<bool(QString *)> &applySql, qint64 *verOut) -> bool {
        arp::operate::OnlineModifyRequest req;
        req.summary = QStringLiteral("client watch test");
        req.modifyUser = QStringLiteral("check");
        req.saveUser = QStringLiteral("check");
        req.changes.append(arp::operate::OnlineModifyChange::update(table, recordId));
        if (!modLog.commit(req, applySql, verOut, &dbErr)) {
            return false;
        }
        rtdb.publishConfigVersion(*verOut);
        return true;
    };

    // 1. 未接五防（withWf=false）时：改 SYSINFOTABLE 必须触发重载并同步刷新安全运行天数标签。
    qint64 ver = 0;
    if (!commitTable(
            QStringLiteral("SYSINFOTABLE"), 1,
            [&db](QString *why) {
                return db.exec(
                    QStringLiteral("UPDATE \"SYSINFOTABLE\" SET \"NORMALDAYS\" = 25 WHERE \"ID\" = 1"),
                    why);
            },
            &ver)) {
        return failWith(error, QObject::tr("提交 SYSINFOTABLE 修改失败：%1").arg(dbErr));
    }
    if (!watchBar.pollConfiguration() || watchBar.configReloads() != 1
        || !safeLabel->text().contains(QStringLiteral("25"))) {
        return failWith(error, QObject::tr("未接五防时修改 SYSINFOTABLE 未重载或未刷新安全天数：%1")
                                   .arg(safeLabel->text()));
    }

    // 2. 未接五防时：RTCALCULATION、RTUNITINFO、CFGCOMMPORT、CFGSYSUSER 均已纳入 ConfigWatch。
    const char *baseWatched[] = {"RTCALCULATION", "RTUNITINFO", "CFGCOMMPORT", "CFGSYSUSER"};
    int expectedReloads = 1;
    for (size_t i = 0; i < sizeof(baseWatched) / sizeof(baseWatched[0]); ++i) {
        const QString tbl = QString::fromLatin1(baseWatched[i]);
        if (!commitTable(tbl, 1, std::function<bool(QString *)>(), &ver)) {
            return failWith(error, QObject::tr("提交 %1 修改失败：%2").arg(tbl, dbErr));
        }
        ++expectedReloads;
        if (!watchBar.pollConfiguration() || watchBar.configReloads() != expectedReloads) {
            return failWith(error, QObject::tr("修改 %1 后客户端 ConfigWatch 未触发重装").arg(tbl));
        }
    }

    // 3. 接入五防（withWf=true）后：旧五防表 WFDEFAULTOPERTERM/WFEQUIPOPERTERM/WFEQUIPLOCK 及票模板表触发五防重装。
    watchBar.attachWf(&db);
    if (!commitTable(
            QStringLiteral("WFDEFAULTOPERTERM"), 1,
            [&db](QString *why) {
                return db.exec(
                    QStringLiteral("INSERT INTO \"WFDEFAULTOPERTERM\" (\"ID\", \"EQUIPTYPEID\", "
                                   "\"OPERTYPE\", \"OPERTERM\") VALUES (1, 1, 1, '拉开测试开关')"),
                    why);
            },
            &ver)) {
        return failWith(error, QObject::tr("提交 WFDEFAULTOPERTERM 失败：%1").arg(dbErr));
    }
    ++expectedReloads;
    if (!watchBar.pollConfiguration() || watchBar.configReloads() != expectedReloads
        || watchBar.wfService()->config().tables().defaultTerms.size() != 1) {
        return failWith(error, QObject::tr("修改旧五防表 WFDEFAULTOPERTERM 后未重装五防配置"));
    }

    const char *wfWatched[] = {"WFEQUIPOPERTERM", "WFEQUIPLOCK", "WFTICKETTEMPLATEPARA"};
    for (size_t i = 0; i < sizeof(wfWatched) / sizeof(wfWatched[0]); ++i) {
        const QString tbl = QString::fromLatin1(wfWatched[i]);
        if (!commitTable(tbl, 1, std::function<bool(QString *)>(), &ver)) {
            return failWith(error, QObject::tr("提交 %1 修改失败：%2").arg(tbl, dbErr));
        }
        ++expectedReloads;
        if (!watchBar.pollConfiguration() || watchBar.configReloads() != expectedReloads) {
            return failWith(error, QObject::tr("修改 %1 后五防 ConfigWatch 未触发重装").arg(tbl));
        }
    }

    watchBar.attachWf(nullptr);
    db.close();
    return true;
}

} // namespace

int runClientCheck()
{
    QApplication::instance()->setProperty("arp.client.check", true);
    const QSize screen(1920, 1080);
    TaskBar bar;
    bar.placeForSnap(screen);
    bar.showAll();
    QApplication::processEvents();

    QString error;
    const bool passed = checkStartup(&bar, &error) && checkLayout(&bar, screen, &error) &&
                        checkStudioGate(&bar, &error) && checkLoginAndStudio(&bar, &error) &&
                        checkMaintGate(&bar, &error) && checkStartMenu(&bar, &error) &&
                        checkSessionPublish(&bar, &error) && checkRealtime(&bar, &error) &&
                        checkReportDatabase(&bar, &error) && checkUnifiedUi(&bar, &error) &&
                        checkSwitchConfirm(&bar, &error) && checkInterruption(&bar, &error) &&
                        checkHistoryLink(&bar, &error) && checkTrendLink(&bar, &error) &&
                        checkAlarmSound(&bar, &error) && checkSystemFunctions(&bar, &error) &&
                        checkHoverCard(&bar, &error) && checkPanZoom(&bar, &error) &&
                        checkManual(&bar, &error) && checkWfMenu(&bar, &error) &&
                        checkSessionControlSafety(&bar, &error) &&
                        checkUserDirectory(&error) && checkAlarmCategory(&error) &&
                        checkManualPort(&bar, &error) && checkProcessGuard(&bar, &error) &&
                        checkConfigWatchSubscriptions(&error);

    QTextStream out(stdout);
    out.setCodec("UTF-8");
    QTextStream err(stderr);
    err.setCodec("UTF-8");
    if (!passed) {
        err << QStringLiteral("arp_client: 自检失败：") << error << QStringLiteral("\n");
        return 1;
    }
    out << QStringLiteral("arp_client: 自检通过\n");
    return 0;
}

int runClientLayoutCheck(const QSize &screen) {
    // 截图模式：所有窗口不上屏；自检模式：不真的拉起组态工具、不弹提示框。
    QApplication::instance()->setProperty("arp.client.snap", true);
    QApplication::instance()->setProperty("arp.client.check", true);
    TaskBar bar;
    bar.placeForSnap(screen);
    bar.showAll();
    bar.openRealtime();
    const char *windows[] = {"menu.alarm", "menu.report", "menu.protocol", "menu.history", "menu.login"};
    for (size_t i = 0; i < sizeof(windows) / sizeof(windows[0]); ++i) {
        QAction *open = bar.findChild<QAction *>(QLatin1String(windows[i]));
        if (open != nullptr) {
            open->trigger();
        }
    }
    /* 悬停信息卡：画面里第一个有关联的图元的卡摆出来一起查。 */
    const QList<arp::canvas::Element> &elements =
        bar.sldView()->document().sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        if (bar.sldView()->showCardFor(elements.at(i).id, QPoint(0, 0))) {
            break;
        }
    }
    /* 告警窗「设置」是模态窗，自检里不 exec，单独建一个摆出来一起查。 */
    AlarmSettingsDialog *soundSettings = new AlarmSettingsDialog(AlarmSoundSettings(), &bar);
    soundSettings->setAttribute(Qt::WA_DontShowOnScreen, true);
    soundSettings->show();
    for (int i = 0; i < 5; ++i) {
        QApplication::processEvents();
    }

    const qreal ratio = qApp->devicePixelRatio();
    const QSize logical(qRound(screen.width() / ratio), qRound(screen.height() / ratio));
    QStringList problems;
    const QWidgetList windowsShown = QApplication::topLevelWidgets();
    for (int i = 0; i < windowsShown.size(); ++i) {
        problems += ui::LayoutAudit::findProblems(windowsShown.at(i), logical);
    }
    const QString where =
        QStringLiteral("%1x%2 缩放 %3").arg(screen.width()).arg(screen.height()).arg(ratio);
    if (!problems.isEmpty()) {
        QTextStream err(stderr);
        err.setCodec("UTF-8");
        for (int i = 0; i < problems.size(); ++i) {
            err << QStringLiteral("arp_client: ") << where << QStringLiteral("：") << problems.at(i)
                << QStringLiteral("\n");
        }
        err << QStringLiteral("arp_client: 版面检查发现 %1 处问题\n").arg(problems.size());
        return 1;
    }
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QStringLiteral("arp_client: 版面检查通过（%1）\n").arg(where);
    return 0;
}

} // namespace client
} // namespace arp
