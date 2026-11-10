#ifndef ARP_CLIENT_RUN_WINDOW_H
#define ARP_CLIENT_RUN_WINDOW_H

#include "arp/realtime/live_data_source.h"
#include "arp/ui/session.h"
#include "memory_user_directory.h"

#include <QMainWindow>
#include <QString>

class QAction;
class QLabel;
class QMenu;
class QPushButton;

namespace arp {

class RealtimeWindow;

namespace canvas {
class CanvasWindow;
class SldRefresher;
struct RuntimeCatalog;
}

namespace client {

class AlarmWindow;
class LoginDialog;
class SldView;

/* 运行主程序的主窗口：居中是主接线图，底栏是登录、菜单、实时数据和状态，告警窗口在右侧。
 * 登录状态由 arp::ui::Session 持有，用户来自 MemoryUserDirectory。 */
class RunWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit RunWindow(QWidget *parent = nullptr);

    bool isLoggedIn() const;
    bool alarmWindowVisible() const;
    bool hasUnrestoredAlarm() const;
    bool loginWith(const QString &personName, const QString &password, QString *error);
    void logout();
    bool openEdit();
    bool openRealtime();
    bool editActionEnabled() const;
    /* 接入实时库实例：主接线图由刷新器驱动，运行目录由配置库装入。未调用时保持样例数据模式。 */
    void attachLive(const QString &instanceName, const arp::canvas::RuntimeCatalog &catalog);
    /* 用任意数据源驱动主接线图（实时库或测试用的内存数据源）。 */
    void attachSource(arp::realtime::LiveDataSource *source, const arp::canvas::RuntimeCatalog &catalog);
    /* 确认图元的变位：写确认队列，确认人为当前登录用户，未登录用「值班员」。 */
    bool confirmSwitch(const QString &elementId);
    bool isSwitchUnconfirmed(const QString &elementId) const;

private slots:
    void onSwitchClicked(const QString &elementId);
    void onLoginClicked();
    void onLogoutClicked();
    void onLoginRequested();
    void onEditDrawing();
    void onOpenRealtime();

private:
    RunWindow(const RunWindow &) = delete;
    RunWindow &operator=(const RunWindow &) = delete;

    void buildTaskbar();
    void refreshSessionUi();
    void refreshAlarmChrome();
    // 告警窗是独立弹窗，与主接线图解耦：不停靠、不占主接线图的版面。
    void showAlarmWindow();

    SldView *m_sld;
    AlarmWindow *m_alarms;
    LoginDialog *m_login;
    arp::canvas::CanvasWindow *m_editWindow;
    arp::RealtimeWindow *m_realtime;
    QLabel *m_sessionLabel;
    QLabel *m_historyLabel;
    QLabel *m_calcLabel;
    QLabel *m_legendNormal;
    QPushButton *m_legendAlarm;
    QLabel *m_legendMaint;
    QPushButton *m_loginButton;
    QPushButton *m_logoutButton;
    QPushButton *m_menuButton;
    QPushButton *m_realtimeButton;
    QMenu *m_taskMenu;
    QAction *m_editAction;
    arp::canvas::SldRefresher *m_refresher;
    arp::realtime::RtdbLiveDataSource m_live;
    QString m_instance;
    arp::ui::Session m_session;
    MemoryUserDirectory m_directory;
};

} // namespace client
} // namespace arp

#endif
