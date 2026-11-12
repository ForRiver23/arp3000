#include "client_check.h"

#include "alarm_feed.h"
#include "alarm_window.h"
#include "memory_user_directory.h"
#include "palette.h"
#include "arp/realtime/live_data_source.h"
#include "arp/canvas/sld_binding.h"
#include "arp/ui/login_dialog.h"
#include "arp/ui/widgets.h"
#include "process_status_source.h"
#include "sld_view.h"
#include "task_bar.h"
#include "task_button.h"

#include "realtime_page.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QColor>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QList>
#include <QMenu>
#include <QMenuBar>
#include <QPalette>
#include <QPushButton>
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

/* 任务栏外观（docs/ui/runtime-shell.md 第 2 节）：开始按钮带系统菜单，窗口按钮标出已打开的窗口，
 * 告警灯写明未确认条数并闪烁，进程状态取不到时用通讯中断的灰灯，两行时钟，控件都没被挤小。 */
bool checkTaskbarChrome(TaskBar *bar, QString *error)
{
    const TaskButton *system = bar->findChild<TaskButton *>(QStringLiteral("taskbar.system"));
    if (system == nullptr || system->kind() != TaskButton::Kind::Start || system->menu() == nullptr) {
        return failWith(error, QObject::tr("任务栏缺少系统菜单"));
    }
    const char *items[] = {"menu.sld", "menu.alarm", "menu.realtime", "menu.studio", "menu.exit"};
    for (int i = 0; i < 5; ++i) {
        if (system->menu()->findChild<QAction *>(QString::fromLatin1(items[i])) == nullptr
            && bar->findChild<QAction *>(QString::fromLatin1(items[i])) == nullptr) {
            return failWith(error, QObject::tr("系统菜单缺少 %1").arg(QString::fromLatin1(items[i])));
        }
    }
    const TaskButton *sldButton = bar->findChild<TaskButton *>(QStringLiteral("taskbar.window.sld"));
    const TaskButton *rtButton = bar->findChild<TaskButton *>(QStringLiteral("taskbar.window.realtime"));
    if (sldButton == nullptr || rtButton == nullptr || !sldButton->isActive() || rtButton->isActive()) {
        return failWith(error, QObject::tr("窗口按钮没有标出已打开的窗口"));
    }
    const TaskButton *alarm = bar->findChild<TaskButton *>(QStringLiteral("taskbar.alarm"));
    const AlarmWindow *alarms = bar->findChild<AlarmWindow *>(QStringLiteral("alarm.window"));
    if (alarm == nullptr || alarms == nullptr || !alarm->hasLamp() || !alarm->lampBlinking()
        || !alarm->text().contains(QString::number(alarms->unrestoredCount()))) {
        return failWith(error, QObject::tr("告警灯没有写明未确认条数或没有闪烁"));
    }
    const arp::ui::StatusLamp *lamp = bar->findChild<arp::ui::StatusLamp *>(QStringLiteral("taskbar.process.lamp"));
    if (lamp == nullptr || lamp->tone() != arp::ui::StatusTone::CommBreak) {
        return failWith(error, QObject::tr("进程守护未运行时进程灯不是通讯中断色"));
    }
    const QLabel *clock = bar->findChild<QLabel *>(QStringLiteral("taskbar.clock"));
    const QLabel *date = bar->findChild<QLabel *>(QStringLiteral("taskbar.date"));
    if (clock == nullptr || date == nullptr || clock->text().count(QLatin1Char(':')) != 2
        || !date->text().contains(QObject::tr("星期"))) {
        return failWith(error, QObject::tr("任务栏时钟不是时间加日期星期两行"));
    }
    const QList<QWidget *> parts = bar->findChildren<QWidget *>();
    for (int i = 0; i < parts.size(); ++i) {
        QWidget *part = parts.at(i);
        if (part->parentWidget() != bar && part->parentWidget() != clock->parentWidget()) {
            continue;
        }
        if (!part->isVisible() || part->isWindow()) {
            continue;
        }
        const QRect inBar(part->mapTo(bar, QPoint(0, 0)), part->size());
        if (!bar->rect().contains(inBar) || part->width() < part->minimumSizeHint().width()) {
            return failWith(error, QObject::tr("任务栏控件被裁切：%1").arg(part->objectName()));
        }
    }
    return true;
}

/* 登录框：从任务栏打开，在主接线图中央；未设置口令的用户口令框置灰；
 * 核对失败时原因写在框内、口令清空、框不关；成功后关框，任务栏换成用户名和「注销」。 */
