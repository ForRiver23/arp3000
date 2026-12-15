#ifndef ARP_CLIENT_TASK_BAR_H
#define ARP_CLIENT_TASK_BAR_H

#include "arp/realtime/live_data_source.h"
#include "arp/ui/session.h"
#include "manual_port.h"

#include <QDateTime>
#include <QList>
#include <QString>
#include <QWidget>

#include <functional>
#include <memory>

class QAction;
class QLabel;
class QMenu;
class QPaintEvent;
class QSettings;
class QSize;
class QTimer;
class QToolButton;

namespace arp {
namespace wf {
class StateView;
}
}  // namespace arp

namespace arp {

namespace realtime {
class Window;
}

namespace db {
class Database;
}

namespace report {
class AutoPrinter;
}

namespace history {
class HistoryWindow;
}

namespace trend {
class TrendWindow;
}

namespace ui {
class LoginDialog;
class SessionPublisher;
class UserDirectory;
}

namespace operate {
class ConfigWatch;
}

namespace canvas {
class SldRefresher;
struct ElementInfo;
struct PictureEntry;
struct RuntimeCatalog;
}

namespace soundplay {
class SoundChannel;
}

namespace client {

enum class AlarmCategory;
class AlarmSoundController;
class AlarmSoundSettings;
class AlarmWindow;
class DbAlarmFeed;
struct PictureNavigator;
class ProcessGuard;
class SldView;
class SoundSink;
class RtdbResultSource;
class RtdbControlWriter;
class PlaceSignDialog;
class RemoveSignDialog;
class TicketWindow;
class WfService;
struct AlarmEvent;

/* 运行主程序的主窗口：停靠在屏幕底部的任务栏，版式同 NS3000：左边「开始」菜单和快捷按钮，
 * 中间信息区（最新告警），右边当前用户、安全运行天数、告警灯和时钟。
 * 主接线图窗口和告警窗都是它拥有的独立顶层窗口；主接线图窗口只显示图元和实时动画。
 * 本机后台进程由任务栏守护（ProcessGuard），任务栏上不另显示守护状态，后台进程出问题时进信息区。
 * 登录状态由 arp::ui::Session 持有，登录有效时长到了自动注销，并经登录共享通道发布给组态工具。
 * 连了配置库时用户来自 CFGSYSUSER（DbUserDirectory），没连库时只有内存样例用户（开发和自检用）。 */
class TaskBar : public QWidget {
    Q_OBJECT

public:
    explicit TaskBar(QWidget *parent = nullptr);
    ~TaskBar() override;

    SldView *sldView() const;
    /* 按主屏可用区域摆放：任务栏贴底，主接线图占满任务栏上方。 */
    void placeOnScreen();
    /* 截图用：屏幕按 pixels 物理像素计，摆放方式同 placeOnScreen，窗口不上屏。 */
    void placeForSnap(const QSize &pixels);
    /* 显示任务栏和主接线图；有未复归告警时同时弹出告警窗。 */
    void showAll();
    /* 把主接线图和任务栏按屏幕上的位置拼成一张图；有告警窗时另给告警窗的图；另存一张悬停信息卡。 */
    bool saveSnap(const QString &file, QString *alarmFile, QString *error);

    bool isLoggedIn() const;
    bool alarmWindowVisible() const;
    bool hasUnrestoredAlarm() const;
    bool loginWith(const QString &personName, const QString &password, QString *error);
    void logout();
    /* 「维护工具 → 组态工具」菜单项是否可点。登录与否都可点，未登录时点了先弹登录框。 */
    bool studioActionEnabled() const;
    /* 启动组态工具 arp_studio。未登录时不启动、返回 false，先弹登录框，登录成功后接着启动；
     * 自检时只判断门槛，不弹框、不真的启动进程。 */
    bool launchStudio();
    /* 未登录时点了组态工具，正等着登录后接着打开。 */
    bool studioLaunchPending() const;
    /* 「维护工具 → 系统维护」：启动 arp_maint。门槛同组态工具，另外只给维护角色。 */
    bool launchMaint();
    bool maintLaunchPending() const;
    bool openRealtime();
    void showSld();
    /* 按 launcher.ini 拉起并守护本机后台进程。配置有问题时原因进信息区，返回 false。 */
    bool startProcessGuard(const QString &configPath);
    ProcessGuard *processGuard() const;
    /* 启动组态工具时传给它的配置库文件。 */
    void setDbConfig(const QString &dbConfig);

