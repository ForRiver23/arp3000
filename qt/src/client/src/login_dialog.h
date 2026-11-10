#ifndef ARP_RUN_LOGIN_DIALOG_H
#define ARP_RUN_LOGIN_DIALOG_H

#include <QDialog>

class QComboBox;
class QLabel;
class QLineEdit;

class LoginDialog : public QDialog {
    Q_OBJECT
public:
    explicit LoginDialog(QWidget *parent = 0);

    QString personName() const;
    QString password() const;
    void clearSecret();
    void reload();

signals:
    void loginRequested();

private slots:
    void onUserChanged();
    void onSubmit();

private:
    void retranslate();
    QComboBox *m_user;
    QLineEdit *m_password;
    QLabel *m_state;
};

#endif
