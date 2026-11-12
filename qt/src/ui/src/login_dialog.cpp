#include "arp/ui/login_dialog.h"

#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"
#include "arp/ui/widgets.h"

#include <QComboBox>
#include <QEvent>
#include <QFontMetrics>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPalette>
#include <QPushButton>
#include <QShowEvent>
#include <QVBoxLayout>

namespace arp {
namespace ui {

namespace {

const int kKeyRole = Qt::UserRole;
const int kPasswordRole = Qt::UserRole + 1;
const int kDetailRole = Qt::UserRole + 2;

void mute(QWidget *widget)
{
    QPalette palette = widget->palette();
    palette.setColor(QPalette::WindowText, Palette::muted());
    widget->setPalette(palette);
}

void fill(QWidget *widget, const QColor &color)
{
    widget->setAutoFillBackground(true);
    QPalette palette = widget->palette();
    palette.setColor(QPalette::Window, color);
    widget->setPalette(palette);
}

int textWidth(const QFontMetrics &metrics, const QString &text)
{
#if QT_VERSION >= QT_VERSION_CHECK(5, 11, 0)
    return metrics.horizontalAdvance(text);
#else
    return metrics.width(text);
#endif
}

} // namespace

LoginDialog::LoginDialog(QWidget *parent)
    : QDialog(parent),
      m_header(nullptr),
      m_title(nullptr),
      m_subtitle(nullptr),
      m_hint(nullptr),
      m_form(nullptr),
      m_userLabel(nullptr),
      m_passwordLabel(nullptr),
      m_stateLabel(nullptr),
      m_user(nullptr),
      m_detail(nullptr),
      m_password(nullptr),
      m_state(nullptr),
      m_error(nullptr),
      m_submit(nullptr),
      m_cancel(nullptr),
      m_customHeading(false),
      m_customHint(false)
{
    setObjectName(QStringLiteral("login.dialog"));
    setModal(true);
    const int gap = Metrics::gap();

    // 页头：左侧一条强调色竖条，右边是程序名和一句用途，底色比对话框略亮。
    m_header = new QFrame(this);
    m_header->setObjectName(QStringLiteral("login.header"));
    fill(m_header, Palette::panel());
    QFrame *accent = new QFrame(m_header);
    accent->setObjectName(QStringLiteral("login.accent"));
    fill(accent, Palette::accentBright());
    accent->setFixedWidth(gap);
    m_title = new QLabel(m_header);
    m_title->setObjectName(QStringLiteral("login.title"));
    m_title->setFont(Metrics::font(Metrics::titlePointSize(), true));
    m_subtitle = new QLabel(m_header);
    m_subtitle->setObjectName(QStringLiteral("login.subtitle"));
    m_subtitle->setWordWrap(true);
    mute(m_subtitle);
    QVBoxLayout *heading = new QVBoxLayout;
    heading->setContentsMargins(gap * 3, gap * 3, gap * 3, gap * 3);
    heading->setSpacing(gap);
    heading->addWidget(m_title);
    heading->addWidget(m_subtitle);
    QHBoxLayout *headerLayout = new QHBoxLayout(m_header);
    headerLayout->setContentsMargins(0, 0, 0, 0);
    headerLayout->setSpacing(0);
    headerLayout->addWidget(accent);
    headerLayout->addLayout(heading, 1);

    QWidget *body = new QWidget(this);
    body->setObjectName(QStringLiteral("login.body"));
    m_hint = new QLabel(body);
    m_hint->setObjectName(QStringLiteral("login.hint"));
    m_hint->setWordWrap(true);
    mute(m_hint);

    m_userLabel = new QLabel(body);
    m_userLabel->setObjectName(QStringLiteral("login.user.label"));
    m_passwordLabel = new QLabel(body);
    m_passwordLabel->setObjectName(QStringLiteral("login.password.label"));
    m_stateLabel = new QLabel(body);
    m_stateLabel->setObjectName(QStringLiteral("login.state.label"));
    m_user = new QComboBox(body);
    m_user->setObjectName(QStringLiteral("login.user"));
    m_user->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_user->setMinimumContentsLength(8);
    m_user->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_detail = new QLabel(body);
    m_detail->setObjectName(QStringLiteral("login.detail"));
    m_detail->setFont(Metrics::font(Metrics::smallPointSize()));
    mute(m_detail);
    m_password = new QLineEdit(body);
    m_password->setObjectName(QStringLiteral("login.password"));
    m_password->setEchoMode(QLineEdit::Password);
    m_password->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_state = new QLabel(body);
    m_state->setObjectName(QStringLiteral("login.state"));
    m_state->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_userLabel->setBuddy(m_user);
    m_passwordLabel->setBuddy(m_password);

    m_form = new QFormLayout;
    m_form->setObjectName(QStringLiteral("login.form"));
    m_form->setContentsMargins(0, 0, 0, 0);
    m_form->setHorizontalSpacing(gap * 3);
    m_form->setVerticalSpacing(gap * 2);
    m_form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_form->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    m_form->setRowWrapPolicy(QFormLayout::DontWrapRows);
    m_form->addRow(m_userLabel, m_user);
    m_form->addRow(QString(), m_detail);
    m_form->addRow(m_passwordLabel, m_password);
    m_form->addRow(m_stateLabel, m_state);

    // 核对失败的原因：告警色底，只在失败后出现，改选用户或重新输入口令时消失。
    m_error = new StatusLabel(QString(), body);
    m_error->setObjectName(QStringLiteral("login.error"));
    m_error->setWordWrap(true);
    m_error->setMargin(gap * 2);
    m_error->setTone(StatusTone::Alarm, true);
    m_error->hide();

    m_submit = new CommandButton(QString(), CommandRole::Primary, body);
    m_submit->setObjectName(QStringLiteral("login.submit"));
    m_submit->setDefault(true);
    m_cancel = new QPushButton(body);
    m_cancel->setObjectName(QStringLiteral("login.cancel"));
    m_cancel->setAutoDefault(false);
    QHBoxLayout *buttons = new QHBoxLayout;
    buttons->setObjectName(QStringLiteral("login.buttons"));
    buttons->setContentsMargins(0, gap, 0, 0);
    buttons->setSpacing(gap * 2);
    buttons->addStretch(1);
    buttons->addWidget(m_submit);
    buttons->addWidget(m_cancel);

    QVBoxLayout *bodyLayout = new QVBoxLayout(body);
    bodyLayout->setContentsMargins(gap * 4, gap * 3, gap * 4, gap * 4);
    bodyLayout->setSpacing(gap * 3);
    bodyLayout->addWidget(m_hint);
    bodyLayout->addLayout(m_form);
    bodyLayout->addWidget(m_error);
    bodyLayout->addLayout(buttons);

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    root->setSizeConstraint(QLayout::SetMinimumSize);
    root->addWidget(m_header);
    root->addWidget(body);

    connect(m_submit, &QPushButton::clicked, this, &LoginDialog::onSubmit);
    connect(m_cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(m_user, SIGNAL(currentIndexChanged(int)), this, SLOT(onUserChanged()));
    connect(m_password, &QLineEdit::textEdited, this, &LoginDialog::onSecretEdited);

    retranslate();
    refreshState();
    fitToContents();
}

void LoginDialog::setHeading(const QString &title, const QString &subtitle)
{
    m_titleText = title;
    m_subtitleText = subtitle;
    m_customHeading = true;
    retranslate();
    fitToContents();
}

void LoginDialog::setHint(const QString &hint)
{
    m_hintText = hint;
    m_customHint = true;
    retranslate();
    fitToContents();
}

void LoginDialog::setChoices(const QList<LoginChoice> &choices)
{
    const QVariant previous = currentKey();
    m_user->blockSignals(true);
    m_user->clear();
    for (int i = 0; i < choices.size(); ++i) {
        const LoginChoice &choice = choices.at(i);
        m_user->addItem(choice.name);
        const int index = m_user->count() - 1;
        m_user->setItemData(index, choice.key, kKeyRole);
        m_user->setItemData(index, choice.passwordRequired, kPasswordRole);
        m_user->setItemData(index, choice.detail, kDetailRole);
        m_user->setItemData(index, choice.detail, Qt::ToolTipRole);
    }
    int index = previous.isValid() ? m_user->findData(previous, kKeyRole) : -1;
    if (index < 0) {
        index = 0;
    }
    if (m_user->count() > 0) {
        m_user->setCurrentIndex(index);
    }
    m_user->blockSignals(false);
    clearSecret();
    clearError();
    refreshState();
}

QString LoginDialog::personName() const
{
    return m_user->currentText();
}

QVariant LoginDialog::currentKey() const
{
    return m_user->count() > 0 ? m_user->currentData(kKeyRole) : QVariant();
}

bool LoginDialog::passwordRequired() const
{
    return m_user->count() > 0 && m_user->currentData(kPasswordRole).toBool();
}

QString LoginDialog::password() const
{
    return m_password->text();
}

void LoginDialog::clearSecret()
{
    m_password->clear();
}

void LoginDialog::showError(const QString &text)
{
    clearSecret();
    m_error->setText(text);
    m_error->setTone(StatusTone::Alarm, true);
    m_error->show();
    if (passwordRequired()) {
        m_password->setFocus();
    } else {
        m_user->setFocus();
    }
    fitToContents();
}

void LoginDialog::clearError()
{
    if (m_error->isHidden() && m_error->text().isEmpty()) {
        return;
    }
    m_error->clear();
    m_error->hide();
    fitToContents();
}

QString LoginDialog::errorText() const
{
    return m_error->isHidden() ? QString() : m_error->text();
}

QSize LoginDialog::sizeHint() const
{
    if (layout() == nullptr) {
        return QDialog::sizeHint();
    }
    const QSize fitted = layout()->totalSizeHint().expandedTo(layout()->totalMinimumSize());
    if (fitted.width() < 1 || fitted.height() < 1) {
        return QDialog::sizeHint();
    }
    return fitted;
}

void LoginDialog::changeEvent(QEvent *event)
{
    QDialog::changeEvent(event);
    if (event->type() == QEvent::LanguageChange) {
        retranslate();
        refreshState();
        fitToContents();
    }
}

void LoginDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    fitToContents();
    if (passwordRequired()) {
        m_password->setFocus();
    } else {
        m_submit->setFocus();
    }
}

void LoginDialog::onUserChanged()
{
    clearSecret();
    clearError();
    refreshState();
}

void LoginDialog::onSubmit()
{
    if (m_user->count() < 1) {
        return;
    }
    emit loginRequested();
}

void LoginDialog::onSecretEdited()
{
    clearError();
}

void LoginDialog::retranslate()
{
    setWindowTitle(tr("登录"));
    m_title->setText(m_customHeading ? m_titleText : tr("登录"));
    m_subtitle->setText(m_customHeading ? m_subtitleText : QString());
    m_subtitle->setVisible(!m_subtitle->text().isEmpty());
    m_hint->setText(m_customHint ? m_hintText : tr("未设置口令的用户留空。已设置口令时需要输入，输入不回显。"));
    m_userLabel->setText(tr("用户"));
    m_passwordLabel->setText(tr("口令"));
    m_stateLabel->setText(tr("状态"));
    m_submit->setText(tr("登录"));
    m_cancel->setText(tr("取消"));

    // 宽高按字体量出：字段至少容得下 20 个数字，也不窄于 32 个平均字宽，按钮左右各留四格。
    const QFontMetrics metrics(font());
    const int gap = Metrics::gap();
    const int control = metrics.height() + gap * 2;
    const int field = qMax(textWidth(metrics, QString(20, QLatin1Char('0'))), metrics.averageCharWidth() * 32);
    m_user->setMinimumWidth(field);
    m_user->setMinimumHeight(control);
    m_password->setMinimumWidth(field);
    m_password->setMinimumHeight(control);
    const int stateWidth = qMax(textWidth(metrics, tr("口令未设置")), textWidth(metrics, tr("口令已设置")));
    m_state->setMinimumWidth(stateWidth);
    m_state->setMinimumHeight(control);
    QLabel *labels[] = {m_userLabel, m_passwordLabel, m_stateLabel};
    int labelWidth = 0;
    for (int i = 0; i < 3; ++i) {
        labelWidth = qMax(labelWidth, textWidth(metrics, labels[i]->text()));
    }
    for (int i = 0; i < 3; ++i) {
        labels[i]->setMinimumWidth(labelWidth);
        labels[i]->setMinimumHeight(control);
    }
    QPushButton *buttons[] = {m_submit, m_cancel};
    for (int i = 0; i < 2; ++i) {
        buttons[i]->setMinimumWidth(textWidth(metrics, buttons[i]->text()) + gap * 8);
        buttons[i]->setMinimumHeight(control + gap);
    }
    const int bodyWidth = labelWidth + gap * 3 + field;
    m_hint->setMinimumWidth(bodyWidth);
    m_error->setMinimumWidth(bodyWidth);
    m_subtitle->setMinimumWidth(bodyWidth);
}

void LoginDialog::refreshState()
{
    const bool needed = passwordRequired();
    m_password->setEnabled(needed);
    m_password->setPlaceholderText(needed ? tr("输入口令") : tr("未设置口令，直接登录"));
    m_state->setText(needed ? tr("口令已设置") : tr("口令未设置"));
    const QString detail = m_user->count() > 0 ? m_user->currentData(kDetailRole).toString() : QString();
    m_detail->setText(detail);
    m_detail->setVisible(!detail.isEmpty());
    if (QWidget *spacer = m_form->labelForField(m_detail)) {
        spacer->setVisible(!detail.isEmpty());
    }
    m_submit->setEnabled(m_user->count() > 0);
}

void LoginDialog::fitToContents()
{
    if (layout() == nullptr) {
        return;
    }
    layout()->activate();
    const QSize hint = sizeHint();
    if (hint.width() > 0 && hint.height() > 0) {
        setMinimumSize(hint);
        resize(hint);
    }
}

} // namespace ui
} // namespace arp