    /* 运行画面从配置库读（docs/ui/sld-runtime.md 第 8 节）：列出画面，显示起始画面——startPicId
     * 不为 0 且存在时用它，否则本机记住的上一次画面，再没有就取编号最小、存过的那幅；库里没有画面时
     * 画面区显示提示。装入运行目录（catalog 带回，告警流也用它；挂牌按起始画面）。
     * 库由调用方持有，必须已打开并比任务栏活得久。读库失败时返回 false。
     * 未调用时保持内置样例画面。 */
    bool attachPictures(arp::db::Database *db, qint64 startPicId,
                        arp::canvas::RuntimeCatalog *catalog, QString *error);
    /* 换到 picId 这幅画面，记进「返回」的历史。失败时原因进信息区，返回 false。 */
    bool showPicture(qint64 picId);
    /* 「返回上一幅画面」；没有可返回的时返回 false。 */
    bool backPicture();
    /* 正显示的画面编号；没有接库（样例画面）时为 0。 */
    qint64 currentPicture() const;
    QList<arp::canvas::PictureEntry> pictures() const;
    /* 本机记住上一次画面的配置文件；空串不记（自检、截图）。缺省 conf/sld_view.ini。 */
    void setPictureSettingsPath(const QString &path);
    /* 在线改了配置（改库）后运行中重装：每 2 秒看一次实时库段头的配置版本，变了、改到人机用的表
     * （点表、单位、挂牌、图元策略、厂站间隔设备、画面）时重读运行目录和画面清单；画面改了的重载当前画面，
     * 只改了点名等时不重载画面、只换名称和绑定；开着的实时数据窗口重读点表。重装了返回 true。
     * attachPictures 之后由定时器调用，自检也直接调。 */
    bool pollConfiguration();
    /* 定时器触发的异步重装入口：小批记录走毫秒级增量修补，大批量/画面全量交后台线程读库后回 GUI 原子切换。 */
    bool pollConfigurationAsync();
    /* 后台配置重装线程是否正在运行（自检用）。 */
    bool isConfigReloading() const;
    /* 运行中重装过几次（自检用）。 */
    int configReloads() const;
    /* 重装时实时数据窗口、调试对点窗口藏着，点表目录还没重读、等打开时再读（自检用）。 */
    bool realtimeReloadPending() const;
    bool pointCheckReloadPending() const;
    /* 当前的运行目录（自检用）。 */
    arp::canvas::RuntimeCatalog runtimeCatalog() const;

