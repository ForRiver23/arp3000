#include "task_bar.h"

#include "alarm_feed.h"
#include "alarm_model.h"
#include "alarm_window.h"
#include "memory_user_directory.h"
#include "palette.h"
#include "process_status_source.h"
#include "sld_view.h"
#include "task_button.h"

#include "arp/canvas/sld_binding.h"
#include "arp/canvas/sld_refresher.h"
#include "arp/db/database.h"
#include "arp/operate/db_user_directory.h"
#include "arp/ui/login_dialog.h"
#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"
#include "arp/ui/role.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/widgets.h"
#include "realtime_page.h"

#include <QAction>
#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLinearGradient>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QProcess>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScreen>
#include <QSize>
#include <QStringList>
#include <QTimer>
#include <QVBoxLayout>

namespace arp {
namespace client {

namespace {

const int kClockTickMs = 1000;
const int kStatusPollMs = 2000;
const char kDefaultStatusName[] = "arp_launcher_status";
const char kStudioProgram[] = "arp_studio";
const char kTaskBarContext[] = "arp::client::TaskBar";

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

/* 进程状态提示里每个进程一行，状态写中文。 */
QString stateTitle(const QString &state)
{
    const QString fault = faultText(state);
    if (!fault.isEmpty()) {
        return fault;
    }
    if (state == QLatin1String("ready")) {
        return TaskBar::tr("就绪");
    }
    if (state == QLatin1String("starting")) {
        return TaskBar::tr("启动中");
    }
    if (state == QLatin1String("pending")) {
        return TaskBar::tr("等待依赖");
    }
    return state;
}

QString weekdayName(int dayOfWeek)
{
    static const char *const kNames[] = {
        QT_TRANSLATE_NOOP("arp::client::TaskBar", "星期一"), QT_TRANSLATE_NOOP("arp::client::TaskBar", "星期二"),
        QT_TRANSLATE_NOOP("arp::client::TaskBar", "星期三"), QT_TRANSLATE_NOOP("arp::client::TaskBar", "星期四"),
        QT_TRANSLATE_NOOP("arp::client::TaskBar", "星期五"), QT_TRANSLATE_NOOP("arp::client::TaskBar", "星期六"),
        QT_TRANSLATE_NOOP("arp::client::TaskBar", "星期日")};
    if (dayOfWeek < 1 || dayOfWeek > 7) {
        return QString();
    }
    return QCoreApplication::translate(kTaskBarContext, kNames[dayOfWeek - 1]);
}

QString studioProgramPath()
{
    QString path = QDir(QCoreApplication::applicationDirPath()).filePath(QString::fromLatin1(kStudioProgram));
#if defined(Q_OS_WIN)
    path += QStringLiteral(".exe");
#endif
    return path;
}

void setInk(QWidget *widget, const QColor &color)
{
    QPalette palette = widget->palette();
    palette.setColor(QPalette::WindowText, color);
    widget->setPalette(palette);
}

int advance(const QFontMetrics &metrics, const QString &text)
{
#if QT_VERSION >= QT_VERSION_CHECK(5, 11, 0)
    return metrics.horizontalAdvance(text);
#else
    return metrics.width(text);
#endif
}

/* 任务栏上的分隔：一条描边色细竖线，上下各留五分之一。 */
class BarDivider : public QWidget {
public:
    explicit BarDivider(QWidget *parent)
        : QWidget(parent)
    {
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    }

    QSize sizeHint() const override
    {
        return QSize(ui::Metrics::gap() + 1, 1);
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        Q_UNUSED(event);
        QPainter painter(this);
        painter.setPen(ui::Palette::border());
        const int x = width() / 2;
        const int inset = height() / 5;
        painter.drawLine(x, inset, x, height() - inset - 1);
    }
};

} // namespace

/* 当前用户的头像：登录后是强调色圆底加用户名的第一个字，未登录时是空心圆里的人形。 */
class UserBadge : public QWidget {
public:
    explicit UserBadge(QWidget *parent)
        : QWidget(parent)
    {
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    }

    void setUser(const QString &name)
    {
        m_name = name;
        update();
    }

