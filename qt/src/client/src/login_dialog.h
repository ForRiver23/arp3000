#ifndef ARP_CLIENT_LOGIN_DIALOG_H
#define ARP_CLIENT_LOGIN_DIALOG_H

#include "arp/ui/user_directory.h"

#include <QDialog>
#include <QList>
#include <QString>

class QComboBox;
class QLabel;
class QLineEdit;

namespace arp {
namespace client {

/* 登录框：用户与口令都在这里输入，口令不回显，提交后由主窗口核对。 */
class LoginDialog : public QDialog {
    Q_OBJECT

public:
    explicit LoginDialog(QWidget *parent = nullptr);

    QString personName() const;
    QString password() const;
    void setUsers(const QList<arp::ui::UserRecord> &users);
    void clearSecret();
    void reload();

signals:
    void loginRequested();

private slots:
    void onUserChanged();
    void onSubmit();

private:
    QComboBox *m_user;
    QLineEdit *m_password;
    QLabel *m_state;
    QList<arp::ui::UserRecord> m_users;
};

} // namespace client
} // namespace arp

#endif
