#ifndef ARP_UI_LOGIN_DIALOG_H
#define ARP_UI_LOGIN_DIALOG_H

#include "arp/ui/export.h"

#include "arp/ui/user_directory.h"

#include <QDialog>
#include <QList>
#include <QString>

class QButtonGroup;
class QComboBox;
class QGroupBox;
class QLabel;
class QLineEdit;

namespace arp {
namespace ui {

/*
 * 用户登录窗口，版式同 NS3000：左边用户名称（可选可输）和用户密码，右边登录有效时长，
 * 下面「确认」「取消」。只收集输入，口令核对由调用方经 UserDirectory 做；口令不回显。
 * 有效时长到了由调用方注销；不需要时长的程序（组态工具）把右边一组隐藏。
 */
class ARP_UI_EXPORT LoginDialog : public QDialog {
    Q_OBJECT

public:
    explicit LoginDialog(QWidget *parent = nullptr);

    void setUsers(const QList<UserRecord> &users);
    QString userName() const;
    QString password() const;
    void clearSecret();

    /* 可选的有效时长（分钟）：5、10、30 分钟，1、2、4、8、24 小时。 */
    static QList<int> durationChoices();
    int durationMinutes() const;
    void setDurationMinutes(int minutes);
    void setDurationVisible(bool visible);

    /* 核对失败时在窗口里显示原因，窗口不关。 */
    void showError(const QString &text);

signals:
    void loginRequested();

private slots:
    void onSubmit();

private:
    void growToFit();

    QComboBox *m_user;
    QLineEdit *m_password;
    QGroupBox *m_durationBox;
    QButtonGroup *m_durations;
    QLabel *m_error;
};

} // namespace ui
} // namespace arp

#endif