    QSize sizeHint() const override
    {
        const int side = fontMetrics().height() * 3 / 2 + 2;
        return QSize(side, side);
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        Q_UNUSED(event);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        const qreal side = qMin(width(), height()) - 2.0;
        const QRectF circle((width() - side) / 2.0, (height() - side) / 2.0, side, side);
        if (!m_name.isEmpty()) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(ui::Palette::accent());
            painter.drawEllipse(circle);
            QFont initial = font();
            initial.setBold(true);
            painter.setFont(initial);
            painter.setPen(QColor(255, 255, 255));
            painter.drawText(circle, Qt::AlignCenter, m_name.left(1));
            return;
        }
        painter.setPen(QPen(ui::Palette::muted(), 1.2));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(circle);
        QPainterPath clip;
        clip.addEllipse(circle.adjusted(1, 1, -1, -1));
        painter.setClipPath(clip);
        painter.setPen(Qt::NoPen);
        painter.setBrush(ui::Palette::muted());
        const QPointF center = circle.center();
        const qreal radius = side / 2.0;
        painter.drawEllipse(QPointF(center.x(), center.y() - radius * 0.22), radius * 0.27, radius * 0.27);
        painter.drawEllipse(QRectF(center.x() - radius * 0.55, center.y() + radius * 0.2, radius * 1.1, radius));
    }

private:
    QString m_name;
};

TaskBar::TaskBar(QWidget *parent)
    : QWidget(parent),
      m_sld(nullptr),
      m_alarms(nullptr),
      m_login(nullptr),
      m_realtime(nullptr),
      m_systemButton(nullptr),
      m_sldButton(nullptr),
      m_realtimeButton(nullptr),
      m_badge(nullptr),
      m_userLabel(nullptr),
      m_roleLabel(nullptr),
      m_sessionButton(nullptr),
      m_processLamp(nullptr),
      m_processLabel(nullptr),
      m_alarmButton(nullptr),
      m_clockLabel(nullptr),
      m_dateLabel(nullptr),
      m_compact(0),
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
    prepareWindow(this);

    // 主接线图窗口只显示图元和实时动画：无边框，没有菜单、按钮、状态栏。
    m_sld = new SldView(this);
    m_sld->setWindowFlags(Qt::Window | Qt::FramelessWindowHint);
    m_sld->setWindowTitle(tr("主接线图"));
    prepareWindow(m_sld);
    watchWindow(m_sld);

    // 告警窗是独立弹窗；尺寸按字体量出，不写死像素，多分辨率下一致。
    m_alarms = new AlarmWindow(this);
    m_alarms->setObjectName(QStringLiteral("alarm.window"));
    m_alarms->setWindowFlags(Qt::Window);
    m_alarms->setWindowTitle(tr("告警窗口"));
    const QFontMetrics alarmMetrics(m_alarms->font());
    m_alarms->resize(alarmMetrics.averageCharWidth() * 130, alarmMetrics.height() * 24);
    prepareWindow(m_alarms);
    connect(m_alarms->model(), &AlarmModel::countsChanged, this, &TaskBar::onAlarmCountsChanged);

