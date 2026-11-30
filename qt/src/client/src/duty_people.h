#ifndef ARP_CLIENT_DUTY_PEOPLE_H
#define ARP_CLIENT_DUTY_PEOPLE_H

#include <QGroupBox>
#include <QString>

class QComboBox;
class QLabel;
class QLineEdit;

namespace arp {
namespace ui {
class Session;
class UserDirectory;
}  // namespace ui

namespace client {

/*
 * 遥控和执行操作票前的人员核对：操作人是当前登录的用户，再输一遍口令；监护人从用户里选，不能与操作人
 * 相同，输口令。执行操作票时另有值班负责人（只记名，不核对口令）。两人都要有值班员及以上的权限。
 * 口令由 UserDirectory 核对（库里的用户或样例用户），不回显、不保存。
 */
class DutyPeopleBox : public QGroupBox {
    Q_OBJECT

public:
    DutyPeopleBox(const ui::Session *session, const ui::UserDirectory *directory, bool withWatch,
                  QWidget *parent = nullptr);

    QString operatorName() const;
    QString supervisorName() const;
    QString watchName() const;
    /* 自检用：直接填监护人和两人的口令。 */
    void fill(const QString &operatorPassword, const QString &supervisor,
              const QString &supervisorPassword, const QString &watch = QString());
    /* 核对两人；不通过时 error 是给运行人员看的原因，口令框清空。 */
    bool verify(QString *error);
    /* 只核对操作人本人的口令（本人摘自己挂的闭锁类牌时再确认一次）；口令框清空。 */
    bool verifyOperator(QString *error);
    /* 操作人一行的叫法（摘牌对话框里写「摘牌人」）。 */
    void setOperatorTitle(const QString &title);
    /* 监护人两行能不能填：只要本人口令时置灰（不隐藏，对话框高度不跳）。 */
    void setSupervisorEnabled(bool enabled);
    /* 用户换了（登录、注销）时重填。 */
    void refreshUsers();

private:
    const ui::Session *m_session;
    const ui::UserDirectory *m_directory;
    QLabel *m_operatorLabel;
    QLabel *m_operatorPasswordLabel;
    QLabel *m_operator;
    QLineEdit *m_operatorPassword;
    QComboBox *m_supervisor;
    QLineEdit *m_supervisorPassword;
    QComboBox *m_watch;
};

}  // namespace client
}  // namespace arp

#endif
