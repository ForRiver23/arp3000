#ifndef ARP_RUN_WINDOW_H
#define ARP_RUN_WINDOW_H

#include <QMainWindow>

class AlarmWindow;
class LoginDialog;
class QuickEditWindow;
class SldView;
class QAction;
class QDockWidget;
class QLabel;
class QMenu;
class QPushButton;

namespace arp {
class RealtimeWindow;
}

namespace arp_db {
class Session;
}

class RunWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit RunWindow(QWidget *parent = 0);
    ~RunWindow();

    bool isLoggedIn() const;
    QString currentUser() const;
    bool alarmWindowVisible() const;
    bool hasUnrestoredAlarm() const;
    bool loginWith(const QString &personName, const QString &password, QString *error);
    void logout();
    bool openEdit();
    bool openRealtime();
    bool menuButtonEnabled() const;
    bool editActionEnabled() const;
    bool editActionVisible() const;

private slots:
    void onLoginClicked();
    void onLogoutClicked();
    void onLoginRequested();
    void onEditDrawing();
    void onOpenRealtime();

private:
    void buildTaskbar();
    void refreshSessionUi();
    void refreshAlarmChrome();
    void closeEditWindow();

    SldView *m_sld;
    AlarmWindow *m_alarms;
    QDockWidget *m_alarmDock;
    LoginDialog *m_login;
    arp_db::Session *m_editSession;
    QuickEditWindow *m_editWindow;
    arp::RealtimeWindow *m_realtime;
    QLabel *m_sessionLabel;
    QLabel *m_historyLabel;
    QLabel *m_calcLabel;
    QLabel *m_legendNormal;
    QLabel *m_legendAlarm;
    QLabel *m_legendMaint;
    QPushButton *m_loginButton;
    QPushButton *m_logoutButton;
    QPushButton *m_menuButton;
    QPushButton *m_realtimeButton;
    QMenu *m_taskMenu;
    QAction *m_editAction;
    bool m_loggedIn;
    QString m_userName;
};

#endif