    /* 接入实时库实例：主接线图由刷新器驱动。未调用时保持样例数据模式。 */
    void attachLive(const QString &instanceName, const arp::canvas::RuntimeCatalog &catalog);
    /* 用任意数据源驱动主接线图（实时库或测试用的内存数据源）。 */
    void attachSource(arp::realtime::LiveDataSource *source, const arp::canvas::RuntimeCatalog &catalog);
    /* 确认图元的变位：写确认队列，确认人为当前登录用户，未登录用「值班员」。 */
    bool confirmSwitch(const QString &elementId);
    /* 画面控件的系统量（用户 2026-11-17，NS3000「动态数据连接」）：function 是
     * arp::canvas::SystemFunction 的值。清音、试音发给声音进程；画面清闪确认本画面全部变位；
     * 全站清闪另确认全部遥信变位告警；全站总复归确认全部告警、全部变位并停响。做了返回 true。 */
    bool runSystemFunction(int function);
    /* 本画面未确认的变位全部确认，返回确认了几个图元。 */
    int clearPictureFlash();
    bool isSwitchUnconfirmed(const QString &elementId) const;
    /* 登录改用库里的用户（CFGSYSUSER）。库由调用方持有，必须已打开并比任务栏活得久。
     * 同时读 SYSINFOTABLE.NORMALDAYS 显示安全运行天数。
     * allowEmptyPassword 仅在连接本地示例 SQLite 库（sample.sqlite）时开启；生产库一律为 false。 */
    void useDatabaseUsers(arp::db::Database *db, bool allowEmptyPassword = false);
    /* 登录共享通道名；空串用缺省通道名。启动组态工具时把它带过去。 */
    void setSessionChannel(const QString &channel);
    QString sessionChannel() const;
    /* 登录有效时长（分钟），到时自动注销。 */
    void setLoginMinutes(int minutes);
    int loginMinutes() const;
    /* 信息区当前显示的文字（最新一条告警）。 */
    QString messageText() const;
    QMenu *startMenu() const;
    /* 告警流：库已打开时才启动，每 periodMs 毫秒读一次事件表，新事件进告警窗。库由调用方持有。 */
    void attachAlarmFeed(arp::db::Database *db, const arp::canvas::RuntimeCatalog &catalog, int periodMs);
    /* 人工操作的操作记录来自配置库（HTOPERATIONLOG）；库由调用方持有。没有它时操作结果读不到。 */
    void attachOperationLog(arp::db::Database *db);
    /* 新到的告警：进告警窗，按级别响声、闪烁、弹出告警窗，信息区显示最后一条。告警流每周期调一次。
     */
    void deliverAlarms(const QList<AlarmEvent> &events);
    AlarmSoundController *alarmSound() const;
    /* 自检用：声音命令改发到 sink（不归任务栏所有）；nullptr 恢复原来的去处。 */
    void setSoundSink(SoundSink *sink);
    /* 任务栏告警灯和告警窗页签的灯正在闪（会闪的分类有未确认告警）。 */
    bool alarmFlashing() const;
    /* 主接线图封锁操作（sld-runtime 第 7 节）：对图元关联的点下发。正常运行态仅允许 action 3
     * 封锁、4 解除封锁（人工置数收敛到「调试工具 → 调试对点」），要值班员或维护登录。下发失败返回 false
     * 并给出原因；下发后约 3 s 核对断面，没有执行时把原因写进信息区。 */
    bool requestManual(const QString &elementId, int action, double value, QString *error);
    /* 人工操作没有执行时的原因：缺省从操作记录（HTOPERATIONLOG.OPERATIONRESULT）取，自检换掉。 */
    void setManualReasonLookup(const std::function<QString(int pointType, qint64 pointId)> &lookup);
    /* 报表接入：配置库连接交给报表页（db 为空就不交）；本机设置 report/autoPrint 打开时才启动自动打印。
     * 库由调用方持有，必须已打开并比任务栏活得久。settings 为空时用缺省的 QSettings。 */
    void attachReportDatabase(arp::db::Database *db, QSettings *settings = nullptr);
    /* 五防与操作票：从配置库装五防配置，操作票存这个库；遥控经实时库命令队列下发，结论从实时库读
     * （attachLive 之后）。库由调用方持有，必须已打开并比任务栏活得久。装不上时原因进信息区。 */
    void attachWf(arp::db::Database *db);
    WfService *wfService() const;
    /* 主接线图右键「遥控…」：图元关联的遥控（遥信的关联遥控，或遥控图元）；没有时返回 false。 */
    bool openControl(const QString &elementId);
    /* 「应用功能 → 操作票」。返回操作票窗口。 */
    TicketWindow *openTickets();
    /* 主接线图右键「挂牌…」「摘牌…」（wf-client 第 4 节）：图元关联的一次设备；没有设备或没登录时
     * 返回空。对话框模态、关窗即删，自检拿返回值直接操作。 */
    PlaceSignDialog *openPlaceSign(const QString &elementId);
    RemoveSignDialog *openRemoveSign(const QString &elementId);
    /* 按五防的挂牌快照重画主接线图的标示牌角标。 */
    void refreshSignBadges();
    /* 「应用功能 → 历史与曲线查询」，也由告警窗「历史查询」打开。返回合并后的窗口（内含采样值、事件、曲线查询）。 */
    arp::history::HistoryWindow *openHistory();
    /* 告警窗「历史查询」：打开事件页，按告警窗的分类勾类别、选级别（history_link.h）。 */
    void openHistoryFor(AlarmCategory category);
    /* 历史查询双击事件：在主接线图上框出绑到这个点的图元。遥信、遥测按点号；操作记录按遥控号，先找
     * 关联这个遥控的按钮，再找遥控关联的位置遥信（RTDIGITAL.LINKCTRLID）的开关。当前画面没有时到别的
     * 画面里找，找到就切过去再框；哪幅画面都没用到时在历史查询里说明。 */
    void locateFromHistory(int pointKind, qint64 pointId);
    /* 打开合并的「历史与曲线查询」窗口并切到「曲线查询」页签。 */
    arp::trend::TrendWindow *openTrend();
    /* 「调试工具 → 调试对点」：仅维护人员可用，打开独立的对点调试窗。 */
    bool openPointCheck();
    /* 刷新当前运行画面里的历史曲线和统计图（从 HTDAYSTORE_DATA 取数；now 无效时取当前时刻）。 */
    void refreshHistoryCharts(const QDateTime &now = QDateTime());

protected:
    void paintEvent(QPaintEvent *event) override;

private slots:
    void onSwitchClicked(const QString &elementId);
    void onAlarmPoll();
    void onAlarmAckRequested(const QList<qint64> &eventIds);
    void onSessionClicked();
    void onLoginRequested();
    void onLaunchStudio();
    void onOpenRealtime();
    void onOpenPointCheck();
    void onShowSld();
    void onShowAlarms();
    void onOpenReport();
    void onOpenProtocol();
    void onExit();
    void onClockTick();
    void onAlarmSettings();
    void onManualRequested(const QString &elementId, int action, double value);
    void onOpenTickets();
    void onSimulationExit();
    void onMuteToggled(bool muted);
    void onAlarmFlash();
    void onConfigPoll();
    void onAsyncConfigReloadFinished();

private:
    /* 模拟预演态下拦住遥控、挂牌、摘牌入口：返回真时已在消息栏写明原因。 */
    bool blockedBySimulation();
    /* 预演时操作票窗口让出主接线图。 */
    void yieldTicketWindow();
    /* 模拟预演终态保留多久（毫秒），见 conf/sld_view.ini 的 simulation/holdSeconds。 */
    int simulationHoldMs() const;
    enum class Tool { None, Studio, Maint };

