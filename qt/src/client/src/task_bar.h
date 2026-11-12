#ifndef ARP_CLIENT_TASK_BAR_H
#define ARP_CLIENT_TASK_BAR_H

#include "arp/realtime/live_data_source.h"
#include "arp/ui/session.h"

#include <QList>
#include <QString>
#include <QWidget>

#include <memory>

class QAction;
class QLabel;
class QMenu;
class QResizeEvent;
class QSize;
class QTimer;

namespace arp {

class RealtimeWindow;

namespace db {
class Database;
}

namespace ui {
class LoginDialog;
class StatusLamp;
class UserDirectory;
}

namespace canvas {
class SldRefresher;
struct RuntimeCatalog;
}

namespace client {

class AlarmWindow;
class DbAlarmFeed;
class SldView;
class TaskButton;
class UserBadge;

/* 运行主程序的主窗口：停靠在屏幕底部的任务栏，管登录、系统菜单、进程状态、告警灯和时钟。
 * 版面见 docs/ui/runtime-shell.md 第 2 节：左边「系统」开始按钮和窗口按钮，右边是当前用户、
 * 进程状态、告警灯和两行时钟。
 * 主接线图窗口和告警窗都是它拥有的独立顶层窗口；主接线图窗口只显示图元和实时动画。
 * 登录状态由 arp::ui::Session 持有。连了配置库时用户来自 CFGSYSUSER（DbUserDirectory），
 * 没连库时只有内存样例用户（开发和自检用）。 */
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
    /* 把主接线图和任务栏按屏幕上的位置拼成一张图；有告警窗时另给告警窗的图。 */
    bool saveSnap(const QString &file, QString *alarmFile, QString *error);
    /* 截图用：打开登录框和实时数据窗口，分别存成 <file>-login.png、<file>-realtime.png。 */
    bool saveWindowSnaps(const QString &file, QStringList *written, QString *error);

    bool isLoggedIn() const;
    bool alarmWindowVisible() const;
    bool hasUnrestoredAlarm() const;
    bool loginWith(const QString &personName, const QString &password, QString *error);
    void logout();
    /* 打开登录框（未登录时任务栏「登录」按钮的动作）。 */
    ui::LoginDialog *openLoginDialog();
    /* 「组态工具」菜单项是否可用：登录后才可用。 */
    bool studioActionEnabled() const;
    /* 启动组态工具 arp_studio。未登录返回 false；自检时只判断门槛，不真的启动进程。 */
    bool launchStudio();
    bool openRealtime();
    void showSld();
    /* 进程守护的状态套接字名，缺省 arp_launcher_status。 */
    void setStatusName(const QString &statusName);
    /* 启动组态工具时传给它的配置库文件。 */
    void setDbConfig(const QString &dbConfig);
    QString processText() const;

    /* 接入实时库实例：主接线图由刷新器驱动。未调用时保持样例数据模式。 */
    void attachLive(const QString &instanceName, const arp::canvas::RuntimeCatalog &catalog);
    /* 用任意数据源驱动主接线图（实时库或测试用的内存数据源）。 */
    void attachSource(arp::realtime::LiveDataSource *source, const arp::canvas::RuntimeCatalog &catalog);
    /* 确认图元的变位：写确认队列，确认人为当前登录用户，未登录用「值班员」。 */
    bool confirmSwitch(const QString &elementId);
    bool isSwitchUnconfirmed(const QString &elementId) const;
    /* 登录改用库里的用户（CFGSYSUSER）。库由调用方持有，必须已打开并比任务栏活得久。 */
    void useDatabaseUsers(arp::db::Database *db);
    /* 告警流：库已打开时才启动，每 periodMs 毫秒读一次事件表，新事件进告警窗。库由调用方持有。 */
    void attachAlarmFeed(arp::db::Database *db, const arp::canvas::RuntimeCatalog &catalog, int periodMs);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    void onSwitchClicked(const QString &elementId);
    void onAlarmPoll();
    void onAlarmAckRequested(const QList<qint64> &eventIds);
    void onAlarmCountsChanged();
    void onSessionClicked();
    void onLoginRequested();
    void onLaunchStudio();
    void onOpenRealtime();
    void onShowSld();
    void onShowAlarms();
    void onExit();
    void onClockTick();
    void onStatusTick();

private:
    TaskBar(const TaskBar &) = delete;
    TaskBar &operator=(const TaskBar &) = delete;

    void buildBar();
    QMenu *buildSystemMenu();
    QWidget *buildClock();
    void prepareWindow(QWidget *window) const;
    void refreshSessionUi();
    void refreshAlarmChrome();
    void refreshWindowButtons();
    void watchWindow(QWidget *window);
    /* 窄屏时依次收起：窗口按钮只留图形、进程状态只留灯、用户只留头像、时钟只留时分秒、「系统」只留图形。
     * 收起的文字都在提示里。 */
    void fitToWidth();
    void applyCompact(int level);
    // 告警窗是独立弹窗，与主接线图解耦：不停靠、不占主接线图的版面。
    void showAlarmWindow();
    bool inCheck() const;

    SldView *m_sld;
    AlarmWindow *m_alarms;
    ui::LoginDialog *m_login;
    arp::RealtimeWindow *m_realtime;
    TaskButton *m_systemButton;
    TaskButton *m_sldButton;
    TaskButton *m_realtimeButton;
    UserBadge *m_badge;
    QLabel *m_userLabel;
    QLabel *m_roleLabel;
    TaskButton *m_sessionButton;
    ui::StatusLamp *m_processLamp;
    QLabel *m_processLabel;
    TaskButton *m_alarmButton;
    QLabel *m_clockLabel;
    QLabel *m_dateLabel;
    int m_compact;
    QAction *m_studioAction;
    QAction *m_exitAction;
    QTimer *m_statusTimer;
    QTimer *m_alarmTimer;
    std::unique_ptr<DbAlarmFeed> m_alarmFeed;
    arp::canvas::SldRefresher *m_refresher;
    arp::realtime::RtdbLiveDataSource m_live;
    QString m_instance;
    QString m_statusName;
    QString m_dbConfig;
    arp::ui::Session m_session;
    std::unique_ptr<arp::ui::UserDirectory> m_directory;
};

} // namespace client
} // namespace arp

#endif