    buildBar();
    refreshSessionUi();
    refreshAlarmChrome();
    refreshWindowButtons();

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

void TaskBar::watchWindow(QWidget *window)
{
    window->installEventFilter(this);
}

void TaskBar::buildBar()
{
    const int gap = ui::Metrics::gap();
    QHBoxLayout *layout = new QHBoxLayout(this);
    // 顶边留一像素给分隔线。宽度跟屏幕走，不让版面把窗口撑得比屏幕还宽；放不下时由 fitToWidth 收起。
    layout->setSizeConstraint(QLayout::SetNoConstraint);
    layout->setContentsMargins(gap * 2, gap + 1, gap * 2, gap);
    layout->setSpacing(gap * 2);

    m_systemButton = new TaskButton(TaskButton::Kind::Start, tr("系统"), this);
    m_systemButton->setObjectName(QStringLiteral("taskbar.system"));
    m_systemButton->setGlyph(TaskButton::Glyph::Menu);
    m_systemButton->setPopupMode(QToolButton::InstantPopup);
    m_systemButton->setMenu(buildSystemMenu());
    m_systemButton->setToolTip(tr("打开画面、启动组态工具、退出程序"));

    m_sldButton = new TaskButton(TaskButton::Kind::Window, tr("主接线图"), this);
    m_sldButton->setObjectName(QStringLiteral("taskbar.window.sld"));
    m_sldButton->setGlyph(TaskButton::Glyph::Diagram);
    connect(m_sldButton, &QToolButton::clicked, this, &TaskBar::onShowSld);
    m_realtimeButton = new TaskButton(TaskButton::Kind::Window, tr("实时数据"), this);
    m_realtimeButton->setObjectName(QStringLiteral("taskbar.window.realtime"));
    m_realtimeButton->setGlyph(TaskButton::Glyph::Table);
    connect(m_realtimeButton, &QToolButton::clicked, this, &TaskBar::onOpenRealtime);

    m_badge = new UserBadge(this);
    m_badge->setObjectName(QStringLiteral("taskbar.badge"));
    m_userLabel = new QLabel(this);
    m_userLabel->setObjectName(QStringLiteral("taskbar.user"));
    m_userLabel->setFont(ui::Metrics::font(ui::Metrics::bodyPointSize(), true));
    m_roleLabel = new QLabel(this);
    m_roleLabel->setObjectName(QStringLiteral("taskbar.role"));
    m_roleLabel->setFont(ui::Metrics::font(ui::Metrics::smallPointSize()));
    setInk(m_roleLabel, ui::Palette::muted());
    QVBoxLayout *who = new QVBoxLayout;
    who->setContentsMargins(0, 0, 0, 0);
    who->setSpacing(0);
    who->addStretch(1);
    who->addWidget(m_userLabel);
    who->addWidget(m_roleLabel);
    who->addStretch(1);
    m_sessionButton = new TaskButton(TaskButton::Kind::Plain, tr("登录"), this);
    m_sessionButton->setObjectName(QStringLiteral("taskbar.session"));
    connect(m_sessionButton, &QToolButton::clicked, this, &TaskBar::onSessionClicked);

    m_processLamp = new ui::StatusLamp(this);
    m_processLamp->setObjectName(QStringLiteral("taskbar.process.lamp"));
    m_processLamp->setTone(ui::StatusTone::CommBreak, true);
    m_processLabel = new QLabel(this);
    m_processLabel->setObjectName(QStringLiteral("taskbar.process"));
    QHBoxLayout *process = new QHBoxLayout;
    process->setContentsMargins(0, 0, 0, 0);
    process->setSpacing(gap + gap / 2);
    process->addWidget(m_processLamp);
    process->addWidget(m_processLabel);

    // 告警灯：灯色和底色只在有未确认告警时变红，单击随时重新打开告警窗。
    m_alarmButton = new TaskButton(TaskButton::Kind::Plain, tr("告警"), this);
    m_alarmButton->setObjectName(QStringLiteral("taskbar.alarm"));
    connect(m_alarmButton, &QToolButton::clicked, this, &TaskBar::onShowAlarms);

    layout->addWidget(m_systemButton);
    layout->addWidget(new BarDivider(this));
    layout->addWidget(m_sldButton);
    layout->addWidget(m_realtimeButton);
    layout->addStretch(1);
    layout->addWidget(m_badge);
    layout->addLayout(who);
    layout->addWidget(m_sessionButton);
    layout->addWidget(new BarDivider(this));
    layout->addLayout(process);
    layout->addWidget(new BarDivider(this));
    layout->addWidget(m_alarmButton);
    layout->addWidget(new BarDivider(this));
    layout->addWidget(buildClock());
}

/* 两行时钟：上面是时分秒（标题字号、加粗），下面是日期和星期（辅助字号、淡色），右对齐。 */
QWidget *TaskBar::buildClock()
{
    QWidget *clock = new QWidget(this);
    clock->setObjectName(QStringLiteral("taskbar.clockbox"));
    m_clockLabel = new QLabel(clock);
    m_clockLabel->setObjectName(QStringLiteral("taskbar.clock"));
    m_clockLabel->setFont(ui::Metrics::font(ui::Metrics::titlePointSize(), true));
    m_clockLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    // 留够「00:00:00」的宽度，秒数跳动时不左右抖。
    m_clockLabel->setMinimumWidth(advance(QFontMetrics(m_clockLabel->font()), QStringLiteral("00:00:00")));
    m_dateLabel = new QLabel(clock);
    m_dateLabel->setObjectName(QStringLiteral("taskbar.date"));
    m_dateLabel->setFont(ui::Metrics::font(ui::Metrics::smallPointSize()));
    m_dateLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    setInk(m_dateLabel, ui::Palette::muted());
    QVBoxLayout *lines = new QVBoxLayout(clock);
    lines->setContentsMargins(0, 0, 0, 0);
    lines->setSpacing(0);
    lines->addStretch(1);
    lines->addWidget(m_clockLabel);
    lines->addWidget(m_dateLabel);
    lines->addStretch(1);
    return clock;
}

QMenu *TaskBar::buildSystemMenu()
{
    QMenu *menu = new QMenu(this);
    menu->setObjectName(QStringLiteral("taskbar.menu"));

    menu->addSection(tr("画面"));
    QAction *sld = menu->addAction(tr("主接线图"));
    sld->setObjectName(QStringLiteral("menu.sld"));
    connect(sld, &QAction::triggered, this, &TaskBar::onShowSld);
    QAction *alarms = menu->addAction(tr("告警窗"));
    alarms->setObjectName(QStringLiteral("menu.alarm"));
    connect(alarms, &QAction::triggered, this, &TaskBar::onShowAlarms);
    QAction *realtime = menu->addAction(tr("实时数据"));
    realtime->setObjectName(QStringLiteral("menu.realtime"));
    connect(realtime, &QAction::triggered, this, &TaskBar::onOpenRealtime);

    menu->addSection(tr("工具"));
    m_studioAction = menu->addAction(tr("组态工具"));
    m_studioAction->setObjectName(QStringLiteral("menu.studio"));
    connect(m_studioAction, &QAction::triggered, this, &TaskBar::onLaunchStudio);

    menu->addSeparator();
    m_exitAction = menu->addAction(tr("退出"));
    m_exitAction->setObjectName(QStringLiteral("menu.exit"));
    connect(m_exitAction, &QAction::triggered, this, &TaskBar::onExit);
    return menu;
}

void TaskBar::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    // 底色自上而下由面板色过渡到窗口色，顶边一条描边线，把任务栏和黑底的主接线图分开。
    QPainter painter(this);
    QLinearGradient shade(0, 0, 0, height());
    shade.setColorAt(0.0, ui::Palette::panel());
    shade.setColorAt(1.0, ui::Palette::window());
    painter.fillRect(rect(), shade);
    painter.setPen(ui::Palette::border());
    painter.drawLine(0, 0, width() - 1, 0);
}

