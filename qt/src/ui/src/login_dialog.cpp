#include "arp/ui/login_dialog.h"

#include "arp/ui/icons.h"
#include "arp/ui/metrics.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/text_role.h"
#include "arp/ui/widgets.h"

#include <QButtonGroup>
#include <QComboBox>
#include <QCoreApplication>
#include <QFrame>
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

QString durationText(int minutes)
{
    if (minutes < 60) {
        return QCoreApplication::translate("arp::ui::LoginDialog", "%1分钟").arg(minutes);
    }
    return QCoreApplication::translate("arp::ui::LoginDialog", "%1小时").arg(minutes / 60);
}

const int kDefaultDurationMinutes = 24 * 60;
// 八个时长排两行四列：不留空格，两行正好与左边「用户名称」「用户密码」两行对齐。
const int kDurationColumns = 4;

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
    setWindowTitle(QCoreApplication::translate("arp::ui::LoginDialog", "用户登录窗口"));
    const int gap = Metrics::gap();

    m_user->setObjectName(QStringLiteral("login.user"));
    m_user->setEditable(true);
    m_user->setInsertPolicy(QComboBox::NoInsert);
    m_user->setMinimumContentsLength(12);
    m_password->setObjectName(QStringLiteral("login.password"));
    m_password->setEchoMode(QLineEdit::Password);

    QWidget *header = new QWidget(this);
    QHBoxLayout *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(0, 0, 0, gap);
    headerLayout->setSpacing(gap * 2);
    QLabel *badge = new QLabel(header);
    const int iconSide = fontMetrics().height() * 2;
    badge->setPixmap(Icons::icon(IconKind::User).pixmap(iconSide, iconSide));
    QVBoxLayout *titleCol = new QVBoxLayout;
    titleCol->setContentsMargins(0, 0, 0, 0);
    titleCol->setSpacing(gap / 2);
    QLabel *heading =
        new QLabel(QCoreApplication::translate("arp::ui::LoginDialog", "用户登录"), header);
    QFont headingFont = heading->font();
    headingFont.setBold(true);
    headingFont.setPointSize(headingFont.pointSize() + 2);
    heading->setFont(headingFont);
    QLabel *subtitle = new QLabel(
        QCoreApplication::translate("arp::ui::LoginDialog", "请选择或输入操作员账号及密码"),
        header);
    TextRoles::apply(subtitle, TextRole::Hint);
    titleCol->addWidget(heading);
    titleCol->addWidget(subtitle);
    headerLayout->addWidget(badge, 0, Qt::AlignVCenter);
    headerLayout->addLayout(titleCol, 1);

    QFrame *divider = new QFrame(this);
    divider->setFrameShape(QFrame::HLine);
    divider->setFrameShadow(QFrame::Plain);
    QPalette divPalette = divider->palette();
    divPalette.setColor(QPalette::WindowText, divPalette.color(QPalette::Mid));
    divider->setPalette(divPalette);

    QGroupBox *userBox =
        new QGroupBox(QCoreApplication::translate("arp::ui::LoginDialog", "账号信息"), this);
    // 两组的边距、行距一样，两行上下居中：左右两组的行对齐，下面不留一大块空白。
    QGridLayout *userGrid = new QGridLayout(userBox);
    userGrid->setContentsMargins(gap * 3, gap * 3, gap * 3, gap * 3);
    userGrid->setHorizontalSpacing(gap * 2);
    userGrid->setVerticalSpacing(gap * 3);
    QLabel *userLabel =
        new QLabel(QCoreApplication::translate("arp::ui::LoginDialog", "用户名称："), userBox);
    QLabel *passwordLabel =
        new QLabel(QCoreApplication::translate("arp::ui::LoginDialog", "用户密码："), userBox);
    userLabel->setBuddy(m_user);
    passwordLabel->setBuddy(m_password);
    userGrid->setRowStretch(0, 1);
    userGrid->addWidget(userLabel, 1, 0, Qt::AlignRight | Qt::AlignVCenter);
    userGrid->addWidget(m_user, 1, 1);
    userGrid->addWidget(passwordLabel, 2, 0, Qt::AlignRight | Qt::AlignVCenter);
    userGrid->addWidget(m_password, 2, 1);
    userGrid->setRowStretch(3, 1);
    userGrid->setColumnStretch(1, 1);
    // 口令框与用户名下拉同高同宽。
    m_password->setMinimumHeight(m_user->sizeHint().height());

    m_durationBox->setObjectName(QStringLiteral("login.durations"));
    m_durationBox->setTitle(QCoreApplication::translate("arp::ui::LoginDialog", "自动注销时长"));
    QGridLayout *durationGrid = new QGridLayout(m_durationBox);
    durationGrid->setContentsMargins(gap * 3, gap * 3, gap * 3, gap * 3);
    durationGrid->setHorizontalSpacing(gap * 4);
    durationGrid->setVerticalSpacing(gap * 3);
    const QList<int> choices = durationChoices();
    durationGrid->setRowStretch(0, 1);
    for (int i = 0; i < choices.size(); ++i) {
        QRadioButton *radio = new QRadioButton(durationText(choices.at(i)), m_durationBox);
        radio->setObjectName(QStringLiteral("login.duration.%1").arg(choices.at(i)));
        radio->setMinimumHeight(m_user->sizeHint().height());
        m_durations->addButton(radio, choices.at(i));
        durationGrid->addWidget(radio, 1 + i / kDurationColumns, i % kDurationColumns);
    }
    durationGrid->setRowStretch(1 + (choices.size() + kDurationColumns - 1) / kDurationColumns, 1);
    setDurationMinutes(kDefaultDurationMinutes);

    m_error->setObjectName(QStringLiteral("login.error"));
    m_error->setWordWrap(true);
    QPalette errorPalette = m_error->palette();
    errorPalette.setColor(QPalette::WindowText, StatusColors::paperForeground(StatusTone::Alarm, true));
    m_error->setPalette(errorPalette);
    m_error->hide();

    QPushButton *submit = new CommandButton(
        QCoreApplication::translate("arp::ui::LoginDialog", "确认"), CommandRole::Primary, this);
    submit->setObjectName(QStringLiteral("login.submit"));
    submit->setDefault(true);
    QPushButton *cancel = new CommandButton(
        QCoreApplication::translate("arp::ui::LoginDialog", "取消"), CommandRole::Cancel, this);
    cancel->setObjectName(QStringLiteral("login.cancel"));
    connect(submit, &QPushButton::clicked, this, &LoginDialog::onSubmit);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);

    QHBoxLayout *groups = new QHBoxLayout;
    groups->setSpacing(gap * 3);
    // 四列时长要的宽多一些：两组按 2:3 分宽。
    groups->addWidget(userBox, 2);
    groups->addWidget(m_durationBox, 3);

    QHBoxLayout *buttons = new QHBoxLayout;
    buttons->setSpacing(gap * 2);
    buttons->addStretch(1);
    buttons->addWidget(submit);
    buttons->addWidget(cancel);

    // 错误单独占一行、与窗口同宽：放在按钮左边时，隐藏了时长一组的窄窗口里只剩两三个字宽，
    // 一句话折成三行，把上面的输入框压扁。
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(gap * 3, gap * 3, gap * 3, gap * 3);
    root->setSpacing(gap * 2);
    root->addWidget(header);
    root->addWidget(divider);
    root->addLayout(groups, 1);
    root->addWidget(m_error);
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
    // 调用方每次打开前都会重设用户；上一次没登录成功留下的错误不带到这一次。
    m_error->hide();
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
    growToFit();
    clearSecret();
    m_password->setFocus();
}

void LoginDialog::growToFit()
{
    // 窗口已经显示时，多出一行错误不会自己长高，只会压扁上面的输入框；
    // 只长不缩，用户拉大过的窗口保持原样。
    if (layout() == nullptr) {
        return;
    }
    layout()->activate();
    const QSize need = sizeHint();
    if (need.width() > width() || need.height() > height()) {
        resize(qMax(width(), need.width()), qMax(height(), need.height()));
    }
}

void LoginDialog::onSubmit()
{
    m_error->hide();
    emit loginRequested();
}

} // namespace ui
} // namespace arp
