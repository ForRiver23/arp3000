#include "arp/ui/login_dialog.h"

#include "arp/ui/metrics.h"
#include "arp/ui/status_tone.h"

#include <QButtonGroup>
#include <QComboBox>
#include <QCoreApplication>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>

namespace arp {
namespace ui {

namespace {

QString trLogin(const char *text)
{
    return QCoreApplication::translate("arp::ui::LoginDialog", text);
}

QString durationText(int minutes)
{
    if (minutes < 60) {
        return trLogin("&%1分钟").arg(minutes);
    }
    return trLogin("&%1小时").arg(minutes / 60);
}

const int kDefaultDurationMinutes = 24 * 60;
const int kDurationColumns = 3;

} // namespace

LoginDialog::LoginDialog(QWidget *parent)
    : QDialog(parent),
      m_user(new QComboBox(this)),
      m_password(new QLineEdit(this)),
      m_durationBox(new QGroupBox(this)),
      m_durations(new QButtonGroup(this)),
      m_error(new QLabel(this))
{
    setObjectName(QStringLiteral("login.dialog"));
    setWindowTitle(trLogin("用户登录窗口"));
    const int gap = Metrics::gap();

    m_user->setObjectName(QStringLiteral("login.user"));
    m_user->setEditable(true);
    m_user->setInsertPolicy(QComboBox::NoInsert);
    m_user->setMinimumContentsLength(12);
    m_password->setObjectName(QStringLiteral("login.password"));
    m_password->setEchoMode(QLineEdit::Password);

    QGroupBox *userBox = new QGroupBox(this);
    QGridLayout *userGrid = new QGridLayout(userBox);
    userGrid->setContentsMargins(gap * 3, gap * 3, gap * 3, gap * 3);
    userGrid->setHorizontalSpacing(gap * 2);
    userGrid->setVerticalSpacing(gap * 2);
    QLabel *userLabel = new QLabel(trLogin("用户名称"), userBox);
    QLabel *passwordLabel = new QLabel(trLogin("用户密码"), userBox);
    userLabel->setBuddy(m_user);
    passwordLabel->setBuddy(m_password);
    userGrid->addWidget(userLabel, 0, 0);
    userGrid->addWidget(m_user, 0, 1);
    userGrid->addWidget(passwordLabel, 1, 0);
    userGrid->addWidget(m_password, 1, 1);
    userGrid->setRowStretch(2, 1);
    userGrid->setColumnStretch(1, 1);

    m_durationBox->setObjectName(QStringLiteral("login.durations"));
    QGridLayout *durationGrid = new QGridLayout(m_durationBox);
    durationGrid->setContentsMargins(gap * 3, gap * 3, gap * 3, gap * 3);
    durationGrid->setHorizontalSpacing(gap * 6);
    durationGrid->setVerticalSpacing(gap * 2);
    const QList<int> choices = durationChoices();
    for (int i = 0; i < choices.size(); ++i) {
        QRadioButton *radio = new QRadioButton(durationText(choices.at(i)), m_durationBox);
        radio->setObjectName(QStringLiteral("login.duration.%1").arg(choices.at(i)));
        m_durations->addButton(radio, choices.at(i));
        durationGrid->addWidget(radio, i / kDurationColumns, i % kDurationColumns);
    }
    setDurationMinutes(kDefaultDurationMinutes);

    m_error->setObjectName(QStringLiteral("login.error"));
    m_error->setWordWrap(true);
    QPalette errorPalette = m_error->palette();
    errorPalette.setColor(QPalette::WindowText, StatusColors::paperForeground(StatusTone::Alarm, true));
    m_error->setPalette(errorPalette);
    m_error->hide();

    QPushButton *submit = new QPushButton(trLogin("确认"), this);
    submit->setObjectName(QStringLiteral("login.submit"));
    submit->setDefault(true);
    QPushButton *cancel = new QPushButton(trLogin("取消"), this);
    cancel->setObjectName(QStringLiteral("login.cancel"));
    connect(submit, &QPushButton::clicked, this, &LoginDialog::onSubmit);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);

    QHBoxLayout *groups = new QHBoxLayout;
    groups->setSpacing(gap * 2);
    groups->addWidget(userBox, 1);
    groups->addWidget(m_durationBox, 1);

    QHBoxLayout *buttons = new QHBoxLayout;
    buttons->setSpacing(gap * 2);
    buttons->addWidget(m_error, 1);
    buttons->addWidget(submit);
    buttons->addWidget(cancel);

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(gap * 2, gap * 2, gap * 2, gap * 2);
    root->setSpacing(gap * 2);
    root->addLayout(groups, 1);
    root->addLayout(buttons);
}

QList<int> LoginDialog::durationChoices()
{
    return QList<int>() << 5 << 10 << 30 << 60 << 120 << 240 << 480 << 24 * 60;
}

void LoginDialog::setUsers(const QList<UserRecord> &users)
{
    const QString previous = m_user->currentText();
    m_user->clear();
    for (int i = 0; i < users.size(); ++i) {
        m_user->addItem(users.at(i).name);
    }
    const int index = m_user->findText(previous);
    m_user->setCurrentIndex(index >= 0 ? index : 0);
    clearSecret();
}

QString LoginDialog::userName() const
{
    return m_user->currentText().trimmed();
}

QString LoginDialog::password() const
{
    return m_password->text();
}

void LoginDialog::clearSecret()
{
    m_password->clear();
}

int LoginDialog::durationMinutes() const
{
    const int id = m_durations->checkedId();
    return id > 0 ? id : kDefaultDurationMinutes;
}

void LoginDialog::setDurationMinutes(int minutes)
{
    QAbstractButton *button = m_durations->button(minutes);
    if (button == nullptr) {
        button = m_durations->button(kDefaultDurationMinutes);
    }
    if (button != nullptr) {
        button->setChecked(true);
    }
}

void LoginDialog::setDurationVisible(bool visible)
{
    m_durationBox->setVisible(visible);
    adjustSize();
}

void LoginDialog::showError(const QString &text)
{
    m_error->setText(text);
    m_error->setVisible(!text.isEmpty());
    clearSecret();
    m_password->setFocus();
}

void LoginDialog::onSubmit()
{
    m_error->hide();
    emit loginRequested();
}

} // namespace ui
} // namespace arp
