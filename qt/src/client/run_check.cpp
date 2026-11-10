#include "run_check.h"

#include "run_window.h"

#include "realtime_page.h"

#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QLabel>
#include <QPushButton>
#include <QTabWidget>
#include <cstdio>

namespace {

int fail(const QString &text)
{
    std::fprintf(stderr, "SELF_CHECK_FAIL %s\n", text.toUtf8().constData());
    return 1;
}

} // namespace

int runMainProgramCheck()
{
    QApplication::instance()->setProperty("arp.run.check", true);
    RunWindow window;
    window.show();
    QApplication::processEvents();

    if (window.windowTitle() != QObject::tr("主接线图")) {
        return fail(QObject::tr("启动后不是主接线图"));
    }
    if (window.findChild<QWidget *>(QStringLiteral("sld.view")) == 0) {
        return fail(QObject::tr("缺少主接线图"));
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
    if (window.isLoggedIn()) {
        return fail(QObject::tr("启动时已处于登录状态"));
    }
    if (!window.menuButtonEnabled() || !window.editActionEnabled() || !window.editActionVisible()) {
        return fail(QObject::tr("未登录时菜单或画面编辑不可点"));
    }
    if (window.openEdit()) {
        return fail(QObject::tr("未登录直接进入了画面编辑"));
    }
    if (window.findChild<QWidget *>(QStringLiteral("edit.window")) != 0
        && window.findChild<QWidget *>(QStringLiteral("edit.window"))->isVisible()) {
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
    QWidget *edit = window.findChild<QWidget *>(QStringLiteral("edit.window"));
    if (edit == 0 || !edit->isVisible()) {
        return fail(QObject::tr("登录后未显示编辑窗"));
    }
    const QList<QAction *> editActions = edit->findChildren<QAction *>();
    bool sawSaveBack = false;
    for (int i = 0; i < editActions.size(); ++i) {
        const QString text = editActions.at(i)->text();
        if (text.contains(QStringLiteral("版本通道"))) {
            return fail(QObject::tr("编辑窗仍有旧版保存文案：") + text);
        }
        if (text == QObject::tr("保存写回")) {
            sawSaveBack = true;
        }
    }
    if (!sawSaveBack) {
        return fail(QObject::tr("编辑窗没有「保存写回」"));
    }

    if (!window.openRealtime()) {
        return fail(QObject::tr("无法打开实时数据"));
    }
    QApplication::processEvents();
    arp::RealtimeWindow *rt = window.findChild<arp::RealtimeWindow *>();
    if (rt == 0 || rt->page() == 0 || rt->page()->tabCount() != 6) {
        return fail(QObject::tr("实时页不是六页"));
    }
    const QStringList titles = QStringList()
        << QObject::tr("遥测") << QObject::tr("遥信") << QObject::tr("遥脉")
        << QObject::tr("遥控") << QObject::tr("计算") << QObject::tr("越限");
    for (int i = 0; i < titles.size(); ++i) {
        if (rt->page()->tabTitle(i) != titles.at(i)) {
            return fail(QObject::tr("实时页签名不符：") + rt->page()->tabTitle(i));
        }
    }
    if (rt->isActiveWindow() && window.windowTitle() != QObject::tr("主接线图")) {
        return fail(QObject::tr("主窗口标题被实时页替换"));
    }
    // 树内 RealtimePage 构造时会给自己挂模块样式表，该页自检要读这段文案。
    // 宿主不调用 setStyleSheet / draw_style::apply，只拒绝应用、主窗、编辑窗和实时窗口壳上的样式表。
    if (!window.styleSheet().isEmpty() || !qApp->styleSheet().isEmpty()
        || !rt->styleSheet().isEmpty() || !edit->styleSheet().isEmpty()) {
        return fail(QObject::tr("界面使用了样式表"));
    }

    QLabel *alarm = window.findChild<QLabel *>(QStringLiteral("legend.alarm"));
    if (alarm == 0 || alarm->palette().color(QPalette::WindowText) != QColor(142, 28, 28)) {
        return fail(QObject::tr("有未复归告警时底栏告警未上色"));
    }

    std::fprintf(stdout, "SELF_CHECK_OK\n");
    return 0;
}
