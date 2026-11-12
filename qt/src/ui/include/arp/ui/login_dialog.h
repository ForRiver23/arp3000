#ifndef ARP_UI_LOGIN_DIALOG_H
#define ARP_UI_LOGIN_DIALOG_H

#include <QDialog>
#include <QList>
#include <QSize>
#include <QString>
#include <QVariant>

class QComboBox;
class QFormLayout;
class QFrame;
class QLabel;
class QLineEdit;
class QPushButton;

namespace arp {
namespace ui {

class StatusLabel;

/* 登录框里的一个可选用户。口令本身不经过这里，只说明是否需要口令。 */
struct LoginChoice {
    QVariant key;           // 用户标识：内存目录用名字，配置库用 CFGSYSUSER.PERSONID
    QString name;           // 下拉框显示的名字，也是提交给核对的登录名
    QString detail;         // 角色或用户组，显示在用户框下面
    bool passwordRequired;  // 是否已设置口令
};

/*
 * 运行程序和组态工具共用的登录框（docs/ui/runtime-shell.md 第 3 节）。
 * 上方页头写程序名和用途；下面是用户、口令、状态三行表单。未设置口令的用户口令框置灰，
 * 已设置口令时才可输入，输入不回显。核对失败的原因写在框内，不另弹提示框，口令随即清空。
 * 核对本身不在这里做：点「登录」发出 loginRequested()，由主窗口取 personName() / password() 核对。
 */
class LoginDialog : public QDialog {
    Q_OBJECT

public:
    explicit LoginDialog(QWidget *parent = nullptr);

    void setHeading(const QString &title, const QString &subtitle);
    void setHint(const QString &hint);
    /* 换一组用户。原来选中的用户（按 key）还在时保持选中。 */
    void setChoices(const QList<LoginChoice> &choices);

    QString personName() const;
    QVariant currentKey() const;
    bool passwordRequired() const;
    QString password() const;
    void clearSecret();

    /* 核对失败：原因写在框内，口令清空并把焦点放回口令框（需要口令时）或用户框。 */
    void showError(const QString &text);
    void clearError();
    QString errorText() const;

    QSize sizeHint() const override;

signals:
    void loginRequested();

protected:
    void changeEvent(QEvent *event) override;
    void showEvent(QShowEvent *event) override;

private slots:
    void onUserChanged();
    void onSubmit();
    void onSecretEdited();

private:
    void retranslate();
    void refreshState();
    void fitToContents();

    QFrame *m_header;
    QLabel *m_title;
    QLabel *m_subtitle;
    QLabel *m_hint;
    QFormLayout *m_form;
    QLabel *m_userLabel;
    QLabel *m_passwordLabel;
    QLabel *m_stateLabel;
    QComboBox *m_user;
    QLabel *m_detail;
    QLineEdit *m_password;
    QLabel *m_state;
    StatusLabel *m_error;
    QPushButton *m_submit;
    QPushButton *m_cancel;
    QString m_titleText;
    QString m_subtitleText;
    QString m_hintText;
    bool m_customHeading;
    bool m_customHint;
};

} // namespace ui
} // namespace arp

#endif
