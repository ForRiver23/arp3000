#include "client_check.h"

#include "run_window.h"
#include "sld_view.h"

#include "realtime_page.h"

#include <QApplication>
#include <QColor>
#include <QDialog>
#include <QLabel>
#include <QList>
#include <QPalette>
#include <QStringList>

#include <cstdio>

namespace arp {
namespace client {

namespace {

int fail(const QString &text)
{
    std::fprintf(stderr, "SELF_CHECK_FAIL %s\n", text.toUtf8().constData());
    return 1;
}

} // namespace

int runClientCheck()
{
    /* 自检时不弹出需要人工确认的消息框，未登录编辑的结果由返回值体现。 */
    QApplication::instance()->setProperty("arp.client.check", true);
    RunWindow window;
    window.show();
    QApplication::processEvents();

    if (window.windowTitle() != QObject::tr("主接线图")) {
        return fail(QObject::tr("启动后不是主接线图"));
    }
    const SldView *sld = window.findChild<SldView *>(QStringLiteral("sld.view"));
    if (sld == 0) {
        return fail(QObject::tr("缺少主接线图"));
    }
    if (sld->itemCount() <= 0) {
        return fail(QObject::tr("主接线图没有图元"));
    }
    const QList<QDialog *> dialogs = window.findChildren<QDialog *>();
    for (int i = 0; i < dialogs.size(); ++i) {
        if (dialogs.at(i)->isVisible()) {
            return fail(QObject::tr("启动时弹出了对话框"));
        }
    }
    if (!window.hasUnrestoredAlarm() || !window.alarmWindowVisible()) {
        return fail(QObject::tr("有未复归告警时未打开告警窗口"));
    }
    if (window.isLoggedIn() || window.editActionEnabled()) {
        return fail(QObject::tr("未登录即可编辑"));
    }
    if (window.openEdit()) {
        return fail(QObject::tr("未登录直接进入了画面编辑"));
    }
    const QWidget *editWindow = window.findChild<QWidget *>(QStringLiteral("edit.window"));
    if (editWindow != 0 && editWindow->isVisible()) {
        return fail(QObject::tr("未登录显示了编辑窗"));
    }

    QString error;
    if (!window.loginWith(QObject::tr("维护"), QString(), &error)) {
        return fail(error.isEmpty() ? QObject::tr("维护登录失败") : error);
    }
    QApplication::processEvents();
    if (!window.isLoggedIn() || !window.editActionEnabled()) {
        return fail(QObject::tr("登录后菜单仍不能编辑"));
    }
    if (!window.openEdit()) {
        return fail(QObject::tr("登录后无法打开画面编辑"));
    }
    QApplication::processEvents();

    if (!window.openRealtime()) {
        return fail(QObject::tr("无法打开实时数据"));
    }
    QApplication::processEvents();
    const arp::RealtimeWindow *rt = window.findChild<arp::RealtimeWindow *>();
    if (rt == 0 || rt->page() == 0 || rt->page()->tabCount() != 6) {
        return fail(QObject::tr("实时页不是六页"));
    }
    const QStringList titles = QStringList()
        << QObject::tr("遥测") << QObject::tr("遥信") << QObject::tr("遥脉")
        << QObject::tr("遥控") << QObject::tr("计算量") << QObject::tr("越限告警");
    for (int i = 0; i < titles.size(); ++i) {
        if (rt->page()->tabTitle(i) != titles.at(i)) {
            return fail(QObject::tr("实时页签名不符：") + rt->page()->tabTitle(i));
        }
    }
    if (rt->isActiveWindow() && window.windowTitle() != QObject::tr("主接线图")) {
        return fail(QObject::tr("主窗口标题被实时页替换"));
    }
    if (!window.styleSheet().isEmpty() || !QApplication::instance()->styleSheet().isEmpty()
        || !rt->styleSheet().isEmpty() || !rt->page()->styleSheet().isEmpty()) {
        return fail(QObject::tr("界面使用了样式表"));
    }

    const QLabel *alarm = window.findChild<QLabel *>(QStringLiteral("legend.alarm"));
    if (alarm == 0 || alarm->palette().color(QPalette::WindowText) != QColor(142, 28, 28)) {
        return fail(QObject::tr("有未复归告警时底栏告警未上色"));
    }

    std::fprintf(stdout, "SELF_CHECK_OK\n");
    return 0;
}

} // namespace client
} // namespace arp
