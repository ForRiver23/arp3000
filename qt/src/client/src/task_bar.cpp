#include "task_bar.h"

#include "alarm_feed.h"
#include "alarm_model.h"
#include "alarm_window.h"
#include "login_dialog.h"
#include "memory_user_directory.h"
#include "palette.h"
#include "process_status_source.h"
#include "sld_view.h"

#include "arp/canvas/sld_binding.h"
#include "arp/canvas/sld_refresher.h"
#include "arp/db/database.h"
#include "arp/operate/db_user_directory.h"
#include "arp/ui/widgets.h"
#include "realtime_page.h"

#include <QAction>
#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QProcess>
#include <QRegularExpression>
#include <QScreen>
#include <QSize>
#include <QStringList>
#include <QTimer>
#include <QToolButton>

#if defined(Q_OS_WIN)
#include <qt_windows.h>
#endif

namespace arp {
namespace client {

namespace {

const int kClockTickMs = 1000;
const int kStatusPollMs = 2000;
const char kDefaultStatusName[] = "arp_launcher_status";
const char kStudioProgram[] = "arp_studio";

QToolButton *barButton(const QString &text, const QString &name, QWidget *parent)
{
    QToolButton *button = new QToolButton(parent);
    button->setText(text);
    button->setObjectName(name);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    return button;
}

QFrame *barSeparator(QWidget *parent)
{
    QFrame *line = new QFrame(parent);
    line->setFrameShape(QFrame::VLine);
    line->setFrameShadow(QFrame::Sunken);
    return line;
}

/* 守护进程报告的状态里，这几种算异常，要在任务栏点名。 */
QString faultText(const QString &state)
{
    if (state == QLatin1String("failed")) {
        return TaskBar::tr("故障");
    }
    if (state == QLatin1String("restarting")) {
        return TaskBar::tr("重启中");
    }
    if (state == QLatin1String("blocked")) {
        return TaskBar::tr("已阻止");
    }
    if (state == QLatin1String("stopped")) {
        return TaskBar::tr("已停止");
    }
    return QString();
}

QString withExeSuffix(const QString &path)
{
#if defined(Q_OS_WIN)
    return path + QStringLiteral(".exe");
#else
    return path;
#endif
}

/* 任务栏置顶后，作为它子窗口的主接线图在 Windows 上也会变成置顶，全屏后盖住告警窗、实时数据和组态工具。
 * 显示前解除这个所有关系，任务栏仍置顶，画面窗口可以互相切换。 */
void releaseTopmostOwner(QWidget *window)
{
#if defined(Q_OS_WIN)
    if (window == nullptr) {
        return;
    }
    HWND hwnd = reinterpret_cast<HWND>(window->winId());
    SetWindowLongPtr(hwnd, GWLP_HWNDPARENT, 0);
    SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
#else
    Q_UNUSED(window);
#endif
}

void showInFront(QWidget *window)
{
    if (window == nullptr) {
        return;
    }
    window->show();
    releaseTopmostOwner(window);
    window->raise();
    window->activateWindow();
}

QString studioProgramPath()
{
    const QDir dir(QCoreApplication::applicationDirPath());
    const QString installed = dir.filePath(withExeSuffix(QString::fromLatin1(kStudioProgram)));
    if (QFileInfo::exists(installed)) {
        return installed;
    }
    const QString built = QFileInfo(dir.filePath(withExeSuffix(QStringLiteral("../studio/arp_studio_main")))).absoluteFilePath();
    if (QFileInfo::exists(built)) {
        return built;
    }
    return installed;
}

} // namespace

TaskBar::TaskBar(QWidget *parent)
    : QWidget(parent),
      m_sld(nullptr),
      m_alarms(nullptr),
      m_login(nullptr),
      m_realtime(nullptr),
      m_systemButton(nullptr),
      m_userLabel(nullptr),
      m_sessionButton(nullptr),
      m_processLabel(nullptr),
      m_alarmButton(nullptr),
      m_clockLabel(nullptr),
      m_studioAction(nullptr),
      m_exitAction(nullptr),
      m_statusTimer(nullptr),
      m_alarmTimer(nullptr),
      m_refresher(nullptr),
      m_statusName(QString::fromLatin1(kDefaultStatusName)),
      m_directory(new MemoryUserDirectory)
{
    setObjectName(QStringLiteral("taskbar"));
    setWindowTitle(tr("任务栏"));
    // 贴在屏幕底部的一条：无边框、置顶，主接线图和弹窗都盖不住它。
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    setAutoFillBackground(true);
    prepareWindow(this);

    // 主接线图窗口只显示图元和实时动画：无边框，没有菜单、按钮、状态栏。
    m_sld = new SldView(this);
    m_sld->setWindowFlags(Qt::Window | Qt::FramelessWindowHint);
    m_sld->setWindowTitle(tr("主接线图"));
    prepareWindow(m_sld);

    // 告警窗是独立弹窗；尺寸按字体量出，不写死像素，多分辨率下一致。
    m_alarms = new AlarmWindow(this);
    m_alarms->setObjectName(QStringLiteral("alarm.window"));
    m_alarms->setWindowFlags(Qt::Window);
    m_alarms->setWindowTitle(tr("告警窗口"));
    const QFontMetrics alarmMetrics(m_alarms->font());
    m_alarms->resize(alarmMetrics.averageCharWidth() * 130, alarmMetrics.height() * 24);
    prepareWindow(m_alarms);

    buildBar();
    refreshSessionUi();
    refreshAlarmChrome();

    QTimer *clock = new QTimer(this);
    clock->setInterval(kClockTickMs);
    connect(clock, &QTimer::timeout, this, &TaskBar::onClockTick);
    clock->start();
    onClockTick();

    m_statusTimer = new QTimer(this);
    m_statusTimer->setInterval(kStatusPollMs);
    connect(m_statusTimer, &QTimer::timeout, this, &TaskBar::onStatusTick);
}

TaskBar::~TaskBar() = default;

SldView *TaskBar::sldView() const
{
    return m_sld;
}

bool TaskBar::inCheck() const
{
    return QApplication::instance()->property("arp.client.check").toBool();
}

/* 截图模式下所有窗口都不上屏：不闪、不抢焦点，尺寸也不受屏幕大小限制。 */
void TaskBar::prepareWindow(QWidget *window) const
{
    if (QApplication::instance()->property("arp.client.snap").toBool()) {
        window->setAttribute(Qt::WA_DontShowOnScreen, true);
    }
}

void TaskBar::buildBar()
{
    QHBoxLayout *layout = new QHBoxLayout(this);
    const int gap = Palette::gap();
    layout->setContentsMargins(gap, gap / 2, gap, gap / 2);
    layout->setSpacing(gap);

    m_systemButton = barButton(tr("系统"), QStringLiteral("taskbar.system"), this);
    m_systemButton->setPopupMode(QToolButton::InstantPopup);
    m_systemButton->setMenu(buildSystemMenu());

    m_userLabel = new QLabel(this);
    m_userLabel->setObjectName(QStringLiteral("taskbar.user"));
    m_sessionButton = barButton(tr("登录"), QStringLiteral("taskbar.session"), this);
    connect(m_sessionButton, &QToolButton::clicked, this, &TaskBar::onSessionClicked);

    m_processLabel = new QLabel(this);
    m_processLabel->setObjectName(QStringLiteral("taskbar.process"));
    m_processLabel->setAutoFillBackground(true);
    // 告警灯：有未复归告警时上色，单击随时重新打开告警窗。
    m_alarmButton = barButton(tr("告警"), QStringLiteral("taskbar.alarm"), this);
    connect(m_alarmButton, &QToolButton::clicked, this, &TaskBar::onShowAlarms);
    m_clockLabel = new QLabel(this);
    m_clockLabel->setObjectName(QStringLiteral("taskbar.clock"));

    layout->addWidget(m_systemButton);
    layout->addWidget(barSeparator(this));
    layout->addWidget(m_userLabel);
    layout->addWidget(m_sessionButton);
    layout->addStretch(1);
    layout->addWidget(m_processLabel);
    layout->addWidget(barSeparator(this));
    layout->addWidget(m_alarmButton);
    layout->addWidget(barSeparator(this));
    layout->addWidget(m_clockLabel);

    Palette::applyBar(this);
    const QList<QWidget *> children = findChildren<QWidget *>();
    for (int i = 0; i < children.size(); ++i) {
        QFrame *line = qobject_cast<QFrame *>(children.at(i));
        if (line != nullptr && line->frameShape() == QFrame::VLine) {
            line->setPalette(palette());
            continue;
        }
        Palette::applyBar(children.at(i));
    }
    Palette::applyClock(m_clockLabel);
}

QMenu *TaskBar::buildSystemMenu()
{
    QMenu *menu = new QMenu(this);
    menu->setObjectName(QStringLiteral("taskbar.menu"));

    QAction *sld = menu->addAction(tr("主接线图"));
    sld->setObjectName(QStringLiteral("menu.sld"));
    connect(sld, &QAction::triggered, this, &TaskBar::onShowSld);
    QAction *alarms = menu->addAction(tr("告警窗"));
    alarms->setObjectName(QStringLiteral("menu.alarm"));
    connect(alarms, &QAction::triggered, this, &TaskBar::onShowAlarms);
    QAction *realtime = menu->addAction(tr("实时数据"));
    realtime->setObjectName(QStringLiteral("menu.realtime"));
    connect(realtime, &QAction::triggered, this, &TaskBar::onOpenRealtime);

    menu->addSeparator();
    m_studioAction = menu->addAction(tr("组态工具"));
    m_studioAction->setObjectName(QStringLiteral("menu.studio"));
    connect(m_studioAction, &QAction::triggered, this, &TaskBar::onLaunchStudio);

    menu->addSeparator();
    m_exitAction = menu->addAction(tr("退出"));
    m_exitAction->setObjectName(QStringLiteral("menu.exit"));
    connect(m_exitAction, &QAction::triggered, this, &TaskBar::onExit);
    return menu;
}

void TaskBar::placeOnScreen()
{
    const QScreen *screen = QGuiApplication::primaryScreen();
    const QRect area = screen != nullptr ? screen->availableGeometry() : QRect(QPoint(0, 0), sizeHint());
    const int barHeight = sizeHint().height();
    setGeometry(area.left(), area.bottom() - barHeight + 1, area.width(), barHeight);
    m_sld->setGeometry(area.left(), area.top(), area.width(), area.height() - barHeight);
}

void TaskBar::placeForSnap(const QSize &pixels)
{
    // pixels 是屏幕的物理像素；逻辑尺寸要除以设备像素比，这样截出的图正好是 pixels。
    const qreal ratio = qApp->devicePixelRatio();
    const int width = qRound(pixels.width() / ratio);
    const int height = qRound(pixels.height() / ratio);
    const int barHeight = sizeHint().height();
    setGeometry(0, height - barHeight, width, barHeight);
    m_sld->setGeometry(0, 0, width, height - barHeight);
}

void TaskBar::showAll()
{
    show();
    m_sld->show();
    releaseTopmostOwner(m_sld);
    refreshAlarmChrome();
    onStatusTick();
    m_statusTimer->start();
}

bool TaskBar::saveSnap(const QString &file, QString *alarmFile, QString *error)
{
    const qreal ratio = devicePixelRatioF();
    const QPixmap sld = m_sld->grab();
    const QPixmap bar = grab();
    QPixmap screen(qRound(m_sld->width() * ratio), qRound((m_sld->height() + height()) * ratio));
    screen.setDevicePixelRatio(ratio);
    screen.fill(Qt::black);
    QPainter painter(&screen);
    painter.drawPixmap(QPoint(0, 0), sld);
    painter.drawPixmap(QPoint(0, m_sld->height()), bar);
    painter.end();
    if (!screen.save(file, "PNG")) {
        if (error != nullptr) {
            *error = tr("无法写入截图：%1").arg(file);
        }
        return false;
    }
    if (alarmFile != nullptr) {
        alarmFile->clear();
        if (m_alarms->isVisible()) {
            QString name = file;
            name.replace(QRegularExpression(QStringLiteral("\\.png$"), QRegularExpression::CaseInsensitiveOption),
                         QStringLiteral("-alarm.png"));
            if (!m_alarms->grab().save(name, "PNG")) {
                if (error != nullptr) {
                    *error = tr("无法写入截图：%1").arg(name);
                }
                return false;
            }
            *alarmFile = name;
        }
    }
    return true;
}

bool TaskBar::isLoggedIn() const
{
    return m_session.isLoggedIn();
}

bool TaskBar::alarmWindowVisible() const
{
    return m_alarms->isVisible();
}

bool TaskBar::hasUnrestoredAlarm() const
{
    return m_alarms->hasUnrestored();
}

bool TaskBar::studioActionEnabled() const
{
    return m_studioAction->isEnabled();
}

QString TaskBar::processText() const
{
    return m_processLabel->text();
}

void TaskBar::setStatusName(const QString &statusName)
{
    m_statusName = statusName;
}

void TaskBar::setDbConfig(const QString &dbConfig)
{
    m_dbConfig = dbConfig;
}

void TaskBar::refreshSessionUi()
{
    const bool loggedIn = m_session.isLoggedIn();
    m_userLabel->setText(loggedIn ? tr("当前用户 %1").arg(m_session.userName()) : tr("未登录"));
    m_sessionButton->setText(loggedIn ? tr("注销") : tr("登录"));
    m_studioAction->setEnabled(loggedIn);
    m_exitAction->setEnabled(true);
}

void TaskBar::refreshAlarmChrome()
{
    const bool open = hasUnrestoredAlarm();
    // 有未复归告警时自动弹出；没有时不强行关闭，由值班员自己关。
    if (open && isVisible() && !m_alarms->isVisible()) {
        showAlarmWindow();
    }
    if (open) {
        Palette::tone(m_alarmButton, Palette::alarmBg(), Palette::alarmFg(), true);
    } else {
        Palette::tone(m_alarmButton, QColor(), QColor(), false);
    }
}

void TaskBar::showAlarmWindow()
{
    if (!m_alarms->isVisible()) {
        // 首次弹出放在主接线图右下角、任务栏上方；之后保持值班员拖到的位置。
        const QRect host = m_sld->geometry();
        const int margin = fontMetrics().height();
        QPoint at(host.right() - m_alarms->width() - margin, host.bottom() - m_alarms->height() - margin);
        at.setX(qMax(at.x(), host.left()));
        at.setY(qMax(at.y(), host.top()));
        m_alarms->move(at);
    }
    showInFront(m_alarms);
}

void TaskBar::onShowAlarms()
{
    showAlarmWindow();
}

void TaskBar::showSld()
{
    showInFront(m_sld);
}

void TaskBar::onShowSld()
{
    showSld();
}

void TaskBar::onSessionClicked()
{
    if (m_session.isLoggedIn()) {
        logout();
        return;
    }
    if (m_login == nullptr) {
        m_login = new LoginDialog(this);
        prepareWindow(m_login);
        connect(m_login, SIGNAL(loginRequested()), this, SLOT(onLoginRequested()));
    }
    m_login->setUsers(m_directory->users());
    showInFront(m_login);
}

void TaskBar::onLoginRequested()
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

bool TaskBar::loginWith(const QString &personName, const QString &password, QString *error)
{
    ui::Role role = ui::Role::Anonymous;
    if (!m_directory->authenticate(personName, password, &role, error)) {
        return false;
    }
    m_session.begin(personName.trimmed(), role);
    refreshSessionUi();
    return true;
}

void TaskBar::useDatabaseUsers(arp::db::Database *db)
{
    if (db == nullptr || !db->isOpen()) {
        return;
    }
    // 换用户来源时先注销，免得沿用另一个来源核对过的身份。
    logout();
    m_directory.reset(new arp::operate::DbUserDirectory(db));
}

void TaskBar::logout()
{
    m_session.end();
    refreshSessionUi();
}

bool TaskBar::launchStudio()
{
    if (!m_session.isLoggedIn()) {
        if (!inCheck()) {
            ui::Notice::warning(this, tr("组态工具"), tr("请先登录再打开组态工具。"));
        }
        return false;
    }
    /* 自检只核对门槛，不真的拉起进程。 */
    if (inCheck()) {
        return true;
    }
    const QString program = studioProgramPath();
    if (!QFileInfo::exists(program)) {
        ui::Notice::warning(this, tr("组态工具"),
                            tr("找不到组态工具：%1").arg(QDir::toNativeSeparators(program)));
        return false;
    }
    QStringList arguments;
    if (!m_dbConfig.isEmpty()) {
        arguments << QStringLiteral("--db-config") << m_dbConfig;
    }
    if (!QProcess::startDetached(program, arguments)) {
        ui::Notice::warning(this, tr("组态工具"),
                            tr("无法启动组态工具：%1").arg(QDir::toNativeSeparators(program)));
        return false;
    }
    return true;
}

void TaskBar::onLaunchStudio()
{
    launchStudio();
}

void TaskBar::onExit()
{
    QApplication::closeAllWindows();
    QApplication::quit();
}

void TaskBar::onClockTick()
{
    m_clockLabel->setText(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd hh:mm:ss")));
}

/* 进程状态只显示守护进程报告的内容；取不到就显示原因，不显示假状态。 */
void TaskBar::onStatusTick()
{
    const LauncherStatusSource source(m_statusName);
    QList<ProcessEntry> entries;
    QString error;
    if (!source.fetch(&entries, &error)) {
        m_processLabel->setText(error);
        Palette::tone(m_processLabel, Palette::alarmBg(), Palette::alarmFg(), true);
        return;
    }
    int ready = 0;
    QStringList faults;
    for (int i = 0; i < entries.size(); ++i) {
        const ProcessEntry &entry = entries.at(i);
        if (entry.state == QLatin1String("ready")) {
            ++ready;
        }
        const QString fault = faultText(entry.state);
        if (!fault.isEmpty()) {
            faults << tr("%1 %2").arg(entry.name, fault);
        }
    }
    if (faults.isEmpty()) {
        m_processLabel->setText(tr("进程 %1/%2 正常").arg(ready).arg(entries.size()));
        Palette::tone(m_processLabel, QColor(), QColor(), false);
    } else {
        m_processLabel->setText(tr("进程 %1/%2 · %3").arg(ready).arg(entries.size()).arg(faults.join(tr("、"))));
        Palette::tone(m_processLabel, Palette::alarmBg(), Palette::alarmFg(), true);
    }
}

void TaskBar::onOpenRealtime()
{
    openRealtime();
}

bool TaskBar::openRealtime()
{
    if (m_realtime == nullptr) {
        m_realtime = new arp::RealtimeWindow(this);
        m_realtime->setObjectName(QStringLiteral("realtime.window"));
        m_realtime->setWindowFlags(Qt::Window);
        prepareWindow(m_realtime);
    }
    showInFront(m_realtime);
    return true;
}

void TaskBar::attachLive(const QString &instanceName, const arp::canvas::RuntimeCatalog &catalog)
{
    m_instance = instanceName;
    QString error;
    /* 附着失败时主接线图显示断链，刷新器每 2 s 重试。 */
    m_live.attach(instanceName, &error);
    attachSource(&m_live, catalog);
    m_refresher->setReattach([this]() {
        QString retryError;
        return m_live.attach(m_instance, &retryError);
    });
}

void TaskBar::attachSource(arp::realtime::LiveDataSource *source, const arp::canvas::RuntimeCatalog &catalog)
{
    m_refresher = new arp::canvas::SldRefresher(this);
    m_refresher->setSource(source);
    m_refresher->setBindings(arp::canvas::compileBindings(m_sld->document().sceneData(), catalog));
    connect(m_refresher, &arp::canvas::SldRefresher::stateChanged, m_sld, &SldView::applyDisplayState);
    connect(m_refresher, &arp::canvas::SldRefresher::flashPhaseChanged, m_sld, &SldView::setFlashPhase);
    connect(m_refresher, &arp::canvas::SldRefresher::connectionChanged, m_sld, &SldView::setConnected);
    connect(m_sld, SIGNAL(elementClicked(QString)), this, SLOT(onSwitchClicked(QString)));
    m_refresher->start();
}

void TaskBar::attachAlarmFeed(arp::db::Database *db, const arp::canvas::RuntimeCatalog &catalog, int periodMs)
{
    if (db == nullptr || !db->isOpen() || m_alarmFeed) {
        return;
    }
    m_alarmFeed.reset(new DbAlarmFeed(db, catalog.alarmSignalTypeByYx, &m_live));
    m_alarmTimer = new QTimer(this);
    m_alarmTimer->setInterval(periodMs);
    connect(m_alarmTimer, &QTimer::timeout, this, &TaskBar::onAlarmPoll);
    connect(m_alarms, SIGNAL(ackRequested(QList<qint64>)), this, SLOT(onAlarmAckRequested(QList<qint64>)));
    m_alarmTimer->start();
    onAlarmPoll();
}

void TaskBar::onAlarmPoll()
{
    if (!m_alarmFeed) {
        return;
    }
    const QList<AlarmEvent> events = m_alarmFeed->poll();
    for (int i = 0; i < events.size(); ++i) {
        m_alarms->model()->addEvent(events.at(i));
    }
    if (!events.isEmpty()) {
        refreshAlarmChrome();
    }
}

void TaskBar::onAlarmAckRequested(const QList<qint64> &eventIds)
{
    if (m_alarmFeed) {
        /* 只有 COS 写确认队列；其它表的确认只改告警模型（见 client/README.md）。 */
        const QString person = m_session.isLoggedIn() ? m_session.userName() : tr("值班员");
        for (int i = 0; i < eventIds.size(); ++i) {
            m_alarmFeed->acknowledgeCos(eventIds.at(i), person);
        }
    }
    refreshAlarmChrome();
}

bool TaskBar::isSwitchUnconfirmed(const QString &elementId) const
{
    return m_refresher != nullptr && m_refresher->stateOf(elementId).unconfirmed;
}

bool TaskBar::confirmSwitch(const QString &elementId)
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

void TaskBar::onSwitchClicked(const QString &elementId)
{
    if (m_refresher == nullptr || elementId.isEmpty() || !m_refresher->stateOf(elementId).unconfirmed) {
        return;
    }
    /* 自检时不弹框，直接确认（与其它弹框的处理一致）。 */
    if (!inCheck()) {
        QString label = elementId;
        const QList<arp::canvas::CanvasElement> &elements = m_sld->document().sceneData().elements();
        for (int i = 0; i < elements.size(); ++i) {
            if (elements.at(i).id == elementId && !elements.at(i).label.isEmpty()) {
                label = elements.at(i).label;
            }
        }
        const QMessageBox::StandardButton answer = QMessageBox::question(
            m_sld, tr("变位确认"), tr("确认 %1 变位？").arg(label), QMessageBox::Yes | QMessageBox::No,
            QMessageBox::No);
        if (answer != QMessageBox::Yes) {
            return;
        }
    }
    confirmSwitch(elementId);
}

} // namespace client
} // namespace arp