void TaskBar::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    fitToWidth();
}

void TaskBar::fitToWidth()
{
    const int kDeepest = 5;
    int level = 0;
    applyCompact(level);
    layout()->invalidate();
    while (level < kDeepest && layout()->minimumSize().width() > width()) {
        ++level;
        applyCompact(level);
        layout()->invalidate();
    }
}

void TaskBar::applyCompact(int level)
{
    m_compact = level;
    const bool windowText = level < 1;
    TaskButton *windows[] = {m_sldButton, m_realtimeButton};
    for (int i = 0; i < 2; ++i) {
        windows[i]->setTextShown(windowText);
        windows[i]->setToolTip(windowText ? QString() : windows[i]->text());
    }
    m_processLabel->setVisible(level < 2);
    m_userLabel->setVisible(level < 3);
    m_roleLabel->setVisible(level < 3);
    m_dateLabel->setVisible(level < 4);
    m_systemButton->setTextShown(level < 5);
}

bool TaskBar::eventFilter(QObject *watched, QEvent *event)
{
    if ((event->type() == QEvent::Show || event->type() == QEvent::Hide)
        && (watched == m_sld || watched == m_realtime)) {
        refreshWindowButtons();
    }
    return QWidget::eventFilter(watched, event);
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

bool TaskBar::saveWindowSnaps(const QString &file, QStringList *written, QString *error)
{
    const QRegularExpression suffix(QStringLiteral("\\.png$"), QRegularExpression::CaseInsensitiveOption);
    QString base = file;
    base.replace(suffix, QString());
    ui::LoginDialog *login = openLoginDialog();
    for (int i = 0; i < 4; ++i) {
        QApplication::processEvents();
    }
    const QString loginFile = base + QStringLiteral("-login.png");
    const bool loginSaved = login->grab().save(loginFile, "PNG");
    login->hide();
    if (!loginSaved) {
        if (error != nullptr) {
            *error = tr("无法写入截图：%1").arg(loginFile);
        }
        return false;
    }
    openRealtime();
    // 实时页在显示后的下一轮事件里量列宽，多转几轮再截。
    for (int i = 0; i < 12; ++i) {
        QApplication::processEvents();
    }
    const QString realtimeFile = base + QStringLiteral("-realtime.png");
    if (!m_realtime->grab().save(realtimeFile, "PNG")) {
        if (error != nullptr) {
            *error = tr("无法写入截图：%1").arg(realtimeFile);
        }
        return false;
    }
    if (written != nullptr) {
        *written << loginFile << realtimeFile;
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
    m_userLabel->setText(loggedIn ? m_session.userName() : tr("未登录"));
    m_roleLabel->setText(loggedIn ? tr("角色：%1").arg(ui::roleTitle(m_session.role()))
                                  : tr("登录后可用组态工具"));
    m_badge->setUser(loggedIn ? m_session.userName() : QString());
    m_badge->setToolTip(loggedIn ? tr("当前用户 %1").arg(m_session.userName()) : tr("未登录"));
    m_sessionButton->setText(loggedIn ? tr("注销") : tr("登录"));
    // 登录前「登录」是主操作，填强调色；登录后「注销」退回普通按钮。
    QPalette sessionPalette = QApplication::palette();
    if (!loggedIn) {
        sessionPalette.setColor(QPalette::Button, ui::Palette::accent());
        sessionPalette.setColor(QPalette::ButtonText, QColor(255, 255, 255));
    }
    m_sessionButton->setPalette(sessionPalette);
    m_sessionButton->setFilled(!loggedIn);
    m_sessionButton->updateGeometry();
    // 菜单项置灰时直接写明原因，值班员不用猜。
    m_studioAction->setEnabled(loggedIn);
    m_studioAction->setText(loggedIn ? tr("组态工具") : tr("组态工具（登录后可用）"));
    m_exitAction->setEnabled(loggedIn);
    m_exitAction->setText(loggedIn ? tr("退出") : tr("退出（登录后可用）"));
}

void TaskBar::refreshAlarmChrome()
{
    const bool open = hasUnrestoredAlarm();
    // 有未复归告警时自动弹出；没有时不强行关闭，由值班员自己关。
    if (open && isVisible() && !m_alarms->isVisible()) {
        showAlarmWindow();
    }
    const int count = m_alarms->unrestoredCount();
    m_alarmButton->setText(count > 0 ? tr("告警 %1").arg(count) : tr("告警"));
    QPalette palette = QApplication::palette();
    if (open) {
        palette.setColor(QPalette::Button, Palette::alarmBg());
        palette.setColor(QPalette::ButtonText, Palette::alarmFg());
    }
    m_alarmButton->setPalette(palette);
    m_alarmButton->setFilled(open);
    // 告警灯只在有未确认告警时变红并按 1 Hz 闪烁；没有时是常亮的正常绿。
    m_alarmButton->setLamp(ui::StatusColors::lamp(open ? ui::StatusTone::Alarm : ui::StatusTone::Normal, true), open);
    m_alarmButton->setToolTip(open ? tr("%1 条告警未确认，单击打开告警窗").arg(count)
                                   : tr("没有未确认的告警，单击打开告警窗"));
    m_alarmButton->updateGeometry();
}

void TaskBar::refreshWindowButtons()
{
    if (m_sldButton != nullptr) {
        m_sldButton->setActive(m_sld->isVisible());
    }
    if (m_realtimeButton != nullptr) {
        m_realtimeButton->setActive(m_realtime != nullptr && m_realtime->isVisible());
    }
}

void TaskBar::onAlarmCountsChanged()
{
    refreshAlarmChrome();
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
    m_alarms->show();
    m_alarms->raise();
}

void TaskBar::onShowAlarms()
{
    showAlarmWindow();
}

void TaskBar::showSld()
{
    m_sld->show();
    m_sld->raise();
    m_sld->activateWindow();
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
    openLoginDialog();
}

ui::LoginDialog *TaskBar::openLoginDialog()
{
    if (m_login == nullptr) {
        m_login = new ui::LoginDialog(this);
        prepareWindow(m_login);
        m_login->setHeading(tr("arp3000 运行监视"), tr("登录后可启动组态工具、退出程序；确认变位时记下登录人。"));
        connect(m_login, &ui::LoginDialog::loginRequested, this, &TaskBar::onLoginRequested);
    }
    QList<ui::LoginChoice> choices;
    const QList<ui::UserRecord> users = m_directory->users();
    for (int i = 0; i < users.size(); ++i) {
        const ui::UserRecord &user = users.at(i);
        const ui::LoginChoice choice = {QVariant(user.name), user.name, tr("角色：%1").arg(ui::roleTitle(user.role)),
                                        user.passwordRequired};
        choices.append(choice);
    }
    m_login->setChoices(choices);
    // 父窗口是贴底的任务栏；对话框放到主接线图中央，不压在任务栏上。
    m_login->adjustSize();
    const QRect host = m_sld->geometry();
    m_login->move(host.center() - QPoint(m_login->width() / 2, m_login->height() / 2));
    m_login->show();
    m_login->raise();
    m_login->activateWindow();
    return m_login;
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
        m_login->showError(error.isEmpty() ? tr("登录失败") : error);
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
    if (m_session.isLoggedIn()) {
        close();
    }
}

void TaskBar::onClockTick()
{
    const QDateTime now = QDateTime::currentDateTime();
    m_clockLabel->setText(now.toString(QStringLiteral("hh:mm:ss")));
    m_dateLabel->setText(now.toString(QStringLiteral("yyyy-MM-dd")) + QLatin1Char(' ')
                         + weekdayName(now.date().dayOfWeek()));
    m_clockLabel->setToolTip(m_dateLabel->text());
}

/* 进程状态只显示守护进程报告的内容；取不到就显示原因，不显示假状态。 */
void TaskBar::onStatusTick()
{
    const LauncherStatusSource source(m_statusName);
    QList<ProcessEntry> entries;
    QString error;
    if (!source.fetch(&entries, &error)) {
        // 取不到状态不是告警，是「没有数据」：灯和字用通讯中断的灰色。
        m_processLabel->setText(error);
        m_processLabel->setToolTip(tr("取不到进程守护的状态：%1").arg(error));
        setInk(m_processLabel, ui::Palette::muted());
        m_processLamp->setTone(ui::StatusTone::CommBreak, true);
        m_processLamp->setToolTip(m_processLabel->toolTip());
        return;
    }
    int ready = 0;
    QStringList faults;
    QStringList lines;
    for (int i = 0; i < entries.size(); ++i) {
        const ProcessEntry &entry = entries.at(i);
        if (entry.state == QLatin1String("ready")) {
            ++ready;
        }
        const QString fault = faultText(entry.state);
        if (!fault.isEmpty()) {
            faults << tr("%1 %2").arg(entry.name, fault);
        }
        QString line = tr("%1：%2").arg(entry.name, stateTitle(entry.state));
        if (entry.restarts > 0) {
            line += tr("，已重启 %1 次").arg(entry.restarts);
        }
        lines << line;
    }
    m_processLabel->setToolTip(lines.join(QLatin1Char('\n')));
    if (!faults.isEmpty()) {
        m_processLabel->setText(tr("进程 %1/%2 · %3").arg(ready).arg(entries.size()).arg(faults.join(tr("、"))));
        setInk(m_processLabel, Palette::alarmFg());
        m_processLamp->setTone(ui::StatusTone::Alarm, true);
    } else if (ready < entries.size()) {
        m_processLabel->setText(tr("进程 %1/%2 启动中").arg(ready).arg(entries.size()));
        setInk(m_processLabel, ui::Palette::text());
        m_processLamp->setTone(ui::StatusTone::LowAlarm, true);
    } else {
        m_processLabel->setText(tr("进程 %1/%2 正常").arg(ready).arg(entries.size()));
        setInk(m_processLabel, ui::Palette::text());
        m_processLamp->setTone(ui::StatusTone::Normal, true);
    }
    // 窄屏时进程状态只留灯，文字和逐个进程的状态都在灯的提示里。
    m_processLamp->setToolTip(m_processLabel->text() + QLatin1Char('\n') + lines.join(QLatin1Char('\n')));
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
        watchWindow(m_realtime);
        // 首次打开占主接线图区域的四分之三，居中；之后保持值班员调整过的位置和大小。
        const QRect host = m_sld->geometry();
        const QSize size(qMax(host.width() * 3 / 4, m_realtime->minimumSizeHint().width()),
                         qMax(host.height() * 3 / 4, m_realtime->minimumSizeHint().height()));
        m_realtime->resize(size);
        m_realtime->move(host.center() - QPoint(size.width() / 2, size.height() / 2));
    }
    m_realtime->show();
    m_realtime->raise();
    m_realtime->activateWindow();
    refreshWindowButtons();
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
