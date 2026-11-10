#include "run_window.h"

#include "alarm_window.h"
#include "login_dialog.h"
#include "palette.h"
#include "sld_view.h"

#include "arp/canvas/canvas_window.h"
#include "arp/canvas/sld_binding.h"
#include "arp/canvas/sld_refresher.h"
#include "realtime_page.h"

#include <QAction>
#include <QApplication>
#include <QColor>
#include <QDockWidget>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QStatusBar>

#include "arp/ui/widgets.h"

namespace arp {
namespace client {

RunWindow::RunWindow(QWidget *parent)
    : QMainWindow(parent),
      m_sld(nullptr),
      m_alarms(nullptr),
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
      m_refresher(nullptr)
{
    setObjectName(QStringLiteral("run.window"));
    setWindowTitle(tr("主接线图"));

    m_sld = new SldView(this);
    setCentralWidget(m_sld);

    // 告警窗：独立的顶层弹窗（用户要求与主接线图解耦）。父对象只用于随主窗口关闭，
    // 不嵌入主窗口版面；尺寸按字体量出，不写死像素，多分辨率下一致。
    m_alarms = new AlarmWindow(this);
    m_alarms->setObjectName(QStringLiteral("alarm.window"));
    m_alarms->setWindowFlags(Qt::Window);
    m_alarms->setWindowTitle(tr("告警窗口"));
    const QFontMetrics alarmMetrics(m_alarms->font());
    m_alarms->resize(alarmMetrics.averageCharWidth() * 130, alarmMetrics.height() * 24);

    buildTaskbar();
    refreshSessionUi();
    refreshAlarmChrome();
    resize(1180, 720);
}

bool RunWindow::isLoggedIn() const
{
    return m_session.isLoggedIn();
}

bool RunWindow::alarmWindowVisible() const
{
    return m_alarms != nullptr && m_alarms->isVisible();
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
    // 底栏「告警」可点击，随时重新打开告警弹窗；上色规则不变（仅有未复归告警时上色）。
    m_legendAlarm = new QPushButton(tr("告警"), bar);
    m_legendAlarm->setObjectName(QStringLiteral("legend.alarm"));
    m_legendAlarm->setFlat(true);
    connect(m_legendAlarm, &QPushButton::clicked, this, &RunWindow::showAlarmWindow);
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
    const bool loggedIn = m_session.isLoggedIn();
    if (m_sessionLabel != nullptr) {
        m_sessionLabel->setText(loggedIn ? tr("当前用户 %1").arg(m_session.userName()) : tr("未登录"));
    }
    if (m_loginButton != nullptr) {
        m_loginButton->setEnabled(!loggedIn);
    }
    if (m_logoutButton != nullptr) {
        m_logoutButton->setEnabled(loggedIn);
    }
    if (m_menuButton != nullptr) {
        m_menuButton->setEnabled(loggedIn);
    }
    if (m_editAction != nullptr) {
        m_editAction->setEnabled(loggedIn);
        m_editAction->setVisible(loggedIn);
    }
    if (m_taskMenu != nullptr && !loggedIn) {
        m_taskMenu->hide();
    }
}

void RunWindow::refreshAlarmChrome()
{
    const bool open = hasUnrestoredAlarm();
    // 有未复归告警时自动弹出；没有时不强行关闭，由值班员自己关。
    if (open && m_alarms != nullptr && !m_alarms->isVisible()) {
        showAlarmWindow();
    }
    Palette::tone(m_legendNormal, Palette::paper(), Palette::ink(), true);
    Palette::tone(m_legendMaint, Palette::maintBg(), Palette::maintFg(), true);
    if (open) {
        Palette::tone(m_legendAlarm, Palette::alarmBg(), Palette::alarmFg(), true);
    } else {
        Palette::tone(m_legendAlarm, QColor(), QColor(), false);
    }
}

void RunWindow::showAlarmWindow()
{
    if (m_alarms == nullptr) {
        return;
    }
    if (!m_alarms->isVisible()) {
        // 首次弹出放在主窗口右下角，留出边距；之后保持值班员拖到的位置。
        const QRect host = frameGeometry();
        const int margin = fontMetrics().height();
        QPoint at(host.right() - m_alarms->width() - margin, host.bottom() - m_alarms->height() - margin * 3);
        if (at.x() < host.left()) {
            at.setX(host.left());
        }
        if (at.y() < host.top()) {
            at.setY(host.top());
        }
        m_alarms->move(at);
    }
    m_alarms->show();
    m_alarms->raise();
}

void RunWindow::onLoginClicked()
{
    if (m_login == nullptr) {
        m_login = new LoginDialog(this);
        connect(m_login, SIGNAL(loginRequested()), this, SLOT(onLoginRequested()));
    }
    m_login->setUsers(m_directory.users());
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
        ui::Notice::warning(this, tr("登录"), error);
        return;
    }
    m_login->hide();
}

bool RunWindow::loginWith(const QString &personName, const QString &password, QString *error)
{
    ui::Role role = ui::Role::Anonymous;
    if (!m_directory.authenticate(personName, password, &role, error)) {
        return false;
    }
    m_session.begin(personName.trimmed(), role);
    refreshSessionUi();
    return true;
}

void RunWindow::logout()
{
    m_session.end();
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
    if (!m_session.isLoggedIn()) {
        /* 自检时不弹框，结果只由返回值体现。 */
        if (!QApplication::instance()->property("arp.client.check").toBool()) {
            ui::Notice::warning(this, tr("画面编辑"), tr("请先从底栏登录后再打开画面编辑。"));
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

void RunWindow::attachLive(const QString &instanceName, const arp::canvas::RuntimeCatalog &catalog)
{
    m_instance = instanceName;
    QString error;
    /* 附着失败时界面显示断链，刷新器每 2 s 重试。 */
    m_live.attach(instanceName, &error);
    attachSource(&m_live, catalog);
    m_refresher->setReattach([this]() {
        QString retryError;
        return m_live.attach(m_instance, &retryError);
    });
}

void RunWindow::attachSource(arp::realtime::LiveDataSource *source, const arp::canvas::RuntimeCatalog &catalog)
{
    m_refresher = new arp::canvas::SldRefresher(this);
    m_refresher->setSource(source);
    m_refresher->setBindings(arp::canvas::compileBindings(m_sld->document().sceneData(), catalog));
    connect(m_refresher, &arp::canvas::SldRefresher::stateChanged, m_sld,
            &SldView::applyDisplayState);
    connect(m_refresher, &arp::canvas::SldRefresher::flashPhaseChanged, m_sld, &SldView::setFlashPhase);
    connect(m_refresher, &arp::canvas::SldRefresher::connectionChanged, m_sld, &SldView::setConnected);
    connect(m_sld, SIGNAL(elementClicked(QString)), this, SLOT(onSwitchClicked(QString)));
    m_refresher->start();
}

bool RunWindow::isSwitchUnconfirmed(const QString &elementId) const
{
    return m_refresher != nullptr && m_refresher->stateOf(elementId).unconfirmed;
}

bool RunWindow::confirmSwitch(const QString &elementId)
{
    if (m_refresher == nullptr || elementId.isEmpty()) {
        return false;
    }
    if (!m_refresher->stateOf(elementId).unconfirmed) {
        return false;
    }
    const QString person = m_session.isLoggedIn() ? m_session.userName() : tr("值班员");
    return m_refresher->confirmChange(elementId, person);
}

void RunWindow::onSwitchClicked(const QString &elementId)
{
    if (m_refresher == nullptr || elementId.isEmpty() || !m_refresher->stateOf(elementId).unconfirmed) {
        return;
    }
    /* 自检时不弹框，直接确认（与其它弹框的处理一致）。 */
    if (!QApplication::instance()->property("arp.client.check").toBool()) {
        QString label = elementId;
        const QList<arp::canvas::CanvasElement> &elements = m_sld->document().sceneData().elements();
        for (int i = 0; i < elements.size(); ++i) {
            if (elements.at(i).id == elementId && !elements.at(i).label.isEmpty()) {
                label = elements.at(i).label;
            }
        }
        const QMessageBox::StandardButton answer = QMessageBox::question(
            this, tr("变位确认"), tr("确认 %1 变位？").arg(label),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes) {
            return;
        }
    }
    confirmSwitch(elementId);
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
