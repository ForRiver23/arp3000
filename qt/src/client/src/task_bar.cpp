#include "task_bar.h"

#include "alarm_feed.h"
#include "alarm_model.h"
#include "alarm_settings_dialog.h"
#include "alarm_sound.h"
#include "alarm_window.h"
#include "control_channel.h"
#include "control_dialog.h"
#include "history_link.h"
#include "memory_user_directory.h"
#include "place_sign_dialog.h"
#include "port_names.h"
#include "process_guard.h"
#include "remove_sign_dialog.h"
#include "sign_names.h"
#include "sld_signs.h"
#include "sld_view.h"
#include "ticket_window.h"
#include "wf_service.h"

#include "arp/canvas/document.h"
#include "arp/canvas/chart_history_loader.h"
#include "arp/canvas/control_action.h"
#include "arp/canvas/picture_store.h"
#include "arp/canvas/runtime_catalog_loader.h"
#include "arp/canvas/sld_binding.h"
#include "arp/canvas/sld_refresher.h"
#include "arp/db/database.h"
#include "arp/hisstore/history_backend.h"
#include "arp/hisstore/history_store_config.h"
#include "arp/hisstore/registration_list.h"
#include "arp/operate/config_watch.h"
#include "arp/operate/db_user_directory.h"
#include "arp/history/event_page.h"
#include "arp/history/history_window.h"
#include "arp/history/sample_page.h"
#include "arp/trend/trend_window.h"
#include "arp/proto_debug/monitor_channel.h"
#include "arp/proto_page/port_directory.h"
#include "arp/proto_page/proto_monitor_page.h"
#include "arp/ui/about.h"
#include "arp/ui/icons.h"
#include "arp/ui/login_dialog.h"
#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"
#include "arp/ui/session_channel.h"
#include "arp/ui/session_publisher.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/tool_bar.h"
#include "arp/ui/widgets.h"
#include "arp/realtime/page.h"
#include "arp/report/auto_printer.h"
#include "arp/report/page.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/soundplay/sound_channel.h"
#include "arp/wf/rtdb_state_view.h"
#include "arp/wf/wf_config.h"
#include "arp/wf/wf_convention.h"

#include <QAction>
#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QThread>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFontDatabase>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QProcess>
#include <QRegularExpression>
#include <QScreen>
#include <QSettings>
#include <QSize>
#include <QStringList>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidgetAction>

#include <memory>

#if defined(Q_OS_WIN)
#include <qt_windows.h>
#endif

namespace arp {
namespace client {

namespace {

const int kClockTickMs = 1000;
/* 告警灯闪烁的半周期，与主接线图的闪烁相位一致。 */
const int kAlarmFlashMs = 500;
const int kDefaultLoginMinutes = 24 * 60;

QToolButton *barButton(const QString &text, const QString &name, QWidget *parent)
{
    QToolButton *button = new QToolButton(parent);
    button->setText(text);
    button->setObjectName(name);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    button->setAutoRaise(true);
    return button;
}

QFrame *barSeparator(QWidget *parent)
{
    QFrame *line = new QFrame(parent);
    line->setFrameShape(QFrame::VLine);
    line->setFrameShadow(QFrame::Plain);
    QPalette palette = line->palette();
    palette.setColor(QPalette::WindowText, palette.color(QPalette::Mid));
    line->setPalette(palette);
    return line;
}

QString withExeSuffix(const QString &path)
{
#if defined(Q_OS_WIN)
    return path + QStringLiteral(".exe");
#else
    return path;
#endif
}

/* 独立工具窗统一标志：显式保留标题栏、系统菜单与最小化/最大化/关闭按钮（防止有父窗口时最小化按钮缺失）。 */
Qt::WindowFlags standardToolWindowFlags()
{
    return Qt::Window | Qt::WindowTitleHint | Qt::WindowSystemMenuHint |
           Qt::WindowMinimizeButtonHint | Qt::WindowMaximizeButtonHint |
           Qt::WindowCloseButtonHint;
}

/* 任务栏置顶后，作为它子窗口的主接线图、告警窗与工具窗在 Windows 上会被设为由任务栏拥有：
 * 一方面会变成置顶盖住其它窗口，另一方面最小化时不会进入 Windows 任务栏而掉到屏幕角落丢失。
 * 显示前（WS_VISIBLE 从 0→1 之前）解除所有关系并补齐 WS_EX_APPWINDOW 与最小化/最大化按钮样式。 */
void releaseTopmostOwner(QWidget *window)
{
#if defined(Q_OS_WIN)
    if (window == nullptr) {
        return;
    }
    HWND hwnd = reinterpret_cast<HWND>(window->winId());
    SetWindowLongPtr(hwnd, GWLP_HWNDPARENT, 0);
    const bool frameless = (window->windowFlags() & Qt::FramelessWindowHint) != 0;
    if (!frameless) {
        const LONG_PTR style = GetWindowLongPtr(hwnd, GWL_STYLE);
        SetWindowLongPtr(hwnd, GWL_STYLE, style | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX);
        const LONG_PTR exStyle = GetWindowLongPtr(hwnd, GWL_EXSTYLE);
        SetWindowLongPtr(hwnd, GWL_EXSTYLE, (exStyle | WS_EX_APPWINDOW) & ~WS_EX_TOOLWINDOW);
    }
    SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
#else
    Q_UNUSED(window);
#endif
}

void showInFront(QWidget *window)
{
    if (window == nullptr) {
        return;
    }
    // 先于 show() 解除拥有关系并加 WS_EX_APPWINDOW，确保 Windows 外壳立即登记任务栏项，最小化可正常还原。
    releaseTopmostOwner(window);
    if (window->isMinimized()) {
        // 最小化后直接 show() 不会恢复窗口；清除最小化标志并恢复正常尺寸。
        window->setWindowState((window->windowState() & ~Qt::WindowMinimized) | Qt::WindowActive);
        window->showNormal();
    } else {
        window->show();
    }
    releaseTopmostOwner(window);
#if defined(Q_OS_WIN)
    if (!window->testAttribute(Qt::WA_DontShowOnScreen)) {
        HWND hwnd = reinterpret_cast<HWND>(window->winId());
        if (IsIconic(hwnd)) {
            ShowWindow(hwnd, SW_RESTORE);
        }
        SetWindowPos(hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        SetForegroundWindow(hwnd);
    }
#endif
    window->raise();
    window->activateWindow();
}

/* 维护工具（组态工具 arp_studio、系统维护 arp_maint）的可执行文件：安装后与任务栏同在 bin/；
 * 构建目录里在兄弟模块目录（../studio、../maint）。 */
QString toolProgramPath(const QString &program, const QString &buildDir) {
    const QDir dir(QCoreApplication::applicationDirPath());
    const QString installed = dir.filePath(withExeSuffix(program));
    if (QFileInfo::exists(installed)) {
        return installed;
    }
    const QString built =
        QFileInfo(dir.filePath(withExeSuffix(QStringLiteral("../%1/%2").arg(buildDir, program))))
            .absoluteFilePath();
    if (QFileInfo::exists(built)) {
        return built;
    }
    return installed;
}

} // namespace

/* 运行画面的状态：配置库、画面清单、当前画面、「返回」的历史、运行目录（挂牌随画面换）。 */
struct PictureNavigator {
    arp::db::Database *db = nullptr;
    QList<arp::canvas::PictureEntry> entries;
    qint64 current = 0;
    quint64 switchSeq = 0;
    QList<qint64> back;
    arp::canvas::RuntimeCatalog catalog;
    arp::hisstore::RegistrationList historyRegistrations;
    bool historyRegistrationsLoaded = false;
    QString settingsPath;
    bool settingsPathSet = false;
};

namespace {

// 「返回」最多记这么多幅，再早的丢掉。
const int kPictureBackLimit = 20;
// 多久看一次实时库段头的配置版本（只读共享内存，不碰库）。
const int kConfigPollMs = 2000;
// 运行画面历史曲线和统计图从 HTDAYSTORE_DATA 定时刷新的间隔。
const int kChartHistoryRefreshMs = 60 * 1000;

// 人机装配置用到的表：运行目录（点表、计算量、单位、挂牌、图元策略、厂站间隔设备、装置与通信端口）、
// 系统参数、用户与用户组、历史登记和画面；接入五防后另加五防规则/术语/闭锁/票模板（含旧五防兼容表）。
// 在线改了这些表才重装（arp/operate/config_watch.h）。
QStringList configTables(bool withWf)
{
    QStringList tables;
    tables << QStringLiteral("RTANALOG") << QStringLiteral("RTDIGITAL")
           << QStringLiteral("RTPOWER") << QStringLiteral("RTCONTROL")
           << QStringLiteral("RTCALCULATION") << QStringLiteral("ARPSET")
           << QStringLiteral("STDVALUNIT") << QStringLiteral("CFGDIAODU")
           << QStringLiteral("CFGDIAODUSIG") << QStringLiteral("CFGHOST")
           << QStringLiteral("SIGNDATA") << QStringLiteral("CFGSIGNMODEL")
           << QStringLiteral("HISSIGNDATA") << QStringLiteral("SYMBOLGRPPOLICYINFO")
           << QStringLiteral("CFGSITE") << QStringLiteral("CFGBAY")
           << QStringLiteral("CFGEQUIP") << QStringLiteral("RTUNITINFO")
           << QStringLiteral("RTNODEINFO") << QStringLiteral("CFGSECTION")
           << QStringLiteral("CFGCOMMPORT") << QStringLiteral("CFGUNITMODEL")
           << QStringLiteral("PROTOCOLS") << QStringLiteral("HTDAYSTORE")
           << QStringLiteral("PICFILEINFO") << QStringLiteral("SCENEFILEINFO")
           << QStringLiteral("SYSINFOTABLE") << QStringLiteral("CFGSYSUSER")
           << QStringLiteral("CFGSYSUSERGROUP");
    if (withWf) {
        tables << QStringLiteral("CFGWFSYSPARAM") << QStringLiteral("CFGWFRULE")
               << QStringLiteral("CFGWFRULEWARNINGTYPE") << QStringLiteral("CFGWFDEFAULTOPERTERM")
               << QStringLiteral("CFGWFEQUIPOPERTERM") << QStringLiteral("CFGWFLINKDEFINE")
               << QStringLiteral("CFGWFTICKETTEMPLATEPARA")
               << QStringLiteral("CFGWFKEYCOMMPARAM") << QStringLiteral("CFGWFEQUIPLOCK")
               << QStringLiteral("STDWFLOCKTYPE") << QStringLiteral("WFHOSTCFG")
               << QStringLiteral("WFSIGMAP") << QStringLiteral("WFDEFAULTOPERTERM")
               << QStringLiteral("WFEQUIPOPERTERM") << QStringLiteral("WFEQUIPLOCK")
               << QStringLiteral("WFTICKETTEMPLATEPARA") << QStringLiteral("WFTICKET")
               << QStringLiteral("WFTICKETITEM") << QStringLiteral("WFTYPICALTICKET")
               << QStringLiteral("WFPRESAVEDTICKET") << QStringLiteral("WFTEMPSAVEDTICKET");
    }
    return tables;
}

void refreshSafeDaysLabel(arp::db::Database *db, QLabel *safeLabel)
{
    if (db == nullptr || !db->isOpen() || safeLabel == nullptr) {
        return;
    }
    QList<DbRow> rows;
    QString error;
    if (db->queryRows(QStringLiteral("SELECT \"NORMALDAYS\" FROM \"SYSINFOTABLE\""),
                      QList<DbParam>(), &rows, &error)
        && !rows.isEmpty() && !rows.first().isEmpty() && !rows.first().first().isNull()) {
        safeLabel->setText(TaskBar::tr("安全 %1 天").arg(rows.first().first().text()));
        safeLabel->show();
    }
}

void refreshProtocolPortDirectory(QWidget *protocolWindow, arp::db::Database *db)
{
    arp::proto_page::ProtoMonitorPage *page =
        qobject_cast<arp::proto_page::ProtoMonitorPage *>(protocolWindow);
    if (page == nullptr || db == nullptr || !db->isOpen()) {
        return;
    }
    std::unique_ptr<arp::proto_page::PortTable> ports(new arp::proto_page::PortTable);
    QString error;
    if (loadPortNames(db, ports.get(), &error)) {
        page->setPortDirectory(std::unique_ptr<arp::proto_page::PortDirectory>(ports.release()));
    }
}

/* 遥控关联的位置遥信：RTDIGITAL.LINKCTRLID 指向这个遥控的那个遥信（运行目录装入）；没有时为 0。 */
qint64 linkedDigitalOf(const arp::canvas::RuntimeCatalog &catalog, qint64 ctrlId)
{
    if (catalog.linkedDigitalByCtrl.contains(ctrlId)) {
        return catalog.linkedDigitalByCtrl.value(ctrlId);
    }
    for (QHash<qint64, qint64>::const_iterator it = catalog.linkedControlByYx.constBegin();
         it != catalog.linkedControlByYx.constEnd(); ++it) {
        if (it.value() == ctrlId) {
            return it.key();
        }
    }
    return 0;
}

/* 画面内容用没用到这个点：遥控看图元的直接关联，再看它关联的位置遥信；遥信、遥测按运行时的绑定
 * （图元关联、决策信号、挂牌、隐藏关联、表格行，同 SldRefresher::elementsOfPoint）。 */
bool sceneUsesPoint(const arp::canvas::SceneData &scene,
                    const arp::canvas::RuntimeCatalog &catalog, int pointKind, qint64 pointId)
{
    bool digital = pointKind == static_cast<int>(arp::history::PointKind::Digital);
    const bool analog = pointKind == static_cast<int>(arp::history::PointKind::Analog);
    const bool control = pointKind == static_cast<int>(arp::history::PointKind::Control);
    qint64 id = pointId;
    if (control) {
        const QList<arp::canvas::PointBinding> &bindings = scene.bindings();
        for (int i = 0; i < bindings.size(); ++i) {
            if (bindings.at(i).tableKind == arp::canvas::PointTableKind::RtControl &&
                bindings.at(i).signalId == pointId) {
                return true;
            }
        }
        id = linkedDigitalOf(catalog, pointId);
        digital = true;
    } else if (!digital && !analog) {
        return false;
    }
    if (id <= 0) {
        return false;
    }
    arp::canvas::SldRefresher probe;
    probe.setBindings(arp::canvas::compileBindings(scene, catalog));
    return !probe.elementsOfPoint(digital, id).isEmpty();
}

arp::db::DatabaseConfig databaseConfigOf(const arp::db::Database &db)
{
    arp::db::DatabaseConfig config;
    config.driver = db.driver();
    config.library = db.libraryPath();
    config.host = db.host();
    config.port = db.port();
    config.database = db.databaseName();
    config.user = db.user();
    config.passwordEnv = db.passwordEnv();
    return config;
}

bool needsPictureReload(const QStringList &changed)
{
    return changed.isEmpty() || changed.contains(QStringLiteral("PICFILEINFO"))
           || changed.contains(QStringLiteral("SCENEFILEINFO"))
           || changed.contains(QStringLiteral("SIGNDATA"))
           || changed.contains(QStringLiteral("SYMBOLGRPPOLICYINFO"));
}

// 后台线程预装画面清单与运行目录，避免大库全量重装卡顿 GUI 主线程。
class ConfigReloadThread : public QThread {
public:
    ConfigReloadThread(const arp::db::DatabaseConfig &config, const QString &pictureName,
                       bool pictures, quint64 stampGen, qint64 stampVersion, quint64 pictureSeq)
        : m_config(config)
        , m_pictureName(pictureName)
        , m_pictures(pictures)
        , m_stampGen(stampGen)
        , m_stampVersion(stampVersion)
        , m_pictureSeq(pictureSeq)
        , m_ok(false)
    {
    }

