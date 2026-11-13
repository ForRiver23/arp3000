#include "login_dialog.h"

#include "palette.h"

#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace arp {
namespace client {

LoginDialog::LoginDialog(QWidget *parent)
    : QDialog(parent),
      m_user(nullptr),
      m_password(nullptr),
      m_state(nullptr)
{
    setObjectName(QStringLiteral("login.dialog"));
    setWindowTitle(tr("登录"));
    setModal(false);

    QLabel *hint = new QLabel(tr("未设置口令的用户留空。已设置口令时需要输入，输入不回显。"), this);
    hint->setObjectName(QStringLiteral("login.hint"));
    hint->setWordWrap(true);

    m_user = new QComboBox(this);
    m_user->setObjectName(QStringLiteral("login.user"));
    m_password = new QLineEdit(this);
    m_password->setObjectName(QStringLiteral("login.password"));
    m_password->setEchoMode(QLineEdit::Password);
    m_state = new QLabel(this);
    m_state->setObjectName(QStringLiteral("login.state"));

    QFormLayout *form = new QFormLayout;
    form->addRow(tr("用户"), m_user);
    form->addRow(tr("口令"), m_password);
    form->addRow(tr("状态"), m_state);

    QPushButton *submit = new QPushButton(tr("登录"), this);
    submit->setObjectName(QStringLiteral("login.submit"));
    QPushButton *cancel = new QPushButton(tr("取消"), this);
    submit->setDefault(true);
    connect(submit, SIGNAL(clicked(bool)), this, SLOT(onSubmit()));
    connect(cancel, SIGNAL(clicked(bool)), this, SLOT(reject()));
    connect(m_user, SIGNAL(currentIndexChanged(int)), this, SLOT(onUserChanged()));

    QHBoxLayout *buttons = new QHBoxLayout;
    buttons->addWidget(submit);
    buttons->addWidget(cancel);
    buttons->addStretch(1);

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(4, 4, 4, 4);
    root->setSpacing(4);
    root->addWidget(hint);
    root->addLayout(form);
    root->addLayout(buttons);

    Palette::applyBar(this);
    const QList<QWidget *> children = findChildren<QWidget *>();
    for (int i = 0; i < children.size(); ++i) {
        Palette::applyBar(children.at(i));
    }

    reload();
}

void LoginDialog::setUsers(const QList<arp::ui::UserRecord> &users)
{
    m_users = users;
    reload();
}

QString LoginDialog::personName() const
{
    return m_user != nullptr ? m_user->currentText() : QString();
}

QString LoginDialog::password() const
{
    return m_password != nullptr ? m_password->text() : QString();
}

void LoginDialog::clearSecret()
{
    if (m_password != nullptr) {
        m_password->clear();
    }
}

void LoginDialog::reload()
{
    if (m_user == nullptr) {
        return;
    }
    m_user->blockSignals(true);
    m_user->clear();
    /* 数据项只表示“是否需要口令”，口令本身不放在界面里。 */
    for (int i = 0; i < m_users.size(); ++i) {
        m_user->addItem(m_users.at(i).name, m_users.at(i).passwordRequired);
    }
    m_user->blockSignals(false);
    clearSecret();
    onUserChanged();
}

void LoginDialog::onUserChanged()
{
    if (m_state == nullptr || m_user == nullptr) {
        return;
    }
    const bool needsSecret = m_user->currentData().toBool();
    m_state->setText(needsSecret ? tr("口令已设置") : tr("口令未设置"));
}

void LoginDialog::onSubmit()
{
    emit loginRequested();
}

} // namespace client
} // namespace arp