    TaskBar(const TaskBar &) = delete;
    TaskBar &operator=(const TaskBar &) = delete;

    bool launchTool(Tool tool);
    /* 记下装配置时的版本（先记再读库：读的过程中库又改了，段头之后还会变）。 */
    void markConfigLoaded();
    /* 重读运行目录、画面清单；pictures 为真时连当前画面一起重载。 */
    void reloadConfiguration(bool pictures);
    void applyReloadedConfiguration(const QList<arp::canvas::PictureEntry> &entries,
                                    const arp::canvas::RuntimeCatalog &catalog, bool pictures,
                                    quint64 loadedPictureSeq = 0);
    bool tryIncrementalReload(const QStringList &changedTables);
    void stopAsyncConfigReload();
    /* 图元关联的遥控、设备（主接线图右键的遥控、开票用）。 */
    qint64 controlOfElement(const QString &elementId, qint64 *yxId) const;
    qint64 equipOfElement(const QString &elementId) const;
    void addWfActions(QMenu *menu, const QString &elementId);
    void addSignActions(QMenu *menu, const QString &elementId, qint64 equip);
    /* 当前画面的文件名（SIGNDATA.PICNAME）；没接库时为空。 */
    QString currentPictureFileName() const;
    void addCurveAction(QMenu *menu, const QString &elementId);
    bool manualAllowed() const;
    /* 确认告警、确认变位要值班员或维护登录（确认人记实名）；不能确认时给出原因并写进信息区。 */
    bool ackAllowed(QString *why);
    QList<qint64> acknowledgeAlarms(const QList<qint64> &ids, QString *error);
    void acknowledgeAll(bool signalsOnly);
    /* 封锁操作要下发的点：遥测一个；遥信是合位点，双点开关再加分位点。 */
    struct ManualTarget {
        int type;
        qint64 id;
        double value;
    };
    bool manualTargetsOf(const QString &elementId, double value,
                         QList<ManualTarget> *targets, QString *error) const;
    QString manualActionText(int action) const;
    QString manualConfirmText(const QString &elementId, int action,
                              const QList<ManualTarget> &targets) const;
    void verifyManual(int pointType, qint64 pointId, int expected, const QString &what);
    QString manualReasonFromLog(int pointType, qint64 pointId) const;
    QString manualNoteOf(const arp::canvas::ElementInfo &info) const;
    void buildBar();
    QMenu *buildStartMenu();
    void prepareWindow(QWidget *window) const;
    void fitAboveBar(QWidget *window) const;
    void refreshSessionUi();
    /* 会话结束、超时、降权或切换操作人时，立即撤销在途 SBO 选择并关闭遥控/挂摘牌/操作票等操作窗。 */
    void closeOperatorWindowsForSessionChange(const QString &reason);
    void refreshAlarmChrome();
    bool saveCardSnap(const QString &file, QString *error);
    void applyAlarmLamp();
    void saveSoundSettings();
    void publishSession();
    void endSession(bool timedOut);
    void openLogin();
    // 告警窗是独立弹窗，与主接线图解耦：不停靠、不占主接线图的版面。
    void showAlarmWindow();
    bool inCheck() const;
    /* 换画面：读画面和挂牌，换场景，刷新器按新画面重编绑定后立即刷新一次。
     * pushBack 为真时把原画面记进「返回」的历史。失败时 error 给原因，画面不变。 */
    bool switchPicture(qint64 picId, bool pushBack, QString *error);
    /* 在当前画面里框出用到这个点的图元（locateFromHistory 的一步），返回框出的图元。 */
    QString locateInPicture(int pointKind, qint64 pointId);
    /* 别的画面（存过内容的，当前画面除外）里第一幅用到这个点的，返回画面号；都没有返回 0。 */
    qint64 pictureUsingPoint(int pointKind, qint64 pointId) const;
    void rememberPicture(qint64 picId);
    qint64 rememberedPicture() const;
    void refreshPictureMenu();
    QWidget *toolWindow(QWidget **slot, const QString &title, const std::function<QWidget *()> &create);

