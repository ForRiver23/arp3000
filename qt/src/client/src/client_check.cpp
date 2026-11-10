#include "client_check.h"

#include "alarm_feed.h"
#include "memory_user_directory.h"
#include "palette.h"
#include "arp/realtime/live_data_source.h"
#include "arp/canvas/sld_binding.h"
#include "process_status_source.h"
#include "sld_view.h"
#include "task_bar.h"

#include "realtime_page.h"
#include "arp/ui/session_subscriber.h"

#include <QAction>
#include <QApplication>
#include <QColor>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QMenu>
#include <QRegularExpression>
#include <QCoreApplication>
#include <QDateTime>
#include <QAbstractButton>
#include <QDialog>
#include <QLabel>
#include <QList>
#include <QMenuBar>
#include <QPalette>
#include <QRect>
#include <QSize>
#include <QStringList>
#include <QTextStream>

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

/* 启动：主接线图是独立的顶层窗口，只显示图元（不含按钮和菜单）；没有对话框；
 * 有未复归告警时告警窗已弹出、任务栏的告警灯已上色。 */
bool checkStartup(TaskBar *bar, QString *error)
{
    const SldView *sld = bar->sldView();
    if (sld == nullptr || !sld->isWindow() || sld->windowTitle() != QObject::tr("主接线图")) {
        return failWith(error, QObject::tr("主接线图不是独立窗口"));
    }
    if (sld->itemCount() <= 0) {
        return failWith(error, QObject::tr("主接线图没有图元"));
    }
    if (!sld->findChildren<QAbstractButton *>().isEmpty() || !sld->findChildren<QMenuBar *>().isEmpty()) {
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
    if (alarm == nullptr || alarm->palette().color(QPalette::ButtonText) != Palette::alarmFg()) {
        return failWith(error, QObject::tr("有未复归告警时任务栏告警灯未上色"));
    }
    return true;
}

/* 版面：任务栏贴在屏幕底部、与屏幕同宽，主接线图占满任务栏上方，两者不重叠。 */
bool checkLayout(TaskBar *bar, const QSize &screen, QString *error)
{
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

/* 组态工具的门槛：未登录时菜单项不可用，也打不开。 */
bool checkStudioGate(TaskBar *bar, QString *error)
{
    if (bar->isLoggedIn() || bar->studioActionEnabled()) {
        return failWith(error, QObject::tr("未登录即可打开组态工具"));
    }
    if (bar->launchStudio()) {
        return failWith(error, QObject::tr("未登录直接启动了组态工具"));
    }
    return true;
}

bool checkLoginAndStudio(TaskBar *bar, QString *error)
{
    QString loginError;
    if (!bar->loginWith(QObject::tr("维护"), QString(), &loginError)) {
        return failWith(error, loginError.isEmpty() ? QObject::tr("维护登录失败") : loginError);
    }
    QApplication::processEvents();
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

bool checkRealtime(TaskBar *bar, QString *error)
{
    if (!bar->openRealtime()) {
        return failWith(error, QObject::tr("无法打开实时数据"));
    }
    QApplication::processEvents();
    const arp::RealtimeWindow *rt = bar->findChild<arp::RealtimeWindow *>();
    if (rt == nullptr || rt->page() == nullptr || rt->page()->tabCount() != 6) {
        return failWith(error, QObject::tr("实时页不是六页"));
    }
    const QStringList titles = QStringList()
        << QObject::tr("遥测") << QObject::tr("遥信") << QObject::tr("遥脉")
        << QObject::tr("遥控") << QObject::tr("计算量") << QObject::tr("越限告警");
    for (int i = 0; i < titles.size(); ++i) {
        if (rt->page()->tabTitle(i) != titles.at(i)) {
            return failWith(error, QObject::tr("实时页签名不符：") + rt->page()->tabTitle(i));
        }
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

/* 进程状态：快照解析要过；连不上守护进程时必须返回空快照和错误，不能给假状态。
 * 用本进程独有的套接字名，不会误连到真正在运行的 arp_launcher。 */
bool checkProcessStatus(TaskBar *bar, QString *error)
{
    QList<ProcessEntry> entries;
    const QStringList good = QStringList()
        << QStringLiteral("arp_launcher_status 1")
        << QStringLiteral("sld\tready\t0\t120\t\t")
        << QStringLiteral("end");
    if (!LauncherStatusSource::parseLines(good, &entries, error)
        || entries.size() != 1 || entries.at(0).state != QStringLiteral("ready")) {
        return failWith(error, QObject::tr("状态快照解析不对"));
    }
    const QStringList bad = QStringList() << QStringLiteral("not_a_snapshot");
    if (LauncherStatusSource::parseLines(bad, &entries, error)) {
        return failWith(error, QObject::tr("格式不符的快照被接受"));
    }
    const LauncherStatusSource isolated(
        QStringLiteral("arp_client_check_%1").arg(QCoreApplication::applicationPid()));
    QString fetchError;
    if (isolated.fetch(&entries, &fetchError) || !entries.isEmpty() || fetchError.isEmpty()) {
        return failWith(error, QObject::tr("守护进程未运行时不应给出状态"));
    }
    /* 任务栏用的也是本进程独有的名字，应显示同一个原因，不显示假状态。 */
    if (bar->processText() != fetchError) {
        return failWith(error, QObject::tr("任务栏的进程状态不是守护进程给出的原因：%1").arg(bar->processText()));
    }
    return true;
}

/* 记录确认写入的内存数据源：确认队列在这里就是确认记录列表。 */
class RecordingLiveSource : public arp::realtime::MemoryLiveDataSource {
public:
    bool acknowledge(qint64 yxSignalId, qint64 timeTag, const QString &person) override
    {
        m_acknowledged.append(yxSignalId);
        m_persons.append(person);
        return MemoryLiveDataSource::acknowledge(yxSignalId, timeTag, person);
    }

    QList<qint64> m_acknowledged;
    QStringList m_persons;
};

/* 单击确认：样例里 844 的变位未确认，模拟单击它，确认队列里应有这一条，确认人为未登录时的「值班员」。 */
bool checkSwitchConfirm(TaskBar *bar, QString *error)
{
    SldView *sld = bar->sldView();
    if (sld == nullptr) {
        return failWith(error, QObject::tr("缺少主接线图"));
    }
    QString elementId;
    const QList<arp::canvas::PointBinding> &bindings = sld->document().sceneData().bindings();
    for (int i = 0; i < bindings.size(); ++i) {
        if (bindings.at(i).tableKind == arp::canvas::PointTableKind::RtDigital
            && bindings.at(i).signalId == 4) {
            elementId = bindings.at(i).elementId;
        }
    }
    if (elementId.isEmpty()) {
        return failWith(error, QObject::tr("样例里没有 844 的遥信绑定"));
    }
    /* 未登录时确认人用「值班员」，这里先退出登录。 */
    bar->logout();
    static RecordingLiveSource source;
    arp::realtime::LivePoint point;
    point.value = 1.0;
    point.status = 0;
    point.timeTag = QDateTime::currentMSecsSinceEpoch();
    point.unacked = true;
    source.setDigital(4, point);
    bar->attachSource(&source, arp::canvas::RuntimeCatalog());
    QApplication::processEvents();
    if (!bar->isSwitchUnconfirmed(elementId)) {
        return failWith(error, QObject::tr("变位未确认的开关没有标为未确认"));
    }
    /* 模拟单击：与场景发出的选择变化走同一条信号。 */
    sld->elementClicked(elementId);
    if (bar->isSwitchUnconfirmed(elementId)) {
        return failWith(error, QObject::tr("单击确认后仍为未确认"));
    }
    if (source.m_acknowledged != QList<qint64>() << 4
        || source.m_persons.size() != 1 || source.m_persons.at(0) != QObject::tr("值班员")) {
        return failWith(error, QObject::tr("确认队列里没有这条确认"));
    }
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

bool checkNoStyleSheet(TaskBar *bar, QString *error)
{
    const arp::RealtimeWindow *rt = bar->findChild<arp::RealtimeWindow *>();
    if (!bar->styleSheet().isEmpty() || !bar->sldView()->styleSheet().isEmpty()
        || !qApp->styleSheet().isEmpty()
        || rt == nullptr || !rt->styleSheet().isEmpty() || !rt->page()->styleSheet().isEmpty()) {
        return failWith(error, QObject::tr("界面使用了样式表"));
    }
    return true;
}

} // namespace

int runClientCheck()
{
    QApplication::instance()->setProperty("arp.client.check", true);
    const QSize screen(1920, 1080);
    TaskBar bar;
    bar.setStatusName(QStringLiteral("arp_client_check_%1").arg(QCoreApplication::applicationPid()));
    bar.placeForSnap(screen);
    bar.showAll();
    QApplication::processEvents();

    QString error;
    const bool passed = checkStartup(&bar, &error)
        && checkLayout(&bar, screen, &error)
        && checkStudioGate(&bar, &error)
        && checkLoginAndStudio(&bar, &error)
        && checkStartMenu(&bar, &error)
        && checkSessionPublish(&bar, &error)
        && checkRealtime(&bar, &error)
        && checkNoStyleSheet(&bar, &error)
        && checkSwitchConfirm(&bar, &error)
        && checkUserDirectory(&error)
        && checkAlarmCategory(&error)
        && checkProcessStatus(&bar, &error);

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

} // namespace client
} // namespace arp
