#include "client_check.h"

#include "alarm_feed.h"
#include "memory_user_directory.h"
#include "palette.h"
#include "arp/realtime/live_data_source.h"
#include "arp_canvas/sld_binding.h"
#include "process_status_source.h"
#include "run_window.h"
#include "sld_view.h"

#include "realtime_page.h"

#include <QApplication>
#include <QColor>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialog>
#include <QLabel>
#include <QList>
#include <QPalette>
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

bool checkStartup(RunWindow *window, QString *error)
{
    if (window->windowTitle() != QObject::tr("主接线图")) {
        return failWith(error, QObject::tr("启动后不是主接线图"));
    }
    const SldView *sld = window->findChild<SldView *>(QStringLiteral("sld.view"));
    if (sld == nullptr) {
        return failWith(error, QObject::tr("缺少主接线图"));
    }
    if (sld->itemCount() <= 0) {
        return failWith(error, QObject::tr("主接线图没有图元"));
    }
    const QList<QDialog *> dialogs = window->findChildren<QDialog *>();
    for (int i = 0; i < dialogs.size(); ++i) {
        if (dialogs.at(i)->isVisible()) {
            return failWith(error, QObject::tr("启动时弹出了对话框"));
        }
    }
    if (!window->hasUnrestoredAlarm() || !window->alarmWindowVisible()) {
        return failWith(error, QObject::tr("有未复归告警时未打开告警窗口"));
    }
    // 底栏「告警」是可点击的按钮（用于重新打开告警弹窗），按文字色核对上色。
    const QWidget *alarm = window->findChild<QWidget *>(QStringLiteral("legend.alarm"));
    if (alarm == nullptr || alarm->palette().color(QPalette::WindowText) != Palette::alarmFg()
        || alarm->palette().color(QPalette::ButtonText) != Palette::alarmFg()) {
        return failWith(error, QObject::tr("有未复归告警时底栏告警未上色"));
    }
    return true;
}

bool checkEditGate(RunWindow *window, QString *error)
{
    if (window->isLoggedIn() || window->editActionEnabled()) {
        return failWith(error, QObject::tr("未登录即可编辑"));
    }
    if (window->openEdit()) {
        return failWith(error, QObject::tr("未登录直接进入了画面编辑"));
    }
    const QWidget *editWindow = window->findChild<QWidget *>(QStringLiteral("edit.window"));
    if (editWindow != nullptr && editWindow->isVisible()) {
        return failWith(error, QObject::tr("未登录显示了编辑窗"));
    }
    return true;
}

bool checkLoginAndEdit(RunWindow *window, QString *error)
{
    QString loginError;
    if (!window->loginWith(QObject::tr("维护"), QString(), &loginError)) {
        return failWith(error, loginError.isEmpty() ? QObject::tr("维护登录失败") : loginError);
    }
    QApplication::processEvents();
    if (!window->isLoggedIn() || !window->editActionEnabled()) {
        return failWith(error, QObject::tr("登录后菜单仍不能编辑"));
    }
    if (!window->openEdit()) {
        return failWith(error, QObject::tr("登录后无法打开画面编辑"));
    }
    QApplication::processEvents();
    return true;
}

bool checkRealtime(RunWindow *window, QString *error)
{
    if (!window->openRealtime()) {
        return failWith(error, QObject::tr("无法打开实时数据"));
    }
    QApplication::processEvents();
    const arp::RealtimeWindow *rt = window->findChild<arp::RealtimeWindow *>();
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
    if (rt->isActiveWindow() && window->windowTitle() != QObject::tr("主接线图")) {
        return failWith(error, QObject::tr("主窗口标题被实时页替换"));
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
bool checkProcessStatus(QString *error)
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
bool checkSwitchConfirm(RunWindow *window, QString *error)
{
    SldView *sld = window->findChild<SldView *>(QStringLiteral("sld.view"));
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
    window->logout();
    static RecordingLiveSource source;
    arp::realtime::LivePoint point;
    point.value = 1.0;
    point.status = 0;
    point.timeTag = QDateTime::currentMSecsSinceEpoch();
    point.unacked = true;
    source.setDigital(4, point);
    window->attachSource(&source, arp::canvas::RuntimeCatalog());
    QApplication::processEvents();
    if (!window->isSwitchUnconfirmed(elementId)) {
        return failWith(error, QObject::tr("变位未确认的开关没有标为未确认"));
    }
    /* 模拟单击：与场景发出的选择变化走同一条信号。 */
    sld->elementClicked(elementId);
    if (window->isSwitchUnconfirmed(elementId)) {
        return failWith(error, QObject::tr("单击确认后仍为未确认"));
    }
    if (source.m_acknowledged != QList<qint64>() << 4
        || source.m_persons.size() != 1 || source.m_persons.at(0) != QObject::tr("值班员")) {
        return failWith(error, QObject::tr("确认队列里没有这条确认"));
    }
    return true;
}

bool checkNoStyleSheet(RunWindow *window, QString *error)
{
    const arp::RealtimeWindow *rt = window->findChild<arp::RealtimeWindow *>();
    if (!window->styleSheet().isEmpty() || !qApp->styleSheet().isEmpty()
        || rt == nullptr || !rt->styleSheet().isEmpty() || !rt->page()->styleSheet().isEmpty()) {
        return failWith(error, QObject::tr("界面使用了样式表"));
    }
    return true;
}

} // namespace

int runClientCheck()
{
    QApplication::instance()->setProperty("arp.client.check", true);
    RunWindow window;
    window.show();
    QApplication::processEvents();

    QString error;
    const bool passed = checkStartup(&window, &error)
        && checkEditGate(&window, &error)
        && checkLoginAndEdit(&window, &error)
        && checkRealtime(&window, &error)
        && checkNoStyleSheet(&window, &error)
        && checkSwitchConfirm(&window, &error)
        && checkUserDirectory(&error)
        && checkAlarmCategory(&error)
        && checkProcessStatus(&error);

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