    SldView *m_sld;
    AlarmWindow *m_alarms;
    arp::ui::LoginDialog *m_login;
    arp::realtime::Window *m_realtime;
    arp::realtime::Window *m_pointCheckWindow;
    QWidget *m_reportWindow;
    QWidget *m_protocolWindow;
    QWidget *m_historyWindow;
    QWidget *m_trendWindow;
    // 运行画面：配置库、画面清单、当前画面、「返回」的历史、运行目录（定义在 task_bar.cpp）。
    std::unique_ptr<PictureNavigator> m_pictureNav;
    QMenu *m_pictureMenu;
    QToolButton *m_startButton;
    QMenu *m_startMenu;
    QLabel *m_menuBanner;
    QLabel *m_messageLabel;
    QLabel *m_userLabel;
    QLabel *m_safeLabel;
    QToolButton *m_alarmButton;
    QToolButton *m_muteButton;
    QLabel *m_clockLabel;
    QAction *m_studioAction;
    QAction *m_maintAction;
    QAction *m_loginAction;
    QAction *m_exitAction;
    QTimer *m_alarmTimer;
    QTimer *m_loginTimer;
    QTimer *m_flashTimer;
    bool m_flashPhase;
    arp::ui::SessionPublisher *m_publisher;
    ProcessGuard *m_guard;
    QString m_sessionChannel;
    int m_loginMinutes;
    std::unique_ptr<DbAlarmFeed> m_alarmFeed;
    /* 告警声音：设置存本机 ini（自检和截图时路径为空，不读写），命令经 m_soundChannel 发给
     * arp_soundplay；自检和截图时发到不出声的去处。 */
    std::unique_ptr<AlarmSoundSettings> m_soundSettings;
    QString m_soundSettingsPath;
    arp::soundplay::SoundChannel *m_soundChannel;
    std::unique_ptr<SoundSink> m_defaultSink;
    AlarmSoundController *m_sound;
    arp::canvas::SldRefresher *m_refresher;
    arp::realtime::LiveDataSource *m_source;
    arp::db::Database *m_db;
    std::function<QString(int, qint64)> m_manualReason;
    arp::realtime::RtdbLiveDataSource m_live;
    QString m_instance;
    QString m_dbConfig;
    arp::ui::Session m_session;
    std::unique_ptr<arp::ui::UserDirectory> m_directory;
    /* 未登录时点了维护工具，登录后接着打开哪一个。 */
    Tool m_pendingTool;
    arp::db::Database *m_reportDb;
    QSettings *m_reportSettings;
    arp::report::AutoPrinter *m_reportPrinter;
    std::unique_ptr<RtdbManualPort> m_manualPort;
    std::unique_ptr<RtdbDebugControlPort> m_debugControlPort;
    WfService *m_wf;
    std::unique_ptr<RtdbControlWriter> m_controlWriter;
    std::unique_ptr<RtdbResultSource> m_controlResults;
    std::unique_ptr<arp::wf::StateView> m_wfLive;
    QWidget *m_ticketWindow;
    /* 在线改了配置时判断要不要重装（arp/operate/config_watch.h）；接了配置库才有。 */
    std::unique_ptr<arp::operate::ConfigWatch> m_configWatch;
    QTimer *m_configTimer;
    QTimer *m_chartHistoryTimer;
    int m_configReloads;
    /* 重装配置时实时数据窗口、调试对点窗口没开着：不在界面线程里马上重读它们的点表目录（各一份
     * 内存表，大库要读好一阵），记下来，下次打开窗口时再读。 */
    bool m_realtimeStale;
    bool m_pointCheckStale;
    struct AsyncConfigReload;
    std::unique_ptr<AsyncConfigReload> m_asyncConfigReload;
};

} // namespace client
} // namespace arp

#endif