    bool ok() const { return m_ok; }
    bool pictures() const { return m_pictures; }
    quint64 stampGen() const { return m_stampGen; }
    qint64 stampVersion() const { return m_stampVersion; }
    quint64 pictureSeq() const { return m_pictureSeq; }
    const QString &error() const { return m_error; }
    const QList<arp::canvas::PictureEntry> &entries() const { return m_entries; }
    const arp::canvas::RuntimeCatalog &catalog() const { return m_catalog; }

protected:
    void run() override
    {
        arp::db::Database workerDb;
        if (!workerDb.loadFromConfig(m_config, QString(), &m_error) || !workerDb.open(&m_error)) {
            m_ok = false;
            return;
        }
        qint64 dbVer = 0;
        QString verErr;
        if (arp::operate::readConfigVersion(&workerDb, &dbVer, &verErr)) {
            m_stampVersion = dbVer;
        }
        m_ok = arp::canvas::listPictures(workerDb, &m_entries, &m_error)
               && arp::canvas::loadRuntimeCatalog(workerDb, m_pictureName, &m_catalog, &m_error);
        workerDb.close();
    }

private:
    arp::db::DatabaseConfig m_config;
    QString m_pictureName;
    bool m_pictures;
    quint64 m_stampGen;
    qint64 m_stampVersion;
    quint64 m_pictureSeq;
    bool m_ok;
    QString m_error;
    QList<arp::canvas::PictureEntry> m_entries;
    arp::canvas::RuntimeCatalog m_catalog;
};

} // namespace

struct TaskBar::AsyncConfigReload {
    std::unique_ptr<ConfigReloadThread> worker;
};

TaskBar::TaskBar(QWidget *parent)
    : QWidget(parent),
      m_sld(nullptr),
      m_alarms(nullptr),
      m_login(nullptr),
      m_realtime(nullptr),
      m_pointCheckWindow(nullptr),
      m_reportWindow(nullptr),
      m_protocolWindow(nullptr),
      m_historyWindow(nullptr),
      m_trendWindow(nullptr),
      m_pictureNav(new PictureNavigator),
      m_pictureMenu(nullptr),
      m_startButton(nullptr),
      m_startMenu(nullptr),
      m_menuBanner(nullptr),
      m_messageLabel(nullptr),
      m_userLabel(nullptr),
      m_safeLabel(nullptr),
      m_alarmButton(nullptr),
      m_muteButton(nullptr),
      m_clockLabel(nullptr),
      m_studioAction(nullptr),
      m_maintAction(nullptr),
      m_loginAction(nullptr),
      m_exitAction(nullptr),
      m_alarmTimer(nullptr),
      m_loginTimer(new QTimer(this)),
      m_flashTimer(new QTimer(this)),
      m_flashPhase(true),
      m_publisher(new arp::ui::SessionPublisher(this)),
      m_guard(new ProcessGuard(this)),
      m_loginMinutes(kDefaultLoginMinutes),
      m_soundSettings(new AlarmSoundSettings),
      m_soundChannel(nullptr),
      m_sound(nullptr),
      m_refresher(nullptr),
      m_source(nullptr),
      m_db(nullptr),
      m_directory(new MemoryUserDirectory),
      m_pendingTool(Tool::None),
      m_reportDb(nullptr),
      m_reportSettings(nullptr),
      m_reportPrinter(nullptr),
      m_wf(new WfService(this)),
      m_ticketWindow(nullptr),
      m_configTimer(nullptr),
      m_chartHistoryTimer(nullptr),
      m_configReloads(0),
      m_realtimeStale(false),
      m_pointCheckStale(false),
      m_asyncConfigReload(new AsyncConfigReload)
{
    setObjectName(QStringLiteral("taskbar"));
    m_manualPort.reset(new RtdbManualPort(&m_session, &m_live));
    m_debugControlPort.reset(new RtdbDebugControlPort(&m_session, &m_live, m_wf));
    m_wf->setPeople(&m_session, m_directory.get());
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

    // 告警窗是独立弹窗；显式保留最小化/最大化/关闭按钮，尺寸按字体量出，不写死像素。
    m_alarms = new AlarmWindow(this);
    m_alarms->setObjectName(QStringLiteral("alarm.window"));
    m_alarms->setWindowFlags(standardToolWindowFlags());
    m_alarms->setWindowTitle(tr("告警窗口"));
    // 宽度至少放得下整条工具栏和各列（都按字体量出），高度约 24 行字。
    const QFontMetrics alarmMetrics(m_alarms->font());
    const QSize alarmHint = m_alarms->sizeHint();
    m_alarms->resize(qMax(alarmHint.width(), alarmMetrics.averageCharWidth() * 130),
                     qMax(alarmHint.height(), alarmMetrics.height() * 24));
    prepareWindow(m_alarms);

    m_loginTimer->setSingleShot(true);
    connect(m_loginTimer, &QTimer::timeout, this, [this]() { endSession(true); });

    /* 告警声音与弹出（docs/ui/alarm-window.md 第 6 节）：设置存本机 ini，声音由 arp_soundplay 放。
     * 自检和截图不读写设置文件，也不去连本机可能正在运行的声音进程。 */
    const bool offline =
        inCheck() || QApplication::instance()->property("arp.client.snap").toBool();
    if (offline) {
        m_defaultSink.reset(new NullSoundSink);
    } else {
        m_soundSettingsPath = AlarmSoundSettings::defaultPath();
        m_soundSettings->load(m_soundSettingsPath);
        m_soundChannel = new arp::soundplay::SoundChannel(this);
        m_defaultSink.reset(new ChannelSoundSink(m_soundChannel));
    }
    m_sound = new AlarmSoundController(m_alarms->model(), m_soundSettings.get(),
                                       m_defaultSink.get(), this);
    connect(m_sound, &AlarmSoundController::popupRequested, this, [this]() {
        if (isVisible()) {
            showAlarmWindow();
        }
    });
    connect(m_alarms->model(), &AlarmModel::countsChanged, this, &TaskBar::refreshAlarmChrome);
    connect(m_alarms, &AlarmWindow::settingsRequested, this, &TaskBar::onAlarmSettings);
    connect(m_alarms, &AlarmWindow::historyRequested, this, &TaskBar::openHistoryFor);
    m_flashTimer->setInterval(kAlarmFlashMs);
    connect(m_flashTimer, &QTimer::timeout, this, &TaskBar::onAlarmFlash);
    // 悬停信息卡上的未确认告警与告警窗同源（按图元关联的遥信找）。
    m_sld->setAlarmLookup([this](const QList<qint64> &signalIds) {
        QList<arp::canvas::ElementAlarmInfo> alarms;
        const QList<AlarmEvent> events = m_alarms->model()->unackedOfSignals(signalIds);
        for (int i = 0; i < events.size(); ++i) {
            arp::canvas::ElementAlarmInfo alarm;
            alarm.level = alarmCategoryTitle(events.at(i).category);
            alarm.time = events.at(i).time;
            alarm.text = events.at(i).text;
            alarm.accident = events.at(i).category == AlarmCategory::Accident;
            alarms.append(alarm);
        }
        return alarms;
    });

    connect(m_sld, &SldView::manualRequested, this, &TaskBar::onManualRequested);
    connect(m_sld, &SldView::simulationExitRequested, this, &TaskBar::onSimulationExit);
    m_sld->setExtraMenu([this](QMenu *menu, const QString &elementId) {
        addWfActions(menu, elementId);
        addCurveAction(menu, elementId);
    });
    // 在挂的安全标示牌：本机挂摘牌、票内挂摘牌项、配置重装后都会发 signsChanged。
    connect(m_wf, &WfService::signsChanged, this, [this]() { refreshSignBadges(); });
    // 画面上的跳转按钮、空白处右键「返回上一幅画面」（sld-runtime 第 8 节）。
    connect(m_sld, &SldView::pictureRequested, this, [this](qint64 picId) { showPicture(picId); });
    connect(m_sld, &SldView::systemFunctionRequested, this,
            [this](int function) { runSystemFunction(function); });
    m_sld->setBlankMenu([this](QMenu *menu) {
        if (m_pictureNav->back.isEmpty()) {
            return;
        }
        QAction *back = menu->addAction(tr("返回上一幅画面"));
        back->setObjectName(QStringLiteral("sld.back"));
        connect(back, &QAction::triggered, this, [this]() { backPicture(); });
    });
    m_sld->setManualNoteLookup(
        [this](const arp::canvas::ElementInfo &info) { return manualNoteOf(info); });
    m_manualReason = [this](int pointType, qint64 pointId) {
        return manualReasonFromLog(pointType, pointId);
    };

    buildBar();
    refreshSessionUi();
    refreshAlarmChrome();

    QTimer *clock = new QTimer(this);
    clock->setInterval(kClockTickMs);
    connect(clock, &QTimer::timeout, this, &TaskBar::onClockTick);
    clock->start();
    onClockTick();

    connect(m_guard, &ProcessGuard::processFault, m_messageLabel, &QLabel::setText);
}

/* 声音控制器在子对象里，比成员 m_defaultSink 晚析构：先拆掉它，免得析构途中再往已拆的去处发命令。
 */
TaskBar::~TaskBar() {
    stopAsyncConfigReload();
    delete m_sound;
    m_sound = nullptr;
}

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

void TaskBar::paintEvent(QPaintEvent *event)
{
    QWidget::paintEvent(event);
    // 任务栏顶边一条柔和细线，把浅色纸面任务栏和上方纯黑主接线图清晰隔开。
    QPainter painter(this);
    painter.setPen(palette().color(QPalette::Mid));
    painter.drawLine(0, 0, width() - 1, 0);
}

void TaskBar::buildBar()
{
    QHBoxLayout *layout = new QHBoxLayout(this);
    const int gap = ui::Metrics::gap();
    layout->setContentsMargins(gap * 2, gap, gap * 2, gap);
    layout->setSpacing(gap + gap / 2);

    m_startButton = barButton(tr("开始"), QStringLiteral("taskbar.start"), this);
    m_startButton->setIcon(ui::Icons::icon(ui::IconKind::Apps));
    m_startButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    QFont startFont = m_startButton->font();
    startFont.setBold(true);
    m_startButton->setFont(startFont);
    m_startMenu = buildStartMenu();
    /* 菜单从按钮上方弹出，像开始菜单；不挂在按钮上，按钮就不画下拉箭头。 */
    connect(m_startButton, &QToolButton::clicked, this, [this]() {
        const QPoint corner = m_startButton->mapToGlobal(QPoint(0, 0));
        m_startMenu->popup(QPoint(corner.x(), corner.y() - m_startMenu->sizeHint().height()));
    });

    // 快捷按钮：和「开始」菜单里的同名项做同一件事。
    ui::ToolBar *quick = new ui::ToolBar(tr("快捷"), QStringLiteral("taskbar.quick"), this);
    quick->setMovable(false);
    connect(quick->addCommand(tr("主接线图"), ui::IconKind::Diagram), &QAction::triggered, this, &TaskBar::onShowSld);
    connect(quick->addCommand(tr("告警窗"), ui::IconKind::Alarm), &QAction::triggered, this, &TaskBar::onShowAlarms);
    connect(quick->addCommand(tr("实时数据"), ui::IconKind::Table), &QAction::triggered, this,
            &TaskBar::onOpenRealtime);
    connect(quick->addCommand(tr("组态工具"), ui::IconKind::Studio), &QAction::triggered, this,
            &TaskBar::onLaunchStudio);

    // 信息区：最新一条告警，两行，纯白平底加柔和细框，读起来不压字。
    m_messageLabel = new QLabel(this);
    m_messageLabel->setObjectName(QStringLiteral("taskbar.message"));
    m_messageLabel->setFrameShape(QFrame::StyledPanel);
    m_messageLabel->setAutoFillBackground(true);
    m_messageLabel->setContentsMargins(gap * 2, gap / 2, gap * 2, gap / 2);
    m_messageLabel->setWordWrap(true);
    m_messageLabel->setMinimumWidth(fontMetrics().averageCharWidth() * 40);
    m_messageLabel->setMaximumHeight(fontMetrics().height() * 2 + gap * 2);
    m_messageLabel->setText(tr("没有新的告警信息"));

    m_userLabel = new QLabel(this);
    m_userLabel->setObjectName(QStringLiteral("taskbar.user"));
    m_userLabel->setContentsMargins(gap, 0, gap, 0);
    m_safeLabel = new QLabel(this);
    m_safeLabel->setObjectName(QStringLiteral("taskbar.safe"));
    m_safeLabel->setContentsMargins(gap, 0, gap, 0);
    m_safeLabel->hide();
    // 告警灯：有未复归告警时上色，单击随时重新打开告警窗。
    m_alarmButton = barButton(tr("告警"), QStringLiteral("taskbar.alarm"), this);
    QFont alarmFont = m_alarmButton->font();
    alarmFont.setBold(true);
    m_alarmButton->setFont(alarmFont);
    connect(m_alarmButton, &QToolButton::clicked, this, &TaskBar::onShowAlarms);
    // 静音开关：按下后告警不响声，闪烁和自动弹出照常；状态存本机设置。
    m_muteButton = barButton(tr("静音"), QStringLiteral("taskbar.mute"), this);
    m_muteButton->setCheckable(true);
    m_muteButton->setIcon(ui::Icons::icon(ui::IconKind::Mute));
    m_muteButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_muteButton->setChecked(m_soundSettings->muted());
    m_muteButton->setToolTip(tr("告警不响声；闪烁和自动弹出照常"));
    connect(m_muteButton, &QToolButton::toggled, this, &TaskBar::onMuteToggled);
    m_clockLabel = new QLabel(this);
    m_clockLabel->setObjectName(QStringLiteral("taskbar.clock"));
    m_clockLabel->setContentsMargins(gap * 2, gap / 2, gap * 2, gap / 2);

    layout->addWidget(m_startButton);
    layout->addWidget(barSeparator(this));
    layout->addWidget(quick);
    layout->addWidget(barSeparator(this));
    layout->addWidget(m_messageLabel, 1);
    layout->addWidget(barSeparator(this));
    layout->addWidget(m_userLabel);
    layout->addWidget(m_safeLabel);
    layout->addWidget(barSeparator(this));
    layout->addWidget(m_alarmButton);
    layout->addWidget(m_muteButton);
    layout->addWidget(m_clockLabel);

    // 颜色全取应用的纸面调色板（main 里设）；只有时钟和信息区按 NS3000 任务栏另取 arp_ui 定义的色。
    QPalette message = m_messageLabel->palette();
    message.setColor(QPalette::Window, message.color(QPalette::Base));
    message.setColor(QPalette::WindowText, message.color(QPalette::Link));
    m_messageLabel->setPalette(message);
    QPalette clockPalette = m_clockLabel->palette();
    clockPalette.setColor(QPalette::Window, ui::Palette::clockFace());
    clockPalette.setColor(QPalette::WindowText, ui::Palette::clockInk());
    m_clockLabel->setPalette(clockPalette);
    m_clockLabel->setAutoFillBackground(true);
    QFont clockFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    clockFont.setBold(true);
    clockFont.setPointSize(ui::Metrics::bodyPointSize() + 2);
    m_clockLabel->setFont(clockFont);
}

QMenu *TaskBar::buildStartMenu()
{
    QMenu *menu = new QMenu(this);
    menu->setObjectName(QStringLiteral("taskbar.menu"));

    // 菜单顶上的横幅：当前用户或「用户未登录」。
    m_menuBanner = new QLabel(menu);
    m_menuBanner->setObjectName(QStringLiteral("taskbar.banner"));
    const int gap = ui::Metrics::gap();
    m_menuBanner->setContentsMargins(gap * 4, gap * 3, gap * 8, gap * 3);
    m_menuBanner->setAutoFillBackground(true);
    QPalette banner = m_menuBanner->palette();
    banner.setColor(QPalette::Window, ui::Palette::accent());
    banner.setColor(QPalette::WindowText, QColor(255, 255, 255));
    m_menuBanner->setPalette(banner);
    QFont bannerFont = m_menuBanner->font();
    bannerFont.setBold(true);
    bannerFont.setPointSize(bannerFont.pointSize() + 2);
    m_menuBanner->setFont(bannerFont);
    QWidgetAction *bannerAction = new QWidgetAction(menu);
    bannerAction->setDefaultWidget(m_menuBanner);
    menu->addAction(bannerAction);

    QMenu *running = menu->addMenu(ui::Icons::icon(ui::IconKind::Preview), tr("系统运行"));
    QAction *sld = running->addAction(tr("主接线图"));
    sld->setObjectName(QStringLiteral("menu.sld"));
    connect(sld, &QAction::triggered, this, &TaskBar::onShowSld);
    // 库里的画面清单，接库后（attachPictures）填；没接库时只有内置样例，不出这一项。
    m_pictureMenu = running->addMenu(tr("画面"));
    m_pictureMenu->setObjectName(QStringLiteral("menu.pictures"));
    m_pictureMenu->menuAction()->setVisible(false);
    QAction *alarms = running->addAction(tr("告警窗"));
    alarms->setObjectName(QStringLiteral("menu.alarm"));
    connect(alarms, &QAction::triggered, this, &TaskBar::onShowAlarms);
    QAction *realtime = running->addAction(tr("实时数据"));
    realtime->setObjectName(QStringLiteral("menu.realtime"));
    connect(realtime, &QAction::triggered, this, &TaskBar::onOpenRealtime);

    QMenu *apps = menu->addMenu(ui::Icons::icon(ui::IconKind::Apps), tr("应用功能"));
    QAction *report = apps->addAction(tr("报表"));
    report->setObjectName(QStringLiteral("menu.report"));
    connect(report, &QAction::triggered, this, &TaskBar::onOpenReport);
    QAction *tickets = apps->addAction(tr("操作票"));
    tickets->setObjectName(QStringLiteral("menu.tickets"));
    connect(tickets, &QAction::triggered, this, &TaskBar::onOpenTickets);
    QAction *history = apps->addAction(tr("历史与曲线查询"));
    history->setObjectName(QStringLiteral("menu.history"));
    connect(history, &QAction::triggered, this, [this]() { openHistory(); });

    QMenu *maintenance = menu->addMenu(ui::Icons::icon(ui::IconKind::Settings), tr("维护工具"));
    m_studioAction = maintenance->addAction(tr("组态工具"));
    m_studioAction->setObjectName(QStringLiteral("menu.studio"));
    connect(m_studioAction, &QAction::triggered, this, &TaskBar::onLaunchStudio);
    m_maintAction = maintenance->addAction(tr("系统维护"));
    m_maintAction->setObjectName(QStringLiteral("menu.maint"));
    connect(m_maintAction, &QAction::triggered, this, [this]() { launchMaint(); });

    QMenu *debugging = menu->addMenu(ui::Icons::icon(ui::IconKind::Monitor), tr("调试工具"));
    QAction *protocol = debugging->addAction(tr("报文监视"));
    protocol->setObjectName(QStringLiteral("menu.protocol"));
    connect(protocol, &QAction::triggered, this, &TaskBar::onOpenProtocol);
    QAction *pointCheck = debugging->addAction(tr("调试对点"));
    pointCheck->setObjectName(QStringLiteral("menu.pointCheck"));
    connect(pointCheck, &QAction::triggered, this, &TaskBar::onOpenPointCheck);

    menu->addSeparator();
    m_loginAction = menu->addAction(ui::Icons::icon(ui::IconKind::User), tr("用户登录"));
    m_loginAction->setObjectName(QStringLiteral("menu.login"));
    connect(m_loginAction, &QAction::triggered, this, &TaskBar::onSessionClicked);
    // 「关于」：版本、提交号、编译时间（与 arp_client -v 同一份）。
    QAction *about = menu->addAction(tr("关于"));
    about->setObjectName(QStringLiteral("menu.about"));
    connect(about, &QAction::triggered, this, [this]() {
        if (!inCheck()) {
            arp::ui::showAbout(this, tr("运行主程序"), QStringLiteral("arp_client"), QString());
        }
    });
    menu->addSeparator();
    m_exitAction = menu->addAction(ui::Icons::icon(ui::IconKind::Power), tr("退出系统"));
    m_exitAction->setObjectName(QStringLiteral("menu.exit"));
    connect(m_exitAction, &QAction::triggered, this, &TaskBar::onExit);
    return menu;
}

QMenu *TaskBar::startMenu() const
{
    return m_startMenu;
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
    // 开了自动弹出的级别（缺省只有事故）还有未确认告警时，启动就弹出告警窗。
    if (m_sound->wantsPopup()) {
        showAlarmWindow();
    }
    /* 自检和截图用带进程号的通道名，同一台机上同时运行的客户端不会抢同一个通道。 */
    const bool offline = inCheck() || QApplication::instance()->property("arp.client.snap").toBool();
    if (offline && m_sessionChannel.isEmpty()) {
        m_sessionChannel = QStringLiteral("arp_client_check_%1").arg(QCoreApplication::applicationPid());
    }
    QString error;
    if (!m_publisher->listen(m_sessionChannel, &error)) {
        m_messageLabel->setText(tr("登录共享通道不可用：%1").arg(error));
    }
    publishSession();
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
    return saveCardSnap(file, error);
}

/* 截图时另存一张悬停信息卡：画面里第一个有关联的图元，存为 <文件>-card.png。 */
bool TaskBar::saveCardSnap(const QString &file, QString *error) {
    const QList<arp::canvas::Element> &elements = m_sld->document().sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        if (!m_sld->showCardFor(elements.at(i).id, m_sld->mapToGlobal(QPoint(0, 0)))) {
            continue;
        }
        QWidget *card = m_sld->findChild<QWidget *>(QStringLiteral("sld.card"));
        QString name = file;
        name.replace(QRegularExpression(QStringLiteral("\\.png$"),
                                        QRegularExpression::CaseInsensitiveOption),
                     QStringLiteral("-card.png"));
        const bool saved = card != nullptr && card->grab().save(name, "PNG");
        m_sld->hideCard();
        if (!saved && error != nullptr) {
            *error = tr("无法写入截图：%1").arg(name);
        }
        return saved;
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

bool TaskBar::studioLaunchPending() const { return m_pendingTool == Tool::Studio; }

QString TaskBar::messageText() const
{
    return m_messageLabel->text();
}

bool TaskBar::startProcessGuard(const QString &configPath)
{
    QString error;
    if (!m_guard->start(configPath, &error)) {
        m_messageLabel->setText(tr("后台进程未拉起：%1").arg(error));
        return false;
    }
    return true;
}

ProcessGuard *TaskBar::processGuard() const
{
    return m_guard;
}

void TaskBar::setDbConfig(const QString &dbConfig)
{
    m_dbConfig = dbConfig;
}

void TaskBar::setSessionChannel(const QString &channel)
{
    m_sessionChannel = channel;
}

QString TaskBar::sessionChannel() const
{
    return m_publisher->channelName();
}

void TaskBar::setLoginMinutes(int minutes)
{
    m_loginMinutes = minutes > 0 ? minutes : kDefaultLoginMinutes;
}

int TaskBar::loginMinutes() const
{
    return m_loginMinutes;
}

void TaskBar::closeOperatorWindowsForSessionChange(const QString &reason)
{
    QList<QPointer<ControlDialog> > controlDialogs;
    if (m_sld != nullptr) {
        const QList<ControlDialog *> sldControls = m_sld->findChildren<ControlDialog *>();
        for (int i = 0; i < sldControls.size(); ++i) {
            controlDialogs.append(sldControls.at(i));
        }
    }
    const QList<ControlDialog *> barControls = findChildren<ControlDialog *>();
    for (int i = 0; i < barControls.size(); ++i) {
        if (!controlDialogs.contains(barControls.at(i))) {
            controlDialogs.append(barControls.at(i));
        }
    }
    for (int i = 0; i < controlDialogs.size(); ++i) {
        if (!controlDialogs.at(i).isNull()) {
            controlDialogs.at(i)->abortForSessionChange(reason);
        }
    }

    QList<QPointer<QDialog> > signDialogs;
    const QWidget *roots[2] = {m_sld, this};
    for (int r = 0; r < 2; ++r) {
        if (roots[r] == nullptr) {
            continue;
        }
        const QList<PlaceSignDialog *> placeList = roots[r]->findChildren<PlaceSignDialog *>();
        for (int i = 0; i < placeList.size(); ++i) {
            if (!signDialogs.contains(placeList.at(i))) {
                signDialogs.append(placeList.at(i));
            }
        }
        const QList<RemoveSignDialog *> removeList = roots[r]->findChildren<RemoveSignDialog *>();
        for (int i = 0; i < removeList.size(); ++i) {
            if (!signDialogs.contains(removeList.at(i))) {
                signDialogs.append(removeList.at(i));
            }
        }
    }
    for (int i = 0; i < signDialogs.size(); ++i) {
        if (!signDialogs.at(i).isNull()) {
            signDialogs.at(i)->reject();
        }
    }

    if (m_ticketWindow != nullptr) {
        TicketWindow *ticket = static_cast<TicketWindow *>(m_ticketWindow);
        ticket->abortForSessionChange(reason);
        m_ticketWindow->close();
    }
}

void TaskBar::refreshSessionUi()
{
    const bool loggedIn = m_session.isLoggedIn();
    m_userLabel->setText(loggedIn ? tr("当前用户 %1").arg(m_session.userName()) : tr("未登录"));
    m_menuBanner->setText(loggedIn ? m_session.userName() : tr("用户未登录"));
    m_loginAction->setText(loggedIn ? tr("用户注销") : tr("用户登录"));
    m_sld->setManualAllowed(manualAllowed());
    m_exitAction->setEnabled(true);
    // 注销、超时或降权为非操作员时，立即撤销在途 SBO 选择并关闭所有遥控/操作票/挂摘牌窗口。
    if (!manualAllowed()) {
        closeOperatorWindowsForSessionChange(
            loggedIn ? tr("当前登录用户没有操作权限，已中止并关闭操作窗口")
                     : tr("当前会话已注销，已撤销在途选择并关闭操作窗口"));
    } else if (m_ticketWindow != nullptr) {
        static_cast<TicketWindow *>(m_ticketWindow)->refreshSession();
    }
    // 调试对点窗口（含人工置数）仅维护角色可用；注销或切换为非维护账户时关闭。
    if (m_pointCheckWindow != nullptr && m_session.role() != arp::ui::Role::Maintenance) {
        m_pointCheckWindow->close();
    }
}

void TaskBar::publishSession()
{
    m_publisher->publish(m_session);
}

/* 告警灯：有未复归告警时上色；会闪的分类（事故、预告、越限、告知、变位）有未确认时闪，确认后停闪。
 * 自动弹出告警窗只看新来的告警和启动时的未确认告警（AlarmSoundController），这里不弹。 */
void TaskBar::refreshAlarmChrome()
{
    // 截图时不闪，灯常亮，截出来的图与截的时刻无关。
    const bool snap = QApplication::instance()->property("arp.client.snap").toBool();
    const bool flashing = m_sound != nullptr && m_sound->wantsFlash() && !snap;
    if (flashing && !m_flashTimer->isActive()) {
        m_flashPhase = true;
        m_flashTimer->start();
    } else if (!flashing && m_flashTimer->isActive()) {
        m_flashTimer->stop();
        m_flashPhase = true;
    }
    applyAlarmLamp();
}

void TaskBar::applyAlarmLamp() {
    const bool lit = m_flashPhase || !m_flashTimer->isActive();
    if (hasUnrestoredAlarm() && lit) {
        ui::StatusColors::apply(m_alarmButton, ui::StatusTone::Alarm, true);
    } else {
        ui::StatusColors::apply(m_alarmButton, ui::StatusTone::Normal);
    }
    m_alarms->setFlashPhase(lit);
}

void TaskBar::onAlarmFlash() {
    m_flashPhase = !m_flashPhase;
    applyAlarmLamp();
}

bool TaskBar::alarmFlashing() const { return m_flashTimer->isActive(); }

AlarmSoundController *TaskBar::alarmSound() const { return m_sound; }

void TaskBar::setSoundSink(SoundSink *sink) {
    m_sound->setSink(sink != nullptr ? sink : m_defaultSink.get());
}

void TaskBar::onMuteToggled(bool muted) {
    m_sound->setMuted(muted);
    saveSoundSettings();
}

void TaskBar::saveSoundSettings() {
    QString error;
    if (!m_soundSettingsPath.isEmpty() && !m_soundSettings->save(m_soundSettingsPath, &error)) {
        m_messageLabel->setText(tr("告警声音设置没有存上：%1").arg(error));
    }
}

/* 告警窗「设置」：模态，确定后存本机 ini 并同步告警音量。自检不弹框。 */
void TaskBar::onAlarmSettings() {
    if (inCheck()) {
        return;
    }
    const int oldVolume = m_soundSettings->volume();
    AlarmSettingsDialog dialog(*m_soundSettings, m_alarms);
    connect(&dialog, &AlarmSettingsDialog::volumePreviewRequested, this,
            [this](int percent) { m_sound->setVolume(percent); });
    connect(&dialog, &AlarmSettingsDialog::testSoundRequested, this, [this](int percent) {
        m_sound->setVolume(percent);
        m_sound->testSound(SoundLevel::Forecast);
    });
    if (dialog.exec() != QDialog::Accepted) {
        m_sound->setVolume(oldVolume);
        return;
    }
    *m_soundSettings = dialog.settings();
    m_sound->setVolume(m_soundSettings->volume());
    saveSoundSettings();
    refreshAlarmChrome();
}

void TaskBar::showAlarmWindow()
{
    const QRect host = m_sld->geometry();
    auto placeAtCorner = [this, &host]() {
        fitAboveBar(m_alarms);
        // 首次弹出或窗体移出主画面区域时，放在主接线图右下角、任务栏上方；之后保持值班员拖到的位置。
        const int margin = fontMetrics().height();
        QPoint at(host.right() - m_alarms->width() - margin, host.bottom() - m_alarms->height() - margin);
        at.setX(qMax(at.x(), host.left()));
        at.setY(qMax(at.y(), host.top()));
        m_alarms->move(at);
    };
    if (!m_alarms->isVisible()) {
        placeAtCorner();
        showInFront(m_alarms);
        return;
    }
    showInFront(m_alarms);
    if (!host.isEmpty() && !host.intersects(m_alarms->geometry())) {
        placeAtCorner();
        showInFront(m_alarms);
    }
}

/* 弹出的窗口不超出任务栏上方的区域（主接线图占的就是这块，placeOnScreen / placeForSnap 摆好）。
 * 屏幕小、缩放大时（如 1920x1080 的 150%）按区域收小，内容由各窗口自己的滚动区接住。 */
void TaskBar::fitAboveBar(QWidget *window) const
{
    const QRect area = m_sld->geometry();
    const int titleBar = window->style()->pixelMetric(QStyle::PM_TitleBarHeight, nullptr, window);
    const QSize limit(area.width(), qMax(1, area.height() - titleBar));
    window->resize(window->size().boundedTo(limit));
}

void TaskBar::onShowAlarms()
{
    showAlarmWindow();
}

void TaskBar::showSld()
{
    showInFront(m_sld);
}

bool TaskBar::attachPictures(arp::db::Database *db, qint64 startPicId,
                             arp::canvas::RuntimeCatalog *catalog, QString *error)
{
    PictureNavigator &nav = *m_pictureNav;
    if (db == nullptr || !db->isOpen()) {
        *error = tr("配置库没有打开");
        return false;
    }
    if (!nav.settingsPathSet) {
        const bool offline =
            inCheck() || QApplication::instance()->property("arp.client.snap").toBool();
        if (!offline) {
            const QDir bin(QCoreApplication::applicationDirPath());
            nav.settingsPath =
                QDir::cleanPath(bin.absoluteFilePath(QStringLiteral("../conf/sld_view.ini")));
        }
        nav.settingsPathSet = true;
    }
    nav.db = db;
    nav.historyRegistrationsLoaded = false;
    m_configWatch.reset(
        new arp::operate::ConfigWatch(configTables(m_wf != nullptr && m_wf->store() != nullptr)));
    markConfigLoaded();
    QList<arp::canvas::PictureEntry> entries;
    if (!arp::canvas::listPictures(*db, &entries, error)) {
        return false;
    }
    nav.entries = entries;
    nav.back.clear();
    nav.current = 0;
    // 起始画面：给定的 → 本机记住的 → 编号最小、存过的那幅 → 编号最小的那幅（提示没存过）。
    qint64 start = 0;
    const qint64 candidates[] = {startPicId, rememberedPicture()};
    for (int c = 0; c < 2 && start == 0; ++c) {
        for (int i = 0; i < entries.size(); ++i) {
            if (candidates[c] != 0 && entries.at(i).picId == candidates[c]) {
                start = candidates[c];
                break;
            }
        }
    }
    for (int i = 0; i < entries.size() && start == 0; ++i) {
        if (entries.at(i).hasContent) {
            start = entries.at(i).picId;
        }
    }
    if (start == 0 && !entries.isEmpty()) {
        start = entries.first().picId;
    }
    // 运行目录整库装一次（点、限值、策略、名称），只有挂牌随画面换。
    QString startName;
    for (int i = 0; i < entries.size(); ++i) {
        if (entries.at(i).picId == start) {
            startName = entries.at(i).fileName;
        }
    }
    if (!arp::canvas::loadRuntimeCatalog(*db, startName, &nav.catalog, error)) {
        return false;
    }
    if (start == 0) {
        m_sld->showEmpty(tr("配置库里还没有画面。请先在组态工具里画好画面并保存。"));
        m_sld->setPointNames(nav.catalog);
    } else if (!switchPicture(start, false, error)) {
        return false;
    }
    refreshPictureMenu();
    if (catalog != nullptr) {
        *catalog = nav.catalog;
    }
    if (m_configTimer == nullptr) {
        m_configTimer = new QTimer(this);
        m_configTimer->setInterval(kConfigPollMs);
        connect(m_configTimer, &QTimer::timeout, this, &TaskBar::onConfigPoll);
        m_configTimer->start();
    }
    if (m_chartHistoryTimer == nullptr) {
        m_chartHistoryTimer = new QTimer(this);
        m_chartHistoryTimer->setInterval(kChartHistoryRefreshMs);
        connect(m_chartHistoryTimer, &QTimer::timeout, this, [this]() { refreshHistoryCharts(); });
        m_chartHistoryTimer->start();
    }
    return true;
}

void TaskBar::markConfigLoaded()
{
    PictureNavigator &nav = *m_pictureNav;
    const arp::rtdb::ConfigStamp stamp = arp::rtdb::RtdbMng::instance().configStamp();
    qint64 version = 0;
    QString error;
    if (nav.db == nullptr || !arp::operate::readConfigVersion(nav.db, &version, &error)) {
        version = stamp.generation != 0 ? stamp.version : -1;
    }
    m_configWatch->markLoaded(stamp.generation, version);
}

void TaskBar::onConfigPoll()
{
    pollConfigurationAsync();
}

bool TaskBar::isConfigReloading() const
{
    return m_asyncConfigReload && m_asyncConfigReload->worker != nullptr;
}

void TaskBar::stopAsyncConfigReload()
{
    if (m_asyncConfigReload && m_asyncConfigReload->worker != nullptr) {
        disconnect(m_asyncConfigReload->worker.get(), &QThread::finished, this,
                   &TaskBar::onAsyncConfigReloadFinished);
        m_asyncConfigReload->worker->wait();
        m_asyncConfigReload->worker.reset();
    }
}

bool TaskBar::tryIncrementalReload(const QStringList &changedTables)
{
    PictureNavigator &nav = *m_pictureNav;
    if (!m_configWatch || !m_configWatch->canIncrementalReload() || nav.db == nullptr
        || !nav.db->isOpen()) {
        return false;
    }
    const QVector<arp::operate::ConfigChangeRecord> records = m_configWatch->lastChangedRecords();
    if (records.isEmpty()) {
        return false;
    }

    arp::canvas::RuntimeCatalogPatch patch;
    bool hasCatalogPatch = false;
    bool historyRegChanged = false;
    bool wfSignsChanged = false;
    bool wfTablesChanged = false;
    bool digitalChanged = false;
    bool placeChanged = false;
    bool bindingsChanged = false;
    bool realtimeChanged = false;
    bool protocolPortsChanged = false;
    bool sysInfoChanged = false;
    bool usersChanged = false;

    for (int i = 0; i < records.size(); ++i) {
        const arp::operate::ConfigChangeRecord &rec = records.at(i);
        if (rec.tableName == QLatin1String("RTDIGITAL")) {
            patch.digitalIds.append(rec.recordId);
            hasCatalogPatch = true;
            digitalChanged = true;
            bindingsChanged = true;
            realtimeChanged = true;
            wfTablesChanged = true;
        } else if (rec.tableName == QLatin1String("RTANALOG")) {
            patch.analogIds.append(rec.recordId);
            hasCatalogPatch = true;
            bindingsChanged = true;
            realtimeChanged = true;
        } else if (rec.tableName == QLatin1String("RTCONTROL")) {
            patch.controlIds.append(rec.recordId);
            hasCatalogPatch = true;
            realtimeChanged = true;
            wfTablesChanged = true;
        } else if (rec.tableName == QLatin1String("RTPOWER")) {
            patch.powerIds.append(rec.recordId);
            hasCatalogPatch = true;
            realtimeChanged = true;
        } else if (rec.tableName == QLatin1String("ARPSET")) {
            patch.setpointIds.append(rec.recordId);
            hasCatalogPatch = true;
            realtimeChanged = true;
        } else if (rec.tableName == QLatin1String("RTCALCULATION")
                   || rec.tableName == QLatin1String("CFGDIAODU")
                   || rec.tableName == QLatin1String("CFGDIAODUSIG")
                   || rec.tableName == QLatin1String("CFGHOST")) {
            realtimeChanged = true;
        } else if (rec.tableName == QLatin1String("RTUNITINFO")) {
            realtimeChanged = true;
            protocolPortsChanged = true;
        } else if (rec.tableName == QLatin1String("RTNODEINFO")
                   || rec.tableName == QLatin1String("CFGSECTION")
                   || rec.tableName == QLatin1String("CFGCOMMPORT")
                   || rec.tableName == QLatin1String("CFGUNITMODEL")
                   || rec.tableName == QLatin1String("PROTOCOLS")) {
            protocolPortsChanged = true;
        } else if (rec.tableName == QLatin1String("CFGSYSUSER")
                   || rec.tableName == QLatin1String("CFGSYSUSERGROUP")) {
            usersChanged = true;
        } else if (rec.tableName == QLatin1String("CFGSITE")) {
            patch.siteIds.append(rec.recordId);
            hasCatalogPatch = true;
            placeChanged = true;
            realtimeChanged = true;
            wfTablesChanged = true;
        } else if (rec.tableName == QLatin1String("CFGBAY")) {
            patch.bayIds.append(rec.recordId);
            hasCatalogPatch = true;
            placeChanged = true;
            realtimeChanged = true;
            wfTablesChanged = true;
        } else if (rec.tableName == QLatin1String("CFGEQUIP")) {
            patch.equipIds.append(rec.recordId);
            hasCatalogPatch = true;
            realtimeChanged = true;
            wfTablesChanged = true;
        } else if (rec.tableName == QLatin1String("SIGNDATA")) {
            patch.reloadTagMarks = true;
            hasCatalogPatch = true;
            bindingsChanged = true;
        } else if (rec.tableName == QLatin1String("SYMBOLGRPPOLICYINFO")) {
            patch.reloadPolicies = true;
            hasCatalogPatch = true;
            bindingsChanged = true;
        } else if (rec.tableName == QLatin1String("CFGSIGNMODEL")
                   || rec.tableName == QLatin1String("HISSIGNDATA")) {
            wfSignsChanged = true;
        } else if (rec.tableName == QLatin1String("SYSINFOTABLE")) {
            sysInfoChanged = true;
            wfTablesChanged = true;
        } else if (rec.tableName == QLatin1String("CFGWFSYSPARAM")
                   || rec.tableName == QLatin1String("CFGWFRULE")
                   || rec.tableName == QLatin1String("CFGWFRULEWARNINGTYPE")
                   || rec.tableName == QLatin1String("CFGWFDEFAULTOPERTERM")
                   || rec.tableName == QLatin1String("CFGWFEQUIPOPERTERM")
                   || rec.tableName == QLatin1String("CFGWFLINKDEFINE")
                   || rec.tableName == QLatin1String("CFGWFTICKETTEMPLATEPARA")
                   || rec.tableName == QLatin1String("CFGWFKEYCOMMPARAM")
                   || rec.tableName == QLatin1String("CFGWFEQUIPLOCK")
                   || rec.tableName == QLatin1String("STDWFLOCKTYPE")
                   || rec.tableName == QLatin1String("WFHOSTCFG")
                   || rec.tableName == QLatin1String("WFSIGMAP")
                   || rec.tableName == QLatin1String("WFDEFAULTOPERTERM")
                   || rec.tableName == QLatin1String("WFEQUIPOPERTERM")
                   || rec.tableName == QLatin1String("WFEQUIPLOCK")
                   || rec.tableName == QLatin1String("WFTICKETTEMPLATEPARA")
                   || rec.tableName == QLatin1String("WFTICKET")
                   || rec.tableName == QLatin1String("WFTICKETITEM")
                   || rec.tableName == QLatin1String("WFTYPICALTICKET")
                   || rec.tableName == QLatin1String("WFPRESAVEDTICKET")
                   || rec.tableName == QLatin1String("WFTEMPSAVEDTICKET")) {
            wfTablesChanged = true;
        } else if (rec.tableName == QLatin1String("HTDAYSTORE")) {
            historyRegChanged = true;
        } else {
            // PICFILEINFO / SCENEFILEINFO / STDVALUNIT 等走全量/后台重装路径。
            return false;
        }
    }
    (void)changedTables;

    const arp::rtdb::ConfigStamp preStamp = arp::rtdb::RtdbMng::instance().configStamp();
    qint64 preVersion = 0;
    {
        QString verErr;
        if (nav.db == nullptr || !arp::operate::readConfigVersion(nav.db, &preVersion, &verErr)) {
            preVersion = preStamp.generation != 0 ? preStamp.version : -1;
        }
    }
    QString currentName;
    for (int i = 0; i < nav.entries.size(); ++i) {
        if (nav.entries.at(i).picId == nav.current) {
            currentName = nav.entries.at(i).fileName;
            break;
        }
    }
    if (hasCatalogPatch) {
        QString error;
        if (!arp::canvas::patchRuntimeCatalog(*nav.db, currentName, patch, &nav.catalog, &error)) {
            qWarning("arp_client: incremental configuration reload failed: %s",
                     error.toUtf8().constData());
            m_messageLabel->setText(tr("配置已修改，但增量读取没有成功，画面仍按修改前的显示"));
            return true;
        }
    }
    if (historyRegChanged) {
        nav.historyRegistrationsLoaded = false;
    }
    if (m_alarmFeed && (digitalChanged || placeChanged)) {
        if (digitalChanged) {
            m_alarmFeed->setSignalTypes(nav.catalog.alarmSignalTypeByYx);
        }
        m_alarmFeed->reloadCatalog();
    }
    if (hasCatalogPatch) {
        m_sld->setPointNames(nav.catalog);
        if (bindingsChanged && m_refresher != nullptr) {
            m_refresher->setBindings(
                arp::canvas::compileBindings(m_sld->document().sceneData(), nav.catalog));
        }
    }
    if (historyRegChanged) {
        refreshHistoryCharts();
    }
    if (realtimeChanged) {
        const bool dbOpen = m_db != nullptr && m_db->isOpen();
        if (m_realtime != nullptr) {
            m_realtimeStale = !m_realtime->isVisible();
            if (!m_realtimeStale && dbOpen) {
                m_realtime->page()->loadCatalog(m_db, nullptr);
            }
        }
        if (m_pointCheckWindow != nullptr) {
            m_pointCheckStale = !m_pointCheckWindow->isVisible();
            if (!m_pointCheckStale && dbOpen) {
                m_pointCheckWindow->page()->loadCatalog(m_db, nullptr);
            }
        }
    }
    if (protocolPortsChanged) {
        refreshProtocolPortDirectory(m_protocolWindow, m_reportDb != nullptr ? m_reportDb : nav.db);
    }
    if (sysInfoChanged
        && ((m_safeLabel != nullptr && m_safeLabel->isVisible())
            || dynamic_cast<arp::operate::DbUserDirectory *>(m_directory.get()) != nullptr)) {
        refreshSafeDaysLabel(nav.db, m_safeLabel);
    }
    if (usersChanged && m_login != nullptr && m_directory != nullptr) {
        m_login->setUsers(m_directory->users());
    }
    bool wfOk = true;
    if (m_wf != nullptr) {
        if (wfTablesChanged) {
            wfOk = m_wf->reloadTables();
        } else if (wfSignsChanged) {
            wfOk = m_wf->reloadSigns();
        }
    }
    if (wfOk) {
        m_configWatch->markLoaded(preStamp.generation, preVersion);
    }
    m_configReloads += 1;
    m_messageLabel->setText(tr("配置已修改，画面和点表已按最新配置更新"));
    return true;
}

bool TaskBar::pollConfiguration()
{
    PictureNavigator &nav = *m_pictureNav;
    if (!m_configWatch || nav.db == nullptr || !nav.db->isOpen()) {
        return false;
    }
    const arp::rtdb::ConfigStamp stamp = arp::rtdb::RtdbMng::instance().configStamp();
    if (!m_configWatch->changed(stamp.generation)) {
        return false;
    }
    QString why;
    QString error;
    if (!m_configWatch->needsReload(stamp.generation, stamp.version, nav.db, &why, &error)) {
        if (!error.isEmpty()) {
            qWarning("arp_client: cannot tell what the configuration change touched: %s",
                     error.toUtf8().constData());
        }
        return false;
    }
    const QStringList changed = m_configWatch->lastChangedTables();
    if (tryIncrementalReload(changed)) {
        qInfo("arp_client: configuration incrementally reloaded (%s)", why.toUtf8().constData());
        return true;
    }
    // 画面类的表改了（或全部重装）才重载当前画面；只改了点名、单位等时换名称和绑定就够，
    // 不收起正开着的信息卡。
    const bool pictures = needsPictureReload(changed);
    qInfo("arp_client: configuration changed (%s), reloading", why.toUtf8().constData());
    reloadConfiguration(pictures);
    return true;
}

bool TaskBar::pollConfigurationAsync()
{
    PictureNavigator &nav = *m_pictureNav;
    if (!m_configWatch || nav.db == nullptr || !nav.db->isOpen()) {
        return false;
    }
    if (isConfigReloading()) {
        return false;
    }
    const arp::rtdb::ConfigStamp stamp = arp::rtdb::RtdbMng::instance().configStamp();
    if (!m_configWatch->changed(stamp.generation)) {
        return false;
    }
    QString why;
    QString error;
    if (!m_configWatch->needsReload(stamp.generation, stamp.version, nav.db, &why, &error)) {
        if (!error.isEmpty()) {
            qWarning("arp_client: cannot tell what the configuration change touched: %s",
                     error.toUtf8().constData());
        }
        return false;
    }
    const QStringList changed = m_configWatch->lastChangedTables();
    if (tryIncrementalReload(changed)) {
        qInfo("arp_client: configuration incrementally reloaded (%s)", why.toUtf8().constData());
        return true;
    }
    const bool pictures = needsPictureReload(changed);
    const quint64 picSeq = nav.switchSeq;
    const qint64 fallbackVer = stamp.generation != 0 ? stamp.version : -1;
    QString currentName;
    for (int i = 0; i < nav.entries.size(); ++i) {
        if (nav.entries.at(i).picId == nav.current) {
            currentName = nav.entries.at(i).fileName;
            break;
        }
    }
    qInfo("arp_client: configuration changed (%s), loading in background",
          why.toUtf8().constData());
    std::unique_ptr<ConfigReloadThread> worker(new ConfigReloadThread(
        databaseConfigOf(*nav.db), currentName, pictures, stamp.generation, fallbackVer, picSeq));
    connect(worker.get(), &QThread::finished, this, &TaskBar::onAsyncConfigReloadFinished,
            Qt::QueuedConnection);
    m_asyncConfigReload->worker = std::move(worker);
    m_asyncConfigReload->worker->start();
    return true;
}

void TaskBar::onAsyncConfigReloadFinished()
{
    if (!m_asyncConfigReload || m_asyncConfigReload->worker == nullptr) {
        return;
    }
    std::unique_ptr<ConfigReloadThread> worker = std::move(m_asyncConfigReload->worker);
    worker->wait();
    if (!worker->ok()) {
        qWarning("arp_client: background configuration reload failed: %s",
                 worker->error().toUtf8().constData());
        m_messageLabel->setText(tr("配置已修改，但重新读取没有成功，画面仍按修改前的显示"));
        return;
    }
    if (m_configWatch) {
        m_configWatch->markLoaded(worker->stampGen(), worker->stampVersion());
    }
    applyReloadedConfiguration(worker->entries(), worker->catalog(), worker->pictures(),
                               worker->pictureSeq());
    // 后台装载期间若又发布了新版本，立即合并启动下一轮重装。
    const arp::rtdb::ConfigStamp latest = arp::rtdb::RtdbMng::instance().configStamp();
    if (m_configWatch && m_configWatch->changed(latest.generation)) {
        pollConfigurationAsync();
    }
}

void TaskBar::reloadConfiguration(bool pictures)
{
    PictureNavigator &nav = *m_pictureNav;
    const arp::rtdb::ConfigStamp preStamp = arp::rtdb::RtdbMng::instance().configStamp();
    qint64 preVersion = 0;
    {
        QString verErr;
        if (nav.db == nullptr || !arp::operate::readConfigVersion(nav.db, &preVersion, &verErr)) {
            preVersion = preStamp.generation != 0 ? preStamp.version : -1;
        }
    }
    const quint64 picSeq = nav.switchSeq;
    QString currentName;
    for (int i = 0; i < nav.entries.size(); ++i) {
        if (nav.entries.at(i).picId == nav.current) {
            currentName = nav.entries.at(i).fileName;
        }
    }
    QList<arp::canvas::PictureEntry> entries;
    arp::canvas::RuntimeCatalog catalog;
    QString error;
    if (!arp::canvas::listPictures(*nav.db, &entries, &error)
        || !arp::canvas::loadRuntimeCatalog(*nav.db, currentName, &catalog, &error)) {
        // 读库的原文带表名，只进日志；界面上说清现在显示的是什么。
        qWarning("arp_client: configuration reload failed: %s", error.toUtf8().constData());
        m_messageLabel->setText(tr("配置已修改，但重新读取没有成功，画面仍按修改前的显示"));
        return;
    }
    if (m_configWatch) {
        m_configWatch->markLoaded(preStamp.generation, preVersion);
    }
    applyReloadedConfiguration(entries, catalog, pictures, picSeq);
}

void TaskBar::applyReloadedConfiguration(const QList<arp::canvas::PictureEntry> &entries,
                                         const arp::canvas::RuntimeCatalog &catalog, bool pictures,
                                         quint64 loadedPictureSeq)
{
    PictureNavigator &nav = *m_pictureNav;
    QString error;
    nav.entries = entries;
    arp::canvas::RuntimeCatalog mergedCatalog = catalog;
    // 后台重装期间若用户切了画面，保留/重取新画面的挂牌坐标，不用旧画面的 tagMarks 覆盖。
    if (loadedPictureSeq != 0 && loadedPictureSeq != nav.switchSeq && nav.db != nullptr &&
        nav.db->isOpen()) {
        QString activeName;
        for (int i = 0; i < entries.size(); ++i) {
            if (entries.at(i).picId == nav.current) {
                activeName = entries.at(i).fileName;
                break;
            }
        }
        QList<arp::canvas::TagMark> freshMarks;
        QString markErr;
        if (!activeName.isEmpty() &&
            arp::canvas::loadPictureTagMarks(*nav.db, activeName, &freshMarks, &markErr)) {
            mergedCatalog.tagMarks = freshMarks;
        } else {
            mergedCatalog.tagMarks = nav.catalog.tagMarks;
        }
    }
    nav.catalog = mergedCatalog;
    nav.historyRegistrationsLoaded = false;
    if (m_alarmFeed) {
        m_alarmFeed->setSignalTypes(catalog.alarmSignalTypeByYx);
        m_alarmFeed->reloadCatalog();
    }
    bool stillThere = false;
    for (int i = 0; i < entries.size(); ++i) {
        stillThere = stillThere || entries.at(i).picId == nav.current;
    }
    if (nav.current != 0 && !stillThere) {
        // 当前画面被删掉了：回到编号最小、存过的那幅，「返回」的历史作废。
        nav.back.clear();
        qint64 start = 0;
        for (int i = 0; i < entries.size() && start == 0; ++i) {
            if (entries.at(i).hasContent) {
                start = entries.at(i).picId;
            }
        }
        if (start == 0) {
            nav.current = 0;
            m_sld->showEmpty(tr("配置库里还没有画面。请先在组态工具里画好画面并保存。"));
            m_sld->setPointNames(nav.catalog);
        } else if (!switchPicture(start, false, &error)) {
            qWarning("arp_client: picture reload failed: %s", error.toUtf8().constData());
        }
    } else if (nav.current != 0 && pictures) {
        if (!switchPicture(nav.current, false, &error)) {
            qWarning("arp_client: picture reload failed: %s", error.toUtf8().constData());
        }
    } else {
        m_sld->setPointNames(nav.catalog);
        if (m_refresher != nullptr) {
            m_refresher->setBindings(
                arp::canvas::compileBindings(m_sld->document().sceneData(), nav.catalog));
        }
        refreshHistoryCharts();
    }
    refreshPictureMenu();
    // 开着的实时数据、调试对点窗口马上重读点表；藏着的只记一笔，打开时再读（openRealtime、
    // openPointCheck），不在界面线程里白读两份内存表。
    const bool dbOpen = m_db != nullptr && m_db->isOpen();
    if (m_realtime != nullptr) {
        m_realtimeStale = !m_realtime->isVisible();
        if (!m_realtimeStale && dbOpen) {
            m_realtime->page()->loadCatalog(m_db, nullptr);
        }
    }
    if (m_pointCheckWindow != nullptr) {
        m_pointCheckStale = !m_pointCheckWindow->isVisible();
        if (!m_pointCheckStale && dbOpen) {
            m_pointCheckWindow->page()->loadCatalog(m_db, nullptr);
        }
    }
    refreshProtocolPortDirectory(m_protocolWindow, m_reportDb != nullptr ? m_reportDb : nav.db);
    if ((m_safeLabel != nullptr && m_safeLabel->isVisible())
        || dynamic_cast<arp::operate::DbUserDirectory *>(m_directory.get()) != nullptr) {
        refreshSafeDaysLabel(nav.db, m_safeLabel);
    }
    if (m_login != nullptr && m_directory != nullptr) {
        m_login->setUsers(m_directory->users());
    }
    if (m_wf != nullptr) {
        m_wf->reloadTables();
    }
    m_configReloads += 1;
    m_messageLabel->setText(tr("配置已修改，画面和点表已按最新配置更新"));
}

int TaskBar::configReloads() const
{
    return m_configReloads;
}

bool TaskBar::realtimeReloadPending() const
{
    return m_realtimeStale;
}

bool TaskBar::pointCheckReloadPending() const
{
    return m_pointCheckStale;
}

arp::canvas::RuntimeCatalog TaskBar::runtimeCatalog() const
{
    return m_pictureNav->catalog;
}

bool TaskBar::showPicture(qint64 picId)
{
    if (picId == m_pictureNav->current) {
        return true;
    }
    QString error;
    if (!switchPicture(picId, true, &error)) {
        m_messageLabel->setText(tr("换画面失败：%1").arg(error));
        return false;
    }
    return true;
}

bool TaskBar::backPicture()
{
    PictureNavigator &nav = *m_pictureNav;
    while (!nav.back.isEmpty()) {
        const qint64 previous = nav.back.takeLast();
        QString error;
        if (switchPicture(previous, false, &error)) {
            return true;
        }
        m_messageLabel->setText(tr("换画面失败：%1").arg(error));
    }
    return false;
}

qint64 TaskBar::currentPicture() const { return m_pictureNav->current; }

QList<arp::canvas::PictureEntry> TaskBar::pictures() const { return m_pictureNav->entries; }

void TaskBar::setPictureSettingsPath(const QString &path)
{
    m_pictureNav->settingsPath = path;
    m_pictureNav->settingsPathSet = true;
}

bool TaskBar::switchPicture(qint64 picId, bool pushBack, QString *error)
{
    PictureNavigator &nav = *m_pictureNav;
    if (nav.db == nullptr) {
        *error = tr("没有接配置库");
        return false;
    }
    arp::canvas::Document document;
    arp::canvas::PictureEntry entry;
    QList<arp::canvas::TagMark> marks;
    if (!arp::canvas::loadPicture(*nav.db, picId, &document, &entry, error)
        || !arp::canvas::loadPictureTagMarks(*nav.db, entry.fileName, &marks, error)) {
        return false;
    }
    if (pushBack && nav.current != 0 && nav.current != picId) {
        nav.back.append(nav.current);
        while (nav.back.size() > kPictureBackLimit) {
            nav.back.removeFirst();
        }
    }
    nav.current = picId;
    ++nav.switchSeq;
    nav.catalog.tagMarks = marks;
    // 离开画面停止刷新，进入画面立即刷新一次再按周期（sld-runtime 第 2 节「画面切换」）。
    if (m_refresher != nullptr) {
        m_refresher->stop();
    }
    if (entry.hasContent) {
        m_sld->showDocument(document);
    } else {
        m_sld->showEmpty(tr("画面「%1」还没有在组态工具里保存过，画不出来。").arg(entry.name));
    }
    m_sld->setPointNames(nav.catalog);
    if (m_refresher != nullptr) {
        // 刷新间隔按画面属性（格式版本 15，缺省 500 毫秒）。
        m_refresher->setPeriodMs(qMax(100, m_sld->document().sceneData().props().refreshMs));
        m_refresher->setBindings(
            arp::canvas::compileBindings(m_sld->document().sceneData(), nav.catalog));
        m_refresher->start();
    }
    if (entry.hasContent) {
        refreshHistoryCharts();
    }
    rememberPicture(picId);
    refreshPictureMenu();
    return true;
}

void TaskBar::refreshHistoryCharts(const QDateTime &now)
{
    PictureNavigator &nav = *m_pictureNav;
    if (nav.db == nullptr || !nav.db->isOpen()) {
        return;
    }
    const arp::canvas::SceneData &scene = m_sld->document().sceneData();
    if (!arp::canvas::sceneHasHistoryCharts(scene)) {
        return;
    }
    QString error;
    if (!nav.historyRegistrationsLoaded) {
        if (!nav.historyRegistrations.load(nav.db, &error)) {
            qWarning("arp_client: failed to load history registrations: %s",
                     error.toUtf8().constData());
            return;
        }
        nav.historyRegistrationsLoaded = true;
    }
    std::unique_ptr<arp::hisstore::HistoryBackend> backend =
        arp::hisstore::createHistoryBackend(arp::hisstore::defaultHistoryStore(), nav.db, &error);
    if (!backend) {
        qWarning("arp_client: failed to create history backend for charts: %s",
                 error.toUtf8().constData());
        return;
    }
    const QList<arp::canvas::ChartHistoryResult> results = arp::canvas::loadChartHistoryScene(
        scene, backend.get(), nav.historyRegistrations, now, &error);
    if (!error.isEmpty()) {
        qWarning("arp_client: failed to query history chart data: %s", error.toUtf8().constData());
    }
    for (int i = 0; i < results.size(); ++i) {
        m_sld->applyChartSeries(results.at(i).elementId, results.at(i).series, 0);
    }
}

/* 本机记住上一次的画面，下次启动打开它（conf/sld_view.ini 的 sld/lastPicture）。 */
void TaskBar::rememberPicture(qint64 picId)
{
    if (m_pictureNav->settingsPath.isEmpty()) {
        return;
    }
    QSettings ini(m_pictureNav->settingsPath, QSettings::IniFormat);
    ini.setIniCodec("UTF-8");
    ini.setValue(QStringLiteral("sld/lastPicture"), picId);
}

qint64 TaskBar::rememberedPicture() const
{
    if (m_pictureNav->settingsPath.isEmpty() || !QFileInfo::exists(m_pictureNav->settingsPath)) {
        return 0;
    }
    QSettings ini(m_pictureNav->settingsPath, QSettings::IniFormat);
    ini.setIniCodec("UTF-8");
    return ini.value(QStringLiteral("sld/lastPicture")).toLongLong();
}

/* 开始菜单「系统运行 → 画面」：库里每幅画面一项，当前画面打勾；没存过的画面灰掉。 */
void TaskBar::refreshPictureMenu()
{
    if (m_pictureMenu == nullptr) {
        return;
    }
    m_pictureMenu->clear();
    const PictureNavigator &nav = *m_pictureNav;
    for (int i = 0; i < nav.entries.size(); ++i) {
        const arp::canvas::PictureEntry &entry = nav.entries.at(i);
        QAction *action = m_pictureMenu->addAction(entry.name);
        action->setObjectName(QStringLiteral("menu.picture.%1").arg(entry.picId));
        action->setCheckable(true);
        action->setChecked(entry.picId == nav.current);
        action->setEnabled(entry.hasContent);
        const qint64 picId = entry.picId;
        connect(action, &QAction::triggered, this, [this, picId]() {
            showPicture(picId);
            showSld();
        });
    }
    m_pictureMenu->menuAction()->setVisible(nav.db != nullptr);
    m_pictureMenu->setEnabled(!nav.entries.isEmpty());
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
    m_pendingTool = Tool::None;
    openLogin();
}

void TaskBar::openLogin()
{
    if (m_login == nullptr) {
        m_login = new ui::LoginDialog(this);
        prepareWindow(m_login);
        connect(m_login, &ui::LoginDialog::loginRequested, this, &TaskBar::onLoginRequested);
        // 取消登录就不再接着打开组态工具。
        connect(m_login, &QDialog::rejected, this, [this]() { m_pendingTool = Tool::None; });
    }
    m_login->setUsers(m_directory->users());
    m_login->setDurationMinutes(m_loginMinutes);
    showInFront(m_login);
}

void TaskBar::onLoginRequested()
{
    if (m_login == nullptr) {
        return;
    }
    QString error;
    setLoginMinutes(m_login->durationMinutes());
    const bool ok = loginWith(m_login->userName(), m_login->password(), &error);
    m_login->clearSecret();
    if (!ok) {
        m_login->showError(error);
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
    const QString trimmed = personName.trimmed();
    const QString previousUser = m_session.isLoggedIn() ? m_session.userName() : QString();
    m_session.begin(trimmed, role);
    if (!previousUser.isEmpty() && previousUser != trimmed) {
        m_directory->recordLogout(previousUser, false);
        // 切换操作账号时关闭旧账号尚未完成的操作窗口并撤销其悬空选择（降权场景由下方 refreshSessionUi 统一处理）。
        if (manualAllowed()) {
            closeOperatorWindowsForSessionChange(tr("已切换登录用户，请由当前用户重新发起操作"));
        }
    }
    m_directory->recordLogin(trimmed);
    /* 登录有效时长到了自动注销（登录窗口右边的时长选项）。 */
    m_loginTimer->start(m_loginMinutes * 60 * 1000);
    refreshSessionUi();
    publishSession();
    if (m_pendingTool != Tool::None) {
        launchTool(m_pendingTool);
    }
    return true;
}

void TaskBar::useDatabaseUsers(arp::db::Database *db, bool allowEmptyPassword)
{
    if (db == nullptr || !db->isOpen()) {
        return;
    }
    // 换用户来源时先注销，免得沿用另一个来源核对过的身份。
    logout();
    m_directory.reset(new arp::operate::DbUserDirectory(db, allowEmptyPassword));
    m_wf->setPeople(&m_session, m_directory.get());
    /* 安全运行天数取 SYSINFOTABLE.NORMALDAYS（NS3000 任务栏右边的「安全 N 天」）。 */
    QList<DbRow> rows;
    QString error;
    if (db->queryRows(QStringLiteral("SELECT \"NORMALDAYS\" FROM \"SYSINFOTABLE\""), QList<DbParam>(), &rows, &error) &&
        !rows.isEmpty() && !rows.first().isEmpty() && !rows.first().first().isNull()) {
        m_safeLabel->setText(tr("安全 %1 天").arg(rows.first().first().text()));
        m_safeLabel->show();
    }
}

void TaskBar::logout()
{
    endSession(false);
}

void TaskBar::endSession(bool timedOut)
{
    const bool wasLoggedIn = m_session.isLoggedIn();
    const QString previousUser = m_session.userName();
    m_loginTimer->stop();
    m_session.end();
    if (wasLoggedIn && !previousUser.isEmpty()) {
        m_directory->recordLogout(previousUser, timedOut);
    }
    refreshSessionUi();
    publishSession();
}

bool TaskBar::launchStudio() { return launchTool(Tool::Studio); }

bool TaskBar::launchMaint() { return launchTool(Tool::Maint); }

bool TaskBar::maintLaunchPending() const { return m_pendingTool == Tool::Maint; }

/* 打开维护工具：没登录先弹登录框，登录成功后由 loginWith 接着打开；系统维护只给维护角色。
 * 自检只核对门槛，不真的拉起进程。配置库和登录共享通道带过去。 */
bool TaskBar::launchTool(Tool tool) {
    const bool maint = tool == Tool::Maint;
    const QString title = maint ? tr("系统维护") : tr("组态工具");
    if (!m_session.isLoggedIn()) {
        m_pendingTool = tool;
        if (!inCheck()) {
            openLogin();
        }
        return false;
    }
    m_pendingTool = Tool::None;
    if (maint && m_session.role() != ui::Role::Maintenance) {
        if (!inCheck()) {
            ui::Notice::warning(
                this, title,
                tr("%1 没有系统维护权限，请用维护用户登录。").arg(m_session.userName()));
        }
        return false;
    }
    if (inCheck()) {
        return true;
    }
    const QString program =
        maint ? toolProgramPath(QStringLiteral("arp_maint"), QStringLiteral("maint"))
              : toolProgramPath(QStringLiteral("arp_studio"), QStringLiteral("studio"));
    if (!QFileInfo::exists(program)) {
        ui::Notice::warning(this, title,
                            tr("找不到%1：%2").arg(title, QDir::toNativeSeparators(program)));
        return false;
    }
    QStringList arguments;
    if (!m_dbConfig.isEmpty()) {
        arguments << QStringLiteral("--db-config") << m_dbConfig;
    }
    if (m_publisher->channelName() != ui::defaultSessionChannelName()) {
        arguments << QStringLiteral("--session-channel") << m_publisher->channelName();
    }
    if (!QProcess::startDetached(program, arguments)) {
        ui::Notice::warning(this, title,
                            tr("无法启动%1：%2").arg(title, QDir::toNativeSeparators(program)));
        return false;
    }
    return true;
}

void TaskBar::onLaunchStudio()
{
    launchStudio();
}

QWidget *TaskBar::toolWindow(QWidget **slot, const QString &title, const std::function<QWidget *()> &create)
{
    if (*slot == nullptr) {
        *slot = create();
        (*slot)->setParent(this, standardToolWindowFlags());
        (*slot)->setWindowTitle(title);
        const QFontMetrics metrics((*slot)->font());
        (*slot)->resize(metrics.averageCharWidth() * 150, metrics.height() * 40);
        prepareWindow(*slot);
        fitAboveBar(*slot);
    }
    showInFront(*slot);
    return *slot;
}

/* 报表窗口是运行态：选报表、运行、打印、导出、存档，谁登录都改不了报表；改报表在组态工具的
 * 「报表组态」（编辑态，docs/ui/rpt-window.md 第 2 节）。 */
void TaskBar::onOpenReport()
{
    toolWindow(&m_reportWindow, tr("报表"), [this]() -> QWidget * {
        arp::report::Page *page =
            new arp::report::Page(arp::report::Page::Role::Viewer);
        page->setSettings(m_reportSettings);
        // 没有配置库连接（纯监视站）时报表页只提示没有连接，不去查库。
        if (m_reportDb != nullptr) {
            page->setDatabase(m_reportDb);
        }
        return page;
    });
}

void TaskBar::attachReportDatabase(arp::db::Database *db, QSettings *settings)
{
    delete m_reportPrinter;
    m_reportPrinter = nullptr;
    m_reportDb = db;
    m_reportSettings = settings;
    // 报表、历史查询与曲线查询窗已经打开时，一并换上新连接（收尾或断库时清成空），避免残留悬空 Database*。
    arp::report::Page *page = qobject_cast<arp::report::Page *>(m_reportWindow);
    if (page != nullptr) {
        page->setSettings(settings);
        page->setDatabase(db);
    }
    arp::history::HistoryWindow *history =
        qobject_cast<arp::history::HistoryWindow *>(m_historyWindow);
    if (history != nullptr) {
        history->setDatabase(db);
    }
    arp::trend::TrendWindow *trend = qobject_cast<arp::trend::TrendWindow *>(m_trendWindow);
    if (trend == nullptr && history != nullptr) {
        trend = qobject_cast<arp::trend::TrendWindow *>(history->trendWidget());
    }
    if (trend != nullptr) {
        trend->setDatabase(db);
    }
    if (db == nullptr || !arp::report::AutoPrinter::isEnabledOnThisMachine(settings)) {
        return;
    }
    m_reportPrinter = new arp::report::AutoPrinter(db, this);
    m_reportPrinter->setSettings(settings);
    connect(m_reportPrinter, &arp::report::AutoPrinter::reportFailed, this,
            [this](qint64, const QString &message) { m_messageLabel->setText(message); });
    m_reportPrinter->start();
}

void TaskBar::attachWf(arp::db::Database *db)
{
    if (db == nullptr) {
        m_wf->setDatabase(nullptr);
        if (m_configWatch) {
            m_configWatch.reset(new arp::operate::ConfigWatch(configTables(false)));
            markConfigLoaded();
        }
        return;
    }
    QString error;
    if (!m_wf->load(db, &error)) {
        m_messageLabel->setText(tr("五防配置没有装上：%1").arg(error));
    }
    m_wf->setPictureSignResolver(
        [this](qint64 equipId, QString *picName, qint64 *pointX, qint64 *pointY) -> bool {
            if (equipId <= 0 || m_sld == nullptr) {
                return false;
            }
            const QString file = currentPictureFileName();
            if (file.isEmpty()) {
                return false;
            }
            const QList<arp::canvas::Element> &elements =
                m_sld->document().sceneData().elements();
            for (int i = 0; i < elements.size(); ++i) {
                if (equipOfElement(elements.at(i).id) == equipId) {
                    const QPointF pos = m_sld->elementPos(elements.at(i).id);
                    if (picName != nullptr) {
                        *picName = file;
                    }
                    if (pointX != nullptr) {
                        *pointX = qRound64(pos.x());
                    }
                    if (pointY != nullptr) {
                        *pointY = qRound64(pos.y());
                    }
                    return true;
                }
            }
            return false;
        });
    if (m_controlWriter == nullptr) {
        m_controlWriter.reset(new RtdbControlWriter(&m_wf->config()));
    }
    m_wf->setWriter(m_controlWriter.get());
    if (m_configWatch && m_wf->store() != nullptr) {
        m_configWatch.reset(new arp::operate::ConfigWatch(configTables(true)));
        markConfigLoaded();
    }
}

WfService *TaskBar::wfService() const
{
    return m_wf;
}

/* 图元关联的遥控：遥控图元直接是遥控号；遥信（开关位置）取它的关联遥控。 */
qint64 TaskBar::controlOfElement(const QString &elementId, qint64 *yxId) const
{
    const arp::canvas::PointBinding *binding =
        m_sld->document().sceneData().bindingForElement(elementId);
    if (binding == nullptr) {
        return 0;
    }
    if (binding->tableKind == arp::canvas::PointTableKind::RtControl) {
        return binding->signalId;
    }
    if (binding->tableKind == arp::canvas::PointTableKind::RtDigital) {
        if (yxId != nullptr) {
            *yxId = binding->signalId;
        }
        return m_wf->controlOfDigital(binding->signalId);
    }
    return 0;
}

qint64 TaskBar::equipOfElement(const QString &elementId) const
{
    const QList<arp::canvas::Element> &elements = m_sld->document().sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        if (elements.at(i).id == elementId && elements.at(i).equipId > 0) {
            return elements.at(i).equipId;
        }
    }
    qint64 yx = 0;
    controlOfElement(elementId, &yx);
    return yx > 0 ? m_wf->config().equipOfDigital(yx) : 0;
}

/* 主接线图右键：有遥控的图元加「遥控…」，五防配置里有的设备加「加入操作票」的分、合。 */
void TaskBar::addWfActions(QMenu *menu, const QString &elementId)
{
    const qint64 control = controlOfElement(elementId, nullptr);
    const qint64 equip = equipOfElement(elementId);
    const bool ticketable = equip > 0 && m_wf->config().findEquip(equip) != nullptr;
    if (control <= 0 && !ticketable) {
        return;
    }
    // 模拟预演态：图上是模拟位置，遥控、挂牌、摘牌都不能点，菜单顶上写明原因（封锁那一段
    // 已经写过的不再重复）。
    const bool simulating = m_sld->simulating();
    if (simulating && menu->findChild<QAction *>(QStringLiteral("sld.simulationHint")) == nullptr) {
        QAction *hint = new QAction(SldView::simulationBlockedText(), menu);
        hint->setObjectName(QStringLiteral("sld.simulationHint"));
        hint->setEnabled(false);
        QAction *first = menu->actions().isEmpty() ? nullptr : menu->actions().first();
        menu->insertAction(first, hint);
        if (first != nullptr) {
            menu->insertSeparator(first);
        }
    }
    // 挂牌、摘牌放在遥控之前：先看清设备上有没有牌再遥控。
    addSignActions(menu, elementId, equip);
    if (!menu->actions().isEmpty()) {
        menu->addSeparator();
    }
    if (control > 0) {
        QAction *item = menu->addAction(tr("遥控…"));
        item->setObjectName(QStringLiteral("wf.control"));
        // 画面属性里没勾「遥控允许」的画面不能从这里遥控。
        const bool pictureAllows = m_sld->document().sceneData().props().allowControl;
        item->setEnabled(manualAllowed() && pictureAllows && !simulating);
        if (simulating) {
            item->setToolTip(SldView::simulationBlockedText());
        } else if (!pictureAllows) {
            item->setToolTip(tr("本画面不允许遥控"));
        }
        connect(item, &QAction::triggered, this, [this, elementId]() { openControl(elementId); });
    }
    if (ticketable) {
        QMenu *ticket = menu->addMenu(tr("加入操作票"));
        ticket->setObjectName(QStringLiteral("wf.ticket"));
        ticket->setEnabled(manualAllowed());
        const qint64 opers[] = {arp::wf::kOperTypeOpen, arp::wf::kOperTypeClose};
        for (qint64 oper : opers) {
            QAction *item =
                ticket->addAction(oper == arp::wf::kOperTypeOpen ? tr("拉开") : tr("合上"));
            connect(item, &QAction::triggered, this, [this, equip, oper]() {
                QString error;
                if (!openTickets()->addOperation(equip, oper, &error)) {
                    m_messageLabel->setText(error);
                }
            });
        }
    }
}

/* 绑了设备的图元：「挂牌…」「摘牌…」，要值班员或维护登录；设备上没有在挂牌时「摘牌…」不能点。 */
void TaskBar::addSignActions(QMenu *menu, const QString &elementId, qint64 equip) {
    if (equip <= 0 || m_wf->config().findEquip(equip) == nullptr) {
        return;
    }
    if (!menu->actions().isEmpty()) {
        menu->addSeparator();
    }
    // 模拟预演态下不挂摘牌：牌是真实的闭锁，不能按模拟断面挂摘。
    const bool usable = manualAllowed() && m_wf->signStore() != nullptr && !m_sld->simulating();
    const int count = equipSigns(m_wf->config(), equip).size();
    QAction *place = menu->addAction(tr("挂牌…"));
    place->setObjectName(QStringLiteral("wf.placeSign"));
    place->setEnabled(usable);
    connect(place, &QAction::triggered, this, [this, elementId]() { openPlaceSign(elementId); });
    QAction *remove =
        menu->addAction(count > 0 ? tr("摘牌…（在挂 %1 块）").arg(count) : tr("摘牌…"));
    remove->setObjectName(QStringLiteral("wf.removeSign"));
    remove->setEnabled(usable && count > 0);
    connect(remove, &QAction::triggered, this, [this, elementId]() { openRemoveSign(elementId); });
}

QString TaskBar::currentPictureFileName() const {
    const PictureNavigator &nav = *m_pictureNav;
    for (int i = 0; i < nav.entries.size(); ++i) {
        if (nav.entries.at(i).picId == nav.current) {
            return nav.entries.at(i).fileName;
        }
    }
    return QString();
}

bool TaskBar::blockedBySimulation() {
    if (!m_sld->simulating()) {
        return false;
    }
    m_messageLabel->setText(SldView::simulationBlockedText());
    return true;
}

PlaceSignDialog *TaskBar::openPlaceSign(const QString &elementId) {
    const qint64 equip = equipOfElement(elementId);
    if (blockedBySimulation() || equip <= 0 || !manualAllowed() || m_wf->signStore() == nullptr) {
        return nullptr;
    }
    PlaceSignDialog *dialog = new PlaceSignDialog(m_wf, equip, currentPictureFileName(),
                                                  m_sld->elementPos(elementId), m_sld);
    dialog->setAttribute(Qt::WA_DeleteOnClose, true);
    connect(dialog, &PlaceSignDialog::signPlaced, this,
            [this, dialog](qint64, qint64) { m_messageLabel->setText(dialog->message()); });
    prepareWindow(dialog);
    dialog->open();
    return dialog;
}

RemoveSignDialog *TaskBar::openRemoveSign(const QString &elementId) {
    const qint64 equip = equipOfElement(elementId);
    if (blockedBySimulation() || equip <= 0 || !manualAllowed() || m_wf->signStore() == nullptr) {
        return nullptr;
    }
    RemoveSignDialog *dialog = new RemoveSignDialog(m_wf, equip, m_sld);
    dialog->setAttribute(Qt::WA_DeleteOnClose, true);
    connect(dialog, &RemoveSignDialog::signRemoved, this,
            [this, dialog](qint64, qint64, int) { m_messageLabel->setText(dialog->message()); });
    prepareWindow(dialog);
    dialog->open();
    return dialog;
}

void TaskBar::refreshSignBadges() { m_sld->setEquipSigns(signInfoByEquip(m_wf->config())); }

bool TaskBar::openControl(const QString &elementId)
{
    if (!manualAllowed()) {
        return false;
    }
    qint64 yx = 0;
    ControlTarget target;
    target.CTRLSIGNALID = controlOfElement(elementId, &yx);
    if (blockedBySimulation() || target.CTRLSIGNALID <= 0 ||
        !m_sld->document().sceneData().props().allowControl) {
        return false;
    }
    target.YXID = yx;
    target.EQUIPID = equipOfElement(elementId);
    ControlDialog *dialog = new ControlDialog(m_wf, target, m_sld);
    dialog->setAttribute(Qt::WA_DeleteOnClose, true);
    prepareWindow(dialog);
    dialog->open();
    return true;
}

void TaskBar::onOpenTickets()
{
    openTickets();
}

TicketWindow *TaskBar::openTickets()
{
    return static_cast<TicketWindow *>(
        toolWindow(&m_ticketWindow, tr("操作票"), [this]() -> QWidget * {
            TicketWindow *window = new TicketWindow(m_wf);
            window->setSimulationHoldMs(simulationHoldMs());
            // 模拟预演联动主接线图（sld-runtime 第 8.4 节）：预演时叠加模拟位置和提示条，票窗让出
            // 主接线图；终态按设的时长保留（提示条倒数），值班员点「恢复实时断面」或到时恢复。
            connect(window, &TicketWindow::rehearsalSimulationStarted, m_sld,
                    [this](qint64, const QString &name) {
                        m_sld->beginSimulation(name);
                        yieldTicketWindow();
                    });
            connect(window, &TicketWindow::rehearsalPositionSimulated, m_sld,
                    &SldView::setSimulatedPosition);
            connect(window, &TicketWindow::rehearsalSignsSimulated, m_sld,
                    [this](const QList<arp::HISSIGNDATA> &signs) {
                        m_sld->setSimulatedEquipSigns(signInfoByEquip(m_wf->config(), signs));
                    });
            connect(window, &TicketWindow::rehearsalSimulationHolding, m_sld,
                    [this](qint64, int holdMs, const QString &result) {
                        m_sld->setSimulationHold(holdMs, result);
                    });
            connect(window, &TicketWindow::rehearsalFailedAt, m_sld,
                    [this](qint64 YXID) { m_sld->locatePoint(true, YXID); });
            connect(window, &TicketWindow::rehearsalFailedAtEquip, m_sld,
                    [this](qint64 EQUIPID) { m_sld->locateEquip(EQUIPID); });
            connect(window, &TicketWindow::rehearsalSimulationFinished, m_sld,
                    [this](qint64) { m_sld->endSimulation(); });
            connect(window, &TicketWindow::diagramViewRequested, this,
                    [this]() { yieldTicketWindow(); });
            return window;
        }));
}

/* 预演时票窗让出主接线图：收到任务栏上（不关窗，模拟预演照样留着），主接线图到前面。自检、截图
 * 不动窗口。 */
void TaskBar::yieldTicketWindow() {
    if (m_ticketWindow == nullptr || inCheck() ||
        QApplication::instance()->property("arp.client.snap").toBool() ||
        !m_ticketWindow->isVisible()) {
        return;
    }
    m_ticketWindow->showMinimized();
    showInFront(m_sld);
}

/* 提示条上点了「恢复实时断面」：结束预演，把收起的票窗拿回来看结论。 */
void TaskBar::onSimulationExit() {
    TicketWindow *window = static_cast<TicketWindow *>(m_ticketWindow);
    if (window == nullptr) {
        return;
    }
    window->endSimulation();
    if (window->isMinimized()) {
        showInFront(window);
    }
}

/* 模拟预演终态保留多久：conf/sld_view.ini 的 simulation/holdSeconds，缺省 30 秒，0 马上恢复，
 * 负数一直留到手动恢复。自检、截图不读本机设置。 */
int TaskBar::simulationHoldMs() const {
    const int fallback = 30000;
    if (m_pictureNav->settingsPath.isEmpty() || !QFileInfo::exists(m_pictureNav->settingsPath)) {
        return fallback;
    }
    QSettings ini(m_pictureNav->settingsPath, QSettings::IniFormat);
    ini.setIniCodec("UTF-8");
    bool ok = false;
    const int seconds = ini.value(QStringLiteral("simulation/holdSeconds")).toInt(&ok);
    if (!ok) {
        return fallback;
    }
    return seconds < 0 ? -1 : qMin(seconds, 3600) * 1000;
}

/* 历史查询与曲线查询合并为同一窗口（「采样值」「事件」「曲线查询」三页签）：
 * 历史采样值、事件与曲线在同一窗口内互转，不再弹出两套割裂窗口。 */
arp::history::HistoryWindow *TaskBar::openHistory()
{
    return static_cast<arp::history::HistoryWindow *>(
        toolWindow(&m_historyWindow, tr("历史与曲线查询"), [this]() -> QWidget * {
            arp::history::HistoryWindow *window = new arp::history::HistoryWindow;
            window->setDatabase(m_reportDb);
            window->samplePage()->setCurveAvailable(true);
            arp::trend::TrendWindow *trend = new arp::trend::TrendWindow(window);
            trend->setDatabase(m_reportDb);
            trend->setLiveSource(m_source);
            // 换过的曲线颜色记在本机的 conf/trend.ini（同报文监视页的做法）；自检、截图不写。
            const bool offline =
                inCheck() || QApplication::instance()->property("arp.client.snap").toBool();
            if (!offline) {
                const QDir bin(QCoreApplication::applicationDirPath());
                trend->setSettings(new QSettings(
                    QDir::cleanPath(bin.absoluteFilePath(QStringLiteral("../conf/trend.ini"))),
                    QSettings::IniFormat, trend));
            }
            window->setTrendWidget(trend);
            m_trendWindow = trend;
            connect(window, &arp::history::HistoryWindow::locateRequested, this,
                    &TaskBar::locateFromHistory);
            connect(window, &arp::history::HistoryWindow::curveRequested, this,
                    [this](const QList<qint64> &ids, const QDateTime &from, const QDateTime &to,
                           int granularity) {
                        openTrend()->showCurves(ids, from, to, granularity);
                    });
            connect(trend, &arp::trend::TrendWindow::dataRequested, this,
                    [this](const QList<qint64> &ids, const QDateTime &from, const QDateTime &to,
                           int granularity) {
                        openHistory()->showSamples(
                            ids, from, to, static_cast<arp::history::Granularity>(granularity));
                    });
            return window;
        }));
}

/* 打开合并后的「历史与曲线查询」窗口并直接切到「曲线查询」页签。 */
arp::trend::TrendWindow *TaskBar::openTrend()
{
    arp::history::HistoryWindow *history = openHistory();
    history->showTrendTab();
    return static_cast<arp::trend::TrendWindow *>(m_trendWindow);
}

/* 主接线图上遥测图元的右键「曲线」：这个遥测点当天的曲线。 */
void TaskBar::addCurveAction(QMenu *menu, const QString &elementId)
{
    arp::canvas::ElementBinding binding;
    if (m_refresher == nullptr || !m_refresher->bindingOf(elementId, &binding) ||
        binding.kind != arp::canvas::RuntimeKind::Telemetry || binding.analogPointId <= 0) {
        return;
    }
    QAction *curve = menu->addAction(ui::Icons::icon(ui::IconKind::Diagram), tr("曲线"));
    curve->setObjectName(QStringLiteral("sld.curve"));
    const qint64 pointId = binding.analogPointId;
    connect(curve, &QAction::triggered, this, [this, pointId]() {
        QString error;
        if (!openTrend()->showSignal(arp::history::kSigTypeAnalog, pointId, &error)) {
            m_messageLabel->setText(error);
        }
    });
}

void TaskBar::openHistoryFor(AlarmCategory category)
{
    QList<arp::history::EventCategory> categories;
    arp::history::EventLevel level = arp::history::EventLevel::Any;
    historyFilterFor(category, &categories, &level);
    openHistory()->showEvents(categories, level);
}

void TaskBar::locateFromHistory(int pointKind, qint64 pointId)
{
    QString element = locateInPicture(pointKind, pointId);
    if (element.isEmpty()) {
        // 当前画面没有：到别的画面里找，找到就切过去（记进「返回」）再框。
        const qint64 picId = pictureUsingPoint(pointKind, pointId);
        QString error;
        if (picId != 0 && switchPicture(picId, true, &error)) {
            element = locateInPicture(pointKind, pointId);
        }
    }
    if (element.isEmpty()) {
        openHistory()->eventPage()->showNotice(tr("没有画面用到这个点"));
        return;
    }
    onShowSld();
}

QString TaskBar::locateInPicture(int pointKind, qint64 pointId)
{
    const bool digital = pointKind == static_cast<int>(arp::history::PointKind::Digital);
    const bool analog = pointKind == static_cast<int>(arp::history::PointKind::Analog);
    if (pointKind == static_cast<int>(arp::history::PointKind::Control)) {
        // 操作记录的 CTRLSIGID 是遥控号：先找遥控、遥调按钮，再找这个遥控关联的位置遥信的开关、刀闸。
        QString element = m_sld->locateControl(pointId);
        const qint64 yx = linkedDigitalOf(m_pictureNav->catalog, pointId);
        if (element.isEmpty() && yx > 0) {
            element = m_sld->locatePoint(true, yx);
        }
        return element;
    }
    return digital || analog ? m_sld->locatePoint(digital, pointId) : QString();
}

qint64 TaskBar::pictureUsingPoint(int pointKind, qint64 pointId) const
{
    const PictureNavigator &nav = *m_pictureNav;
    if (nav.db == nullptr || pointId <= 0) {
        return 0;
    }
    for (int i = 0; i < nav.entries.size(); ++i) {
        const arp::canvas::PictureEntry &entry = nav.entries.at(i);
        if (!entry.hasContent || entry.picId == nav.current) {
            continue;
        }
        arp::canvas::Document document;
        arp::canvas::PictureEntry loaded;
        QString error;
        if (arp::canvas::loadPicture(*nav.db, entry.picId, &document, &loaded, &error) &&
            sceneUsesPoint(document.sceneData(), nav.catalog, pointKind, pointId)) {
            return entry.picId;
        }
    }
    return 0;
}

/* 报文来自本机前置进程的监视通道，通道名随实时库实例名；没给 --instance 时页面写明没有来源。
 * 组态里的端口从配置库读，端口树照组态树分节点、板卡（读不到时只列有报文的口，端口列写「端口
 * 编号」）；过滤条件和显示的列记在本机
 * conf/proto_monitor.ini，自检和截图时不记。 */
void TaskBar::onOpenProtocol()
{
    toolWindow(&m_protocolWindow, tr("报文监视"), [this]() -> QWidget * {
        arp::proto_page::ProtoMonitorPage *page = new arp::proto_page::ProtoMonitorPage;
        std::unique_ptr<arp::proto_page::PortTable> ports(new arp::proto_page::PortTable);
        QString error;
        if (m_reportDb != nullptr && loadPortNames(m_reportDb, ports.get(), &error)) {
            page->setPortDirectory(
                std::unique_ptr<arp::proto_page::PortDirectory>(ports.release()));
        }
        const bool offline =
            inCheck() || QApplication::instance()->property("arp.client.snap").toBool();
        if (!offline) {
            const QDir bin(QCoreApplication::applicationDirPath());
            const QString path =
                QDir::cleanPath(bin.absoluteFilePath(QStringLiteral("../conf/proto_monitor.ini")));
            page->setSettings(new QSettings(path, QSettings::IniFormat, page));
        }
        page->attachLive(m_instance.isEmpty() ? QString()
                                              : arp::proto_debug::monitorChannelName(m_instance));
        return page;
    });
}

void TaskBar::onExit()
{
    // 后台进程是任务栏守护的：退出系统就逆序停掉它们，所以先确认。
    if (m_guard->isGuarding()
        && !ui::Notice::confirm(this, tr("退出系统"), tr("退出后，本机的后台进程会全部停止。确定退出系统？"))) {
        return;
    }
    logout();
    m_guard->stop();
    QApplication::closeAllWindows();
    QApplication::quit();
}

/* 时钟的写法同 NS3000 任务栏：年取两位，黑底绿字。 */
void TaskBar::onClockTick()
{
    m_clockLabel->setText(QDateTime::currentDateTime().toString(QStringLiteral("yy-MM-dd HH:mm:ss")));
}

void TaskBar::onOpenRealtime()
{
    openRealtime();
}

void TaskBar::onOpenPointCheck()
{
    openPointCheck();
}

bool TaskBar::openRealtime()
{
    if (m_realtime == nullptr) {
        m_realtime = new arp::realtime::Window(this);
        m_realtime->setObjectName(QStringLiteral("realtime.window"));
        m_realtime->page()->setPointCheckVisible(false);
        m_realtime->page()->setManualSetEnabled(false);
        m_realtime->page()->setManualPort(m_manualPort.get());
        /* 有配置库时点表目录从库里装，实时值读本机实时库断面（与主接线图同一个附着）；
         * 没有配置库时窗口里是样例数据。装不进来时窗口状态栏写明；库给的原文带表名，不上界面。 */
        if (m_db != nullptr && m_db->isOpen()) {
            m_realtime->page()->loadCatalog(m_db, nullptr);
            m_realtime->page()->setLiveSource(m_instance.isEmpty() ? nullptr : &m_live);
        }
        m_realtime->setWindowFlags(standardToolWindowFlags());
        prepareWindow(m_realtime);
        fitAboveBar(m_realtime);
    } else if (m_realtimeStale && m_db != nullptr && m_db->isOpen()) {
        // 藏着的时候配置改过：显示前补读一次点表目录。
        m_realtime->page()->loadCatalog(m_db, nullptr);
    }
    m_realtimeStale = false;
    showInFront(m_realtime);
    return true;
}

/* 「调试工具 → 调试对点」：对点属于调试阶段功能，不对普通值班用户开放，须以维护身份登录后使用。 */
bool TaskBar::openPointCheck()
{
    if (m_session.role() != arp::ui::Role::Maintenance) {
        const QString msg = tr("对点属于调试阶段功能，请先使用维护账户登录");
        m_messageLabel->setText(msg);
        if (!inCheck()) {
            ui::Notice::information(this, tr("调试对点"), msg);
            openLogin();
        }
        return false;
    }
    if (m_pointCheckWindow == nullptr) {
        m_pointCheckWindow = new arp::realtime::Window(this);
        m_pointCheckWindow->setObjectName(QStringLiteral("pointcheck.window"));
        m_pointCheckWindow->setWindowTitle(tr("调试对点"));
        m_pointCheckWindow->page()->setPointCheckVisible(true);
        m_pointCheckWindow->page()->setManualSetEnabled(true);
        m_pointCheckWindow->page()->setManualPort(m_manualPort.get());
        m_pointCheckWindow->page()->setDebugControlPort(m_debugControlPort.get());
        if (m_db != nullptr && m_db->isOpen()) {
            m_pointCheckWindow->page()->loadCatalog(m_db, nullptr);
            m_pointCheckWindow->page()->setLiveSource(m_instance.isEmpty() ? nullptr : &m_live);
        }
        m_pointCheckWindow->setWindowFlags(standardToolWindowFlags());
        prepareWindow(m_pointCheckWindow);
        fitAboveBar(m_pointCheckWindow);
    } else if (m_pointCheckStale && m_db != nullptr && m_db->isOpen()) {
        m_pointCheckWindow->page()->loadCatalog(m_db, nullptr);
    }
    m_pointCheckStale = false;
    m_pointCheckWindow->page()->setCurrentTab(m_pointCheckWindow->page()->tableTabCount());
    showInFront(m_pointCheckWindow);
    return true;
}

void TaskBar::attachLive(const QString &instanceName, const arp::canvas::RuntimeCatalog &catalog)
{
    m_instance = instanceName;
    // 声音进程与实时库同一个实例名（arp_soundplay --instance）。
    if (m_soundChannel != nullptr) {
        m_soundChannel->setInstance(instanceName);
    }
    QString error;
    /* 附着失败时主接线图显示断链，刷新器每 2 s 重试。 */
    m_live.attach(instanceName, &error);
    attachSource(&m_live, catalog);
    // 五防看同一个实时库的断面；遥控命令也写进它的命令队列。
    m_wfLive.reset(new arp::wf::RtdbStateView(&arp::rtdb::RtdbMng::instance()));
    m_wf->setLiveView(m_wfLive.get());
    // 遥控结论读 scada 写进实时库结果队列的（只读游标，不影响 scada 出队）。
    m_controlResults.reset(new RtdbResultSource());
    m_wf->setResults(m_controlResults.get());
    m_refresher->setReattach([this]() {
        QString retryError;
        return m_live.attach(m_instance, &retryError);
    });
}

void TaskBar::attachSource(arp::realtime::LiveDataSource *source, const arp::canvas::RuntimeCatalog &catalog)
{
    m_source = source;
    // 曲线查询已经开着时换上新的断面（它的实时滚动与主接线图用同一份）。
    arp::trend::TrendWindow *trend = qobject_cast<arp::trend::TrendWindow *>(m_trendWindow);
    if (trend != nullptr) {
        trend->setLiveSource(source);
    }
    m_refresher = new arp::canvas::SldRefresher(this);
    m_refresher->setSource(source);
    m_refresher->setBindings(arp::canvas::compileBindings(m_sld->document().sceneData(), catalog));
    m_sld->setPointNames(catalog);
    m_sld->setRefresher(m_refresher);
    connect(m_refresher, &arp::canvas::SldRefresher::stateChanged, m_sld, &SldView::applyDisplayState);
    connect(m_refresher, &arp::canvas::SldRefresher::chartSampled, m_sld,
            &SldView::applyChartSeries);
    connect(m_refresher, &arp::canvas::SldRefresher::flashPhaseChanged, m_sld, &SldView::setFlashPhase);
    connect(m_refresher, &arp::canvas::SldRefresher::connectionChanged, m_sld, &SldView::setConnected);
    connect(m_refresher, &arp::canvas::SldRefresher::interruptionChanged, m_sld,
            &SldView::setInterruption);
    connect(m_sld, SIGNAL(elementClicked(QString)), this, SLOT(onSwitchClicked(QString)));
    m_refresher->start();
}

void TaskBar::attachAlarmFeed(arp::db::Database *db, const arp::canvas::RuntimeCatalog &catalog, int periodMs)
{
    if (db == nullptr || !db->isOpen() || m_alarmFeed) {
        return;
    }
    m_db = db;
    // 接入真实配置库告警流前清掉离线的合成样例，只显示库里的真实厂站事件。
    m_alarms->model()->clear();
    m_alarmFeed.reset(new DbAlarmFeed(db, catalog.alarmSignalTypeByYx, &m_live));
    m_alarmTimer = new QTimer(this);
    m_alarmTimer->setInterval(periodMs);
    connect(m_alarmTimer, &QTimer::timeout, this, &TaskBar::onAlarmPoll);
    connect(m_alarms, SIGNAL(ackRequested(QList<qint64>)), this, SLOT(onAlarmAckRequested(QList<qint64>)));
    m_alarms->setAckHandler(
        [this](const QList<qint64> &ids, QString *error) { return acknowledgeAlarms(ids, error); });
    m_alarmTimer->start();
    onAlarmPoll();
}

void TaskBar::attachOperationLog(arp::db::Database *db)
{
    m_manualPort->setDatabase(db);
}

void TaskBar::onAlarmPoll()
{
    if (!m_alarmFeed) {
        return;
    }
    deliverAlarms(m_alarmFeed->poll());
}

void TaskBar::deliverAlarms(const QList<AlarmEvent> &events) {
    if (events.isEmpty()) {
        return;
    }
    m_alarms->model()->addEvents(events);
    m_sound->eventsArrived(events);
    const AlarmEvent &last = events.last();
    m_messageLabel->setText(tr("%1  %2 %3 %4")
                                .arg(last.time.toString(QStringLiteral("MM-dd HH:mm:ss")),
                                     last.siteName, last.bayName, last.text)
                                .simplified());
    refreshAlarmChrome();
}

void TaskBar::onAlarmAckRequested(const QList<qint64> &eventIds)
{
    Q_UNUSED(eventIds);
    refreshAlarmChrome();
}

/* 全站清闪（只要遥信）、全站总复归（全部）：与告警窗的确认同一条路，要登录，写成了的才标为已确认。 */
void TaskBar::acknowledgeAll(bool signalsOnly)
{
    QString error;
    const QList<qint64> done = acknowledgeAlarms(m_alarms->model()->unackedIds(signalsOnly), &error);
    m_alarms->model()->ackIds(done);
    onAlarmAckRequested(done);
}

bool TaskBar::ackAllowed(QString *why)
{
    if (manualAllowed()) {
        return true;
    }
    *why = tr("确认告警要先用值班员或维护用户登录");
    m_messageLabel->setText(*why);
    if (!inCheck()) {
        ui::Notice::warning(m_alarms != nullptr ? static_cast<QWidget *>(m_alarms) : this, tr("确认告警"), *why);
    }
    return false;
}

/* 告警窗的确认：要值班员或维护登录，确认人写登录的用户。COS 写进确认队列，写成了才算确认；
 * 其它表的确认只改告警模型（见 client/README.md）。没写成的照样是未确认，原因写进信息区。 */
QList<qint64> TaskBar::acknowledgeAlarms(const QList<qint64> &ids, QString *error)
{
    QList<qint64> done;
    if (!ackAllowed(error)) {
        return done;
    }
    const QString person = m_session.userName();
    int failed = 0;
    for (int i = 0; i < ids.size(); ++i) {
        if (m_alarmFeed && m_alarmFeed->isCos(ids.at(i))) {
            if (m_alarmFeed->acknowledgeCos(ids.at(i), person)) {
                done.append(ids.at(i));
            } else {
                ++failed;
            }
        } else {
            done.append(ids.at(i));
        }
    }
    if (failed > 0) {
        *error = tr("%1 条变位确认没有写进实时库（实时库未连接或确认队列满），这几条仍是未确认").arg(failed);
        m_messageLabel->setText(*error);
    }
    return done;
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
    QString why;
    if (!ackAllowed(&why)) {
        return false;
    }
    const QString person = m_session.userName();
    if (!m_refresher->confirmChange(elementId, person)) {
        return false;
    }
    /* 告警窗里这个图元的合位、分位点的变位告警一并确认，闪烁和响声随之停下。 */
    arp::canvas::ElementBinding binding;
    if (m_refresher->bindingOf(elementId, &binding)) {
        QList<qint64> points;
        points << binding.closedPointId;
        if (binding.doublePoint && binding.openPointId > 0) {
            points << binding.openPointId;
        }
        m_alarms->model()->ackSignals(points);
    }
    return true;
}

int TaskBar::clearPictureFlash() {
    if (m_refresher == nullptr) {
        return 0;
    }
    int confirmed = 0;
    const QList<arp::canvas::Element> &elements = m_sld->document().sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        if (m_refresher->stateOf(elements.at(i).id).unconfirmed &&
            confirmSwitch(elements.at(i).id)) {
            ++confirmed;
        }
    }
    return confirmed;
}

bool TaskBar::runSystemFunction(int function) {
    switch (static_cast<arp::canvas::SystemFunction>(function)) {
        case arp::canvas::SystemFunction::Silence:
            if (m_sound != nullptr) {
                m_sound->silence();
            }
            return m_sound != nullptr;
        case arp::canvas::SystemFunction::AccidentSoundTest:
        case arp::canvas::SystemFunction::AlarmSoundTest:
            if (m_sound != nullptr) {
                const bool accident = static_cast<arp::canvas::SystemFunction>(function) ==
                                      arp::canvas::SystemFunction::AccidentSoundTest;
                m_sound->testSound(accident ? SoundLevel::Accident : SoundLevel::Forecast);
            }
            return m_sound != nullptr;
        case arp::canvas::SystemFunction::PictureClearFlash:
            clearPictureFlash();
            return true;
        case arp::canvas::SystemFunction::StationClearFlash:
            // 全站的遥信变位告警确认时，COS 写确认队列，各画面上的变位随之确认（闪烁停下）。
            clearPictureFlash();
            acknowledgeAll(true);
            return true;
        case arp::canvas::SystemFunction::StationReset:
            clearPictureFlash();
            acknowledgeAll(false);
            if (m_sound != nullptr) {
                m_sound->silence();
            }
            return true;
        case arp::canvas::SystemFunction::SystemTime:
        case arp::canvas::SystemFunction::ControlNature:
            break;
    }
    return false;
}

void TaskBar::onSwitchClicked(const QString &elementId)
{
    if (m_refresher == nullptr || elementId.isEmpty() || !m_refresher->stateOf(elementId).unconfirmed) {
        return;
    }
    // 先看能不能确认（要登录），免得问完「确认变位？」再说没登录。
    QString why;
    if (!ackAllowed(&why)) {
        return;
    }
    /* 自检时不弹框，直接确认（与其它弹框的处理一致）。 */
    if (!inCheck()) {
        QString label = elementId;
        const QList<arp::canvas::Element> &elements = m_sld->document().sceneData().elements();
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

bool TaskBar::manualAllowed() const {
    return m_session.isLoggedIn() &&
           (m_session.role() == ui::Role::Operator || m_session.role() == ui::Role::Maintenance);
}

void TaskBar::setManualReasonLookup(
    const std::function<QString(int pointType, qint64 pointId)> &lookup) {
    m_manualReason = lookup;
}

/* 右键菜单选的封锁操作：先问一声再下发（自检不弹框）；写设备名、点名、点号、当前值，缺省按钮是取消。 */
void TaskBar::onManualRequested(const QString &elementId, int action, double value) {
    if (!inCheck() && action != 1 && action != 2) {
        QList<ManualTarget> targets;
        QString why;
        if (manualAllowed() && manualTargetsOf(elementId, value, &targets, &why) &&
            !ui::Notice::confirmAction(m_sld, tr("封锁操作"),
                                       manualConfirmText(elementId, action, targets),
                                       manualActionText(action))) {
            return;
        }
    }
    QString error;
    if (!requestManual(elementId, action, value, &error) && !inCheck()) {
        ui::Notice::warning(m_sld, tr("封锁操作"), error);
    }
}

bool TaskBar::requestManual(const QString &elementId, int action, double value, QString *error) {
    if (action == 1 || action == 2) {
        *error = tr("正常运行态不支持人工置数，请在「调试工具 → 调试对点」中操作");
        m_messageLabel->setText(*error);
        return false;
    }
    if (m_sld->simulating()) {
        *error = SldView::simulationBlockedText();
        m_messageLabel->setText(*error);
        return false;
    }
    if (!manualAllowed()) {
        *error = tr("封锁要先用值班员或维护用户登录");
        m_messageLabel->setText(*error);
        return false;
    }
    QList<ManualTarget> targets;
    if (!manualTargetsOf(elementId, value, &targets, error)) {
        return false;
    }
    const QString person = m_session.userName();
    const int expected = action == 3 ? 2 : 0;
    const QString what = manualActionText(action);
    for (int i = 0; i < targets.size(); ++i) {
        arp::realtime::ManualRequest request;
        request.action = action;
        request.pointType = targets.at(i).type;
        request.pointId = targets.at(i).id;
        request.value = targets.at(i).value;
        request.person = person;
        if (!m_source->requestManual(request, error)) {
            m_messageLabel->setText(tr("%1没有执行：%2").arg(what, *error));
            return false;
        }
    }
    const QString device = m_sld != nullptr ? m_sld->describe(elementId).name : QString();
    m_messageLabel->setText(tr("已下发%1：%2").arg(what, device.isEmpty() ? elementId : device));
    for (int i = 0; i < targets.size(); ++i) {
        verifyManual(targets.at(i).type, targets.at(i).id, expected, what);
    }
    return true;
}

bool TaskBar::manualTargetsOf(const QString &elementId, double value,
                              QList<ManualTarget> *targets, QString *error) const {
    arp::canvas::ElementBinding binding;
    if (m_refresher == nullptr || m_source == nullptr ||
        !m_refresher->bindingOf(elementId, &binding)) {
        *error = tr("这个图元没有关联实时数据");
        return false;
    }
    targets->clear();
    if (binding.kind == arp::canvas::RuntimeKind::Telemetry) {
        targets->append(ManualTarget{1, binding.analogPointId, value});
    } else if (binding.kind == arp::canvas::RuntimeKind::Switch ||
               binding.kind == arp::canvas::RuntimeKind::Indicator) {
        targets->append(ManualTarget{2, binding.closedPointId, value});
        if (binding.doublePoint && binding.openPointId > 0) {
            targets->append(ManualTarget{2, binding.openPointId, value});
        }
    }
    if (targets->isEmpty()) {
        *error = tr("这个图元没有关联实时数据");
        return false;
    }
    return true;
}

QString TaskBar::manualActionText(int action) const {
    return action == 3 ? tr("封锁") : tr("解除封锁");
}

QString TaskBar::manualConfirmText(const QString &elementId, int action,
                                   const QList<ManualTarget> &targets) const {
    const arp::canvas::ElementInfo info = m_sld->describe(elementId);
    QStringList lines;
    lines << tr("设备：%1").arg(info.name.isEmpty() ? elementId : info.name);
    const auto number = [](double value) { return QString::number(value, 'g', 10); };
    for (int i = 0; i < targets.size(); ++i) {
        const ManualTarget &target = targets.at(i);
        // 信息卡的信号行与下发的点同序：遥测一行；开关先合位（或位置）、再分位。
        const bool named = i < info.lines.size() && !info.lines.at(i).name.isEmpty();
        const QString name = named ? info.lines.at(i).name : (target.type == 1 ? tr("遥测") : tr("遥信"));
        arp::realtime::LivePoint point;
        const bool read = m_source != nullptr && (target.type == 1 ? m_source->analog(target.id, &point)
                                                                  : m_source->digital(target.id, &point));
        const QString now = read ? number(point.value) : tr("读不到");
        lines << tr("%1（点号 %2）：当前 %3").arg(name).arg(target.id).arg(now);
    }
    if (action == 3) {
        lines << tr("封锁后这个点的值不再随现场刷新，直到解除封锁。");
    }
    return lines.join(QLatin1Char('\n'));
}

/* 下发后等 scada 执行（约 3 s，自检里立即核对）：断面的人工状态不是预期的，就把原因写进信息区。 */
void TaskBar::verifyManual(int pointType, qint64 pointId, int expected, const QString &what) {
    const auto check = [this, pointType, pointId, expected, what]() {
        if (m_source == nullptr || m_source->manualState(pointType, pointId) == expected) {
            return;
        }
        QString reason = m_manualReason ? m_manualReason(pointType, pointId) : QString();
        if (reason.isEmpty()) {
            reason = tr("断面上没有变化，请看告警窗的操作记录");
        }
        m_messageLabel->setText(tr("%1没有执行：%2").arg(what, reason));
    };
    if (inCheck()) {
        check();
    } else {
        QTimer::singleShot(3000, this, check);
    }
}

/* 被拒的原因：scada 每条人工命令都写一行操作记录，CTRLTYPE 是 100 加点表类型。 */
QString TaskBar::manualReasonFromLog(int pointType, qint64 pointId) const {
    if (m_db == nullptr || !m_db->isOpen()) {
        return QString();
    }
    QList<DbRow> rows;
    QString error;
    const QList<DbParam> params = QList<DbParam>() << DbParam::integerParam(pointId)
                                                   << DbParam::integerParam(100 + pointType);
    if (!m_db->queryRows(QStringLiteral("SELECT \"OPERATIONRESULT\" FROM \"HTOPERATIONLOG\" "
                                        "WHERE \"CTRLSIGID\" = ? AND \"CTRLTYPE\" = ? "
                                        "ORDER BY \"LOCALID\" DESC"),
                         params, &rows, &error) ||
        rows.isEmpty() || rows.first().isEmpty()) {
        return QString();
    }
    return rows.first().first().text();
}

/* 信息卡上的人工操作说明：scada 的本机记录（数据库配置文件旁的 arp_scada_manual.json）里谁、
 * 什么时候起置数或封锁的。 */
QString TaskBar::manualNoteOf(const arp::canvas::ElementInfo &info) const {
    if (m_dbConfig.isEmpty()) {
        return QString();
    }
    QFile file(
        QFileInfo(m_dbConfig).absoluteDir().filePath(QStringLiteral("arp_scada_manual.json")));
    if (!file.open(QIODevice::ReadOnly)) {
        return QString();
    }
    const QJsonArray points =
        QJsonDocument::fromJson(file.readAll()).object().value(QStringLiteral("points")).toArray();
    for (int i = 0; i < points.size(); ++i) {
        const QJsonObject point = points.at(i).toObject();
        const int type = point.value(QStringLiteral("type")).toString().toInt();
        const qint64 id = point.value(QStringLiteral("id")).toString().toLongLong();
        if ((type == 2 && info.digitalIds.contains(id)) ||
            (type == 1 && info.analogIds.contains(id))) {
            const bool blocked = point.value(QStringLiteral("state")).toString().toInt() == 2;
            const QDateTime start = QDateTime::fromMSecsSinceEpoch(
                point.value(QStringLiteral("start")).toString().toLongLong());
            return tr("%1：%2，%3 起")
                .arg(blocked ? tr("封锁") : tr("置数"),
                     point.value(QStringLiteral("operator")).toString(),
                     start.toString(QStringLiteral("MM-dd HH:mm")));
        }
    }
    return QString();
}

} // namespace client
} // namespace arp