bool checkLoginDialog(TaskBar *bar, QString *error)
{
    QAbstractButton *session = bar->findChild<QAbstractButton *>(QStringLiteral("taskbar.session"));
    if (session == nullptr || session->text() != QObject::tr("登录")) {
        return failWith(error, QObject::tr("任务栏缺少登录按钮"));
    }
    session->click();
    QApplication::processEvents();
    arp::ui::LoginDialog *dialog = bar->findChild<arp::ui::LoginDialog *>(QStringLiteral("login.dialog"));
    if (dialog == nullptr || !dialog->isVisible()) {
        return failWith(error, QObject::tr("单击登录没有打开登录框"));
    }
    if (!bar->sldView()->geometry().contains(dialog->geometry().center())) {
        return failWith(error, QObject::tr("登录框不在主接线图中央"));
    }
    QComboBox *user = dialog->findChild<QComboBox *>(QStringLiteral("login.user"));
    QLineEdit *password = dialog->findChild<QLineEdit *>(QStringLiteral("login.password"));
    QLabel *detail = dialog->findChild<QLabel *>(QStringLiteral("login.detail"));
    if (user == nullptr || password == nullptr || detail == nullptr
        || user->findText(QObject::tr("维护")) < 0 || user->findText(QObject::tr("值班员")) < 0) {
        return failWith(error, QObject::tr("登录框用户不全"));
    }
    user->setCurrentIndex(user->findText(QObject::tr("值班员")));
    if (!password->isEnabled() || password->echoMode() != QLineEdit::Password
        || !detail->text().contains(QObject::tr("值班"))) {
        return failWith(error, QObject::tr("已设置口令的用户不能输入口令或没有写明角色"));
    }
    password->setText(QStringLiteral("not-the-password"));
    QPushButton *submit = dialog->findChild<QPushButton *>(QStringLiteral("login.submit"));
    if (submit == nullptr) {
        return failWith(error, QObject::tr("登录框缺少登录按钮"));
    }
    submit->click();
    QApplication::processEvents();
    if (bar->isLoggedIn() || !dialog->isVisible() || dialog->errorText().isEmpty() || !password->text().isEmpty()) {
        return failWith(error, QObject::tr("口令错误时没有在框内写明原因或没有清空口令"));
    }
    user->setCurrentIndex(user->findText(QObject::tr("维护")));
    if (password->isEnabled() || !dialog->errorText().isEmpty()) {
        return failWith(error, QObject::tr("未设置口令的用户口令框没有置灰，或改选用户后仍留着失败原因"));
    }
    submit->click();
    QApplication::processEvents();
    const QLabel *name = bar->findChild<QLabel *>(QStringLiteral("taskbar.user"));
    if (!bar->isLoggedIn() || dialog->isVisible() || name == nullptr || name->text() != QObject::tr("维护")
        || session->text() != QObject::tr("注销")) {
        return failWith(error, QObject::tr("登录成功后任务栏没有换成用户名和注销"));
    }
    session->click();
    QApplication::processEvents();
    if (bar->isLoggedIn() || session->text() != QObject::tr("登录")) {
        return failWith(error, QObject::tr("注销后没有回到未登录"));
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
    const TaskButton *rtButton = bar->findChild<TaskButton *>(QStringLiteral("taskbar.window.realtime"));
    if (rtButton == nullptr || !rtButton->isActive()) {
        return failWith(error, QObject::tr("打开实时数据后窗口按钮没有标出"));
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

bool checkNoStyleSheet(TaskBar *bar, QString *error)
{
    const arp::RealtimeWindow *rt = bar->findChild<arp::RealtimeWindow *>();
    if (!bar->styleSheet().isEmpty() || !bar->sldView()->styleSheet().isEmpty()
        || !qApp->styleSheet().isEmpty()
        || rt == nullptr || !rt->styleSheet().isEmpty() || !rt->page()->styleSheet().isEmpty()) {
        return failWith(error, QObject::tr("界面使用了样式表"));
    }
    const QList<QWidget *> widgets = bar->findChildren<QWidget *>();
    for (int i = 0; i < widgets.size(); ++i) {
        if (!widgets.at(i)->styleSheet().isEmpty()) {
            return failWith(error, QObject::tr("界面使用了样式表：%1").arg(widgets.at(i)->objectName()));
        }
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
        && checkTaskbarChrome(&bar, &error)
        && checkStudioGate(&bar, &error)
        && checkLoginDialog(&bar, &error)
        && checkLoginAndStudio(&bar, &error)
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
