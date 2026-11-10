#include "run_window.h"

#include "alarm_window.h"
#include "login_dialog.h"
#include "palette.h"
#include "sld_view.h"

#include "arp_canvas/canvas_window.h"
#include "realtime_page.h"

#include <QAction>
#include <QApplication>
#include <QByteArray>
#include <QColor>
#include <QDockWidget>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QStatusBar>

namespace arp {
namespace client {

namespace {

/* 内存样例的值班员口令只从环境变量读，不进仓库；M3 接 CFGSYSUSER 后删除。 */
QString sampleOperatorPassword()
{
    return QString::fromUtf8(qgetenv("ARP_CLIENT_SAMPLE_PASSWORD"));
}

} // namespace

RunWindow::RunWindow(QWidget *parent)
    : QMainWindow(parent),
      m_sld(nullptr),
      m_alarms(nullptr),
      m_alarmDock(nullptr),
      m_login(nullptr),
      m_editWindow(nullptr),
      m_realtime(nullptr),
      m_sessionLabel(nullptr),
      m_historyLabel(nullptr),
      m_calcLabel(nullptr),
      m_legendNormal(nullptr),
      m_legendAlarm(nullptr),
      m_legendMaint(nullptr),
      m_loginButton(nullptr),
      m_logoutButton(nullptr),
      m_menuButton(nullptr),
      m_realtimeButton(nullptr),
      m_taskMenu(nullptr),
      m_editAction(nullptr),
      m_loggedIn(false)
{
    setObjectName(QStringLiteral("run.window"));
    setWindowTitle(tr("主接线图"));

    m_sld = new SldView(this);
    setCentralWidget(m_sld);

    m_alarms = new AlarmWindow(this);
    m_alarmDock = new QDockWidget(tr("告警窗口"), this);
    m_alarmDock->setObjectName(QStringLiteral("alarm.dock"));
    m_alarmDock->setWidget(m_alarms);
    m_alarmDock->setAllowedAreas(Qt::RightDockWidgetArea | Qt::BottomDockWidgetArea);
    addDockWidget(Qt::RightDockWidgetArea, m_alarmDock);

    buildTaskbar();
    refreshSessionUi();
    refreshAlarmChrome();
    resize(1180, 720);
}

bool RunWindow::isLoggedIn() const
{
    return m_loggedIn;
}

bool RunWindow::alarmWindowVisible() const
{
    return m_alarmDock != nullptr && m_alarmDock->isVisible();
}

bool RunWindow::hasUnrestoredAlarm() const
{
    return m_alarms != nullptr && m_alarms->hasUnrestored();
}

bool RunWindow::editActionEnabled() const
{
    return m_editAction != nullptr && m_editAction->isEnabled();
}

void RunWindow::buildTaskbar()
{
    QWidget *bar = new QWidget(this);
    bar->setObjectName(QStringLiteral("taskbar"));
    QHBoxLayout *layout = new QHBoxLayout(bar);
    layout->setContentsMargins(Palette::gap(), Palette::gap(), Palette::gap(), Palette::gap());
    layout->setSpacing(Palette::gap());

    m_sessionLabel = new QLabel(tr("未登录"), bar);
    m_sessionLabel->setObjectName(QStringLiteral("taskbar.session"));
    m_loginButton = new QPushButton(tr("登录"), bar);
    m_loginButton->setObjectName(QStringLiteral("taskbar.login"));
    m_logoutButton = new QPushButton(tr("退出登录"), bar);
    m_logoutButton->setObjectName(QStringLiteral("taskbar.logout"));

    m_taskMenu = new QMenu(bar);
    m_editAction = m_taskMenu->addAction(tr("画面编辑"));
    m_editAction->setObjectName(QStringLiteral("menu.edit.drawing"));
    connect(m_editAction, SIGNAL(triggered()), this, SLOT(onEditDrawing()));

    m_menuButton = new QPushButton(tr("菜单"), bar);
    m_menuButton->setObjectName(QStringLiteral("taskbar.menu"));
    m_menuButton->setMenu(m_taskMenu);

    m_realtimeButton = new QPushButton(tr("实时数据"), bar);
    m_realtimeButton->setObjectName(QStringLiteral("taskbar.realtime"));
    connect(m_loginButton, SIGNAL(clicked(bool)), this, SLOT(onLoginClicked()));
    connect(m_logoutButton, SIGNAL(clicked(bool)), this, SLOT(onLogoutClicked()));
    connect(m_realtimeButton, SIGNAL(clicked(bool)), this, SLOT(onOpenRealtime()));

    m_historyLabel = new QLabel(tr("历史存储：后台运行"), bar);
    m_historyLabel->setObjectName(QStringLiteral("taskbar.history"));
    m_calcLabel = new QLabel(tr("计算引擎：后台运行"), bar);
    m_calcLabel->setObjectName(QStringLiteral("taskbar.calc"));

    m_legendNormal = new QLabel(tr("正常"), bar);
    m_legendNormal->setObjectName(QStringLiteral("legend.normal"));
    m_legendAlarm = new QLabel(tr("告警"), bar);
    m_legendAlarm->setObjectName(QStringLiteral("legend.alarm"));
    m_legendMaint = new QLabel(tr("检修"), bar);
    m_legendMaint->setObjectName(QStringLiteral("legend.maintenance"));

    layout->addWidget(m_sessionLabel);
    layout->addWidget(m_loginButton);
    layout->addWidget(m_logoutButton);
    layout->addWidget(m_menuButton);
    layout->addWidget(m_realtimeButton);
    layout->addSpacing(12);
    layout->addWidget(m_historyLabel);
    layout->addWidget(m_calcLabel);
    layout->addStretch(1);
    layout->addWidget(m_legendNormal);
    layout->addWidget(m_legendAlarm);
    layout->addWidget(m_legendMaint);

    QStatusBar *status = statusBar();
    status->setSizeGripEnabled(true);
    status->addPermanentWidget(bar, 1);
}

void RunWindow::refreshSessionUi()
{
    if (m_sessionLabel != nullptr) {
        m_sessionLabel->setText(m_loggedIn ? tr("当前用户 %1").arg(m_userName) : tr("未登录"));
    }
    if (m_loginButton != nullptr) {
        m_loginButton->setEnabled(!m_loggedIn);
    }
    if (m_logoutButton != nullptr) {
        m_logoutButton->setEnabled(m_loggedIn);
    }
    if (m_menuButton != nullptr) {
        m_menuButton->setEnabled(m_loggedIn);
    }
    if (m_editAction != nullptr) {
        m_editAction->setEnabled(m_loggedIn);
        m_editAction->setVisible(m_loggedIn);
    }
    if (m_taskMenu != nullptr && !m_loggedIn) {
        m_taskMenu->hide();
    }
}

void RunWindow::refreshAlarmChrome()
{
    const bool open = hasUnrestoredAlarm();
    if (m_alarmDock != nullptr) {
        m_alarmDock->setVisible(open);
        if (open) {
            m_alarmDock->show();
            m_alarmDock->raise();
        }
    }
    Palette::tone(m_legendNormal, Palette::paper(), Palette::ink(), true);
    Palette::tone(m_legendMaint, Palette::maintBg(), Palette::maintFg(), true);
    if (open) {
        Palette::tone(m_legendAlarm, Palette::alarmBg(), Palette::alarmFg(), true);
    } else {
        Palette::tone(m_legendAlarm, QColor(), QColor(), false);
    }
}

void RunWindow::onLoginClicked()
{
    if (m_login == nullptr) {
        m_login = new LoginDialog(this);
        connect(m_login, SIGNAL(loginRequested()), this, SLOT(onLoginRequested()));
    }
    m_login->reload();
    m_login->show();
    m_login->raise();
    m_login->activateWindow();
}

void RunWindow::onLogoutClicked()
{
    logout();
}

void RunWindow::onLoginRequested()
{
    if (m_login == nullptr) {
        return;
    }
    QString error;
    const bool ok = loginWith(m_login->personName(), m_login->password(), &error);
    m_login->clearSecret();
    if (!ok) {
        QMessageBox box(this);
        box.setIcon(QMessageBox::Warning);
        box.setWindowTitle(tr("登录"));
        box.setText(error);
        box.addButton(tr("确定"), QMessageBox::AcceptRole);
        box.exec();
        return;
    }
    m_login->hide();
}

bool RunWindow::loginWith(const QString &personName, const QString &password, QString *error)
{
    const QString name = personName.trimmed();
    const bool needPassword = name == tr("值班员");
    if (name != tr("维护") && name != tr("监视") && !needPassword) {
        if (error != nullptr) {
            *error = tr("用户不存在");
        }
        return false;
    }
    if (!needPassword && !password.isEmpty()) {
        if (error != nullptr) {
            *error = tr("该用户未设置口令");
        }
        return false;
    }
    if (needPassword) {
        const QString sample = sampleOperatorPassword();
        if (sample.isEmpty()) {
            if (error != nullptr) {
                *error = tr("值班员口令未配置：请设置环境变量 ARP_CLIENT_SAMPLE_PASSWORD");
            }
            return false;
        }
        if (password != sample) {
            if (error != nullptr) {
                *error = tr("口令不正确");
            }
            return false;
        }
    }
    m_loggedIn = true;
    m_userName = name;
    refreshSessionUi();
    return true;
}

void RunWindow::logout()
{
    m_loggedIn = false;
    m_userName.clear();
    if (m_editWindow != nullptr) {
        m_editWindow->hide();
    }
    refreshSessionUi();
}

void RunWindow::onEditDrawing()
{
    openEdit();
}

bool RunWindow::openEdit()
{
    if (!m_loggedIn) {
        /* 自检时不弹框，结果只由返回值体现。 */
        if (!QApplication::instance()->property("arp.client.check").toBool()) {
            QMessageBox box(this);
            box.setIcon(QMessageBox::Warning);
            box.setWindowTitle(tr("画面编辑"));
            box.setText(tr("请先从底栏登录后再打开画面编辑。"));
            box.addButton(tr("确定"), QMessageBox::AcceptRole);
            box.exec();
        }
        return false;
    }
    if (m_editWindow == nullptr) {
        m_editWindow = new arp::canvas::CanvasWindow(this);
        m_editWindow->setObjectName(QStringLiteral("edit.window"));
        m_editWindow->setWindowTitle(tr("画面编辑"));
        m_editWindow->setWindowFlags(Qt::Window);
    }
    m_editWindow->show();
    m_editWindow->raise();
    m_editWindow->activateWindow();
    return true;
}

void RunWindow::onOpenRealtime()
{
    openRealtime();
}

bool RunWindow::openRealtime()
{
    if (m_realtime == nullptr) {
        m_realtime = new arp::RealtimeWindow(this);
        m_realtime->setObjectName(QStringLiteral("realtime.window"));
        m_realtime->setWindowFlags(Qt::Window);
    }
    m_realtime->show();
    m_realtime->raise();
    m_realtime->activateWindow();
    return true;
}

} // namespace client
} // namespace arp
