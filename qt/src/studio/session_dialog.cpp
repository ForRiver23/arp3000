#include "session_dialog.h"

#include "store.h"
#include "studio_style.h"
#include "studio_ui.h"

#include <QComboBox>
#include <QEvent>
#include <QFontMetrics>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QShowEvent>
#include <QSizePolicy>
#include <QVBoxLayout>

namespace arp {
namespace studio {

namespace {

class LoginHint : public QLabel {
public:
    explicit LoginHint(QWidget* parent)
        : QLabel(parent) {
        setWordWrap(true);
        setObjectName(QString::fromLatin1("login.hint"));
    }

    QSize sizeHint() const override {
        const int width = qMax(minimumWidth(), 1);
        const int height = qMax(heightForWidth(width), fontMetrics().height());
        return QSize(width, height);
    }

    QSize minimumSizeHint() const override {
        return sizeHint();
    }
};

}  // namespace

SessionDialog::SessionDialog(StudioStore* store, QWidget* parent)
    : QDialog(parent),
      m_store(store),
      m_hint(nullptr),
      m_userLabel(nullptr),
      m_passwordLabel(nullptr),
      m_stateLabel(nullptr),
      m_user(nullptr),
      m_password(nullptr),
      m_state(nullptr) {
    setObjectName(QString::fromLatin1("login.dialog"));
    setSizeGripEnabled(true);

    m_hint = new LoginHint(this);
    m_userLabel = new QLabel(this);
    m_userLabel->setObjectName(QString::fromLatin1("login.user.label"));
    m_passwordLabel = new QLabel(this);
    m_passwordLabel->setObjectName(QString::fromLatin1("login.password.label"));
    m_stateLabel = new QLabel(this);
    m_stateLabel->setObjectName(QString::fromLatin1("login.state.label"));
    m_user = new QComboBox(this);
    m_user->setObjectName(QString::fromLatin1("login.user"));
    m_user->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_user->setMinimumContentsLength(8);
    m_user->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_password = new QLineEdit(this);
    m_password->setObjectName(QString::fromLatin1("login.password"));
    m_password->setEchoMode(QLineEdit::Password);
    m_password->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_state = new QLabel(this);
    m_state->setObjectName(QString::fromLatin1("login.state"));
    m_state->setWordWrap(false);
    m_state->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_state->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_userLabel->setBuddy(m_user);
    m_passwordLabel->setBuddy(m_password);

    QFormLayout* form = new QFormLayout;
    form->setObjectName(QString::fromLatin1("login.form"));
    StudioStyle::polish(form);
    form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    form->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
    form->setRowWrapPolicy(QFormLayout::DontWrapRows);
    form->addRow(m_userLabel, m_user);
    form->addRow(m_passwordLabel, m_password);
    form->addRow(m_stateLabel, m_state);

    QPushButton* submit = new QPushButton(this);
    submit->setObjectName(QString::fromLatin1("login.submit"));
    submit->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
    QPushButton* cancel = new QPushButton(this);
    cancel->setObjectName(QString::fromLatin1("login.cancel"));
    cancel->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
    connect(submit, SIGNAL(clicked(bool)), this, SLOT(onSubmit()));
    connect(cancel, SIGNAL(clicked(bool)), this, SLOT(hide()));
    connect(m_user, SIGNAL(currentIndexChanged(int)), this, SLOT(onUserChanged()));

    QHBoxLayout* buttons = new QHBoxLayout;
    buttons->setObjectName(QString::fromLatin1("login.buttons"));
    StudioStyle::polish(buttons);
    buttons->addWidget(submit);
    buttons->addWidget(cancel);
    buttons->addStretch(1);

    QVBoxLayout* root = new QVBoxLayout(this);
    StudioStyle::polish(root);
    root->setSizeConstraint(QLayout::SetMinimumSize);
    root->addWidget(m_hint);
    root->addLayout(form);
    root->addLayout(buttons);
    retranslate();
    reload();
    fitToContents();
}

int SessionDialog::labelColumnWidth() const {
    const int user = StudioStyle::textWidth(StudioUi::tr("用户"));
    const int password = StudioStyle::textWidth(StudioUi::tr("口令"));
    const int state = StudioStyle::textWidth(StudioUi::tr("状态"));
    int width = user;
    if (password > width) {
        width = password;
    }
    if (state > width) {
        width = state;
    }
    return width + StudioStyle::gap();
}

void SessionDialog::retranslate() {
    setWindowTitle(StudioUi::tr("登录"));
    if (m_hint != nullptr) {
        m_hint->setText(StudioUi::tr("未设置口令的用户留空。已设置口令时需要输入，输入不回显，也不写入记录。"));
    }
    if (m_userLabel != nullptr) {
        m_userLabel->setText(StudioUi::tr("用户"));
    }
    if (m_passwordLabel != nullptr) {
        m_passwordLabel->setText(StudioUi::tr("口令"));
    }
    if (m_stateLabel != nullptr) {
        m_stateLabel->setText(StudioUi::tr("状态"));
    }
    QPushButton* submit = findChild<QPushButton*>(QString::fromLatin1("login.submit"));
    if (submit != nullptr) {
        submit->setText(StudioUi::tr("登录"));
        submit->setMinimumWidth(StudioStyle::textWidth(submit->text()) + StudioStyle::gap() * 4);
    }
    QPushButton* cancel = findChild<QPushButton*>(QString::fromLatin1("login.cancel"));
    if (cancel != nullptr) {
        cancel->setText(StudioUi::tr("取消"));
        cancel->setMinimumWidth(StudioStyle::textWidth(cancel->text()) + StudioStyle::gap() * 4);
    }
    const QFontMetrics metrics(font());
    const int control = metrics.height() + StudioStyle::gap() * 2;
    const int labels = labelColumnWidth();
    const int field = StudioStyle::fieldWidth();
    if (m_userLabel != nullptr) {
        m_userLabel->setMinimumWidth(labels);
        m_userLabel->setMinimumHeight(control);
    }
    if (m_passwordLabel != nullptr) {
        m_passwordLabel->setMinimumWidth(labels);
        m_passwordLabel->setMinimumHeight(control);
    }
    if (m_stateLabel != nullptr) {
        m_stateLabel->setMinimumWidth(labels);
        m_stateLabel->setMinimumHeight(control);
    }
    if (m_user != nullptr) {
        m_user->setMinimumWidth(field);
        m_user->setMinimumHeight(control);
    }
    if (m_password != nullptr) {
        m_password->setMinimumWidth(field);
        m_password->setMinimumHeight(control);
    }
    if (m_state != nullptr) {
        const int unset = StudioStyle::textWidth(StudioUi::tr("口令未设置"));
        const int set = StudioStyle::textWidth(StudioUi::tr("口令已设置"));
        m_state->setMinimumWidth(qMax(field, qMax(unset, set)));
        m_state->setMinimumHeight(control);
    }
    if (submit != nullptr) {
        submit->setMinimumHeight(control);
    }
    if (cancel != nullptr) {
        cancel->setMinimumHeight(control);
    }
    if (m_hint != nullptr) {
        m_hint->setMinimumWidth(labels + field + StudioStyle::gap() * 2);
    }
}

void SessionDialog::fitToContents() {
    retranslate();
    if (layout() != nullptr) {
        layout()->activate();
    }
    const QSize hint = sizeHint();
    if (hint.width() > 0 && hint.height() > 0) {
        setMinimumSize(hint);
        if (width() < hint.width() || height() < hint.height()) {
            resize(hint);
        }
    }
}

void SessionDialog::changeEvent(QEvent* event) {
    QDialog::changeEvent(event);
    if (event->type() != QEvent::LanguageChange) {
        return;
    }
    refreshState();
    fitToContents();
}

void SessionDialog::showEvent(QShowEvent* event) {
    QDialog::showEvent(event);
    fitToContents();
}

QSize SessionDialog::sizeHint() const {
    if (layout() == nullptr) {
        return QDialog::sizeHint();
    }
    const QSize hint = layout()->totalSizeHint();
    const QSize minimum = layout()->totalMinimumSize();
    const QSize fitted = hint.expandedTo(minimum);
    if (fitted.width() < 1 || fitted.height() < 1) {
        return QDialog::sizeHint();
    }
    return fitted;
}

QString SessionDialog::personName() const {
    if (m_user == nullptr) {
        return QString();
    }
    return m_user->currentText();
}

QString SessionDialog::password() const {
    if (m_password == nullptr) {
        return QString();
    }
    return m_password->text();
}

void SessionDialog::reload() {
    if (m_user == nullptr || m_store == nullptr) {
        return;
    }
    const QString previous = m_user->currentData().toString();
    m_user->blockSignals(true);
    m_user->clear();
    const int count = m_store->rowCount(QLatin1String("CFGSYSUSER"));
    for (int row = 0; row < count; ++row) {
        const QString id = m_store->cell(QLatin1String("CFGSYSUSER"), row, QLatin1String("PERSONID"));
        const QString name = m_store->cell(QLatin1String("CFGSYSUSER"), row, QLatin1String("PERSONNAME")).trimmed();
        const QString label = name.isEmpty() ? id : name;
        m_user->addItem(label, id);
    }
    int index = m_user->findData(previous);
    if (index < 0) {
        index = 0;
    }
    if (m_user->count() > 0) {
        m_user->setCurrentIndex(index);
    }
    m_user->blockSignals(false);
    clearSecret();
    refreshState();
}

void SessionDialog::clearSecret() {
    if (m_password != nullptr) {
        m_password->clear();
    }
}

void SessionDialog::onSubmit() {
    emit loginRequested();
}

void SessionDialog::onUserChanged() {
    refreshState();
}

void SessionDialog::refreshState() {
    if (m_state == nullptr) {
        return;
    }
    if (m_user == nullptr || m_store == nullptr || m_user->count() < 1) {
        m_state->setText(StudioUi::tr("口令未设置"));
        return;
    }
    const QString id = m_user->currentData().toString();
    QString stored;
    const int count = m_store->rowCount(QLatin1String("CFGSYSUSER"));
    for (int row = 0; row < count; ++row) {
        if (m_store->cell(QLatin1String("CFGSYSUSER"), row, QLatin1String("PERSONID")) == id) {
            stored = m_store->cell(QLatin1String("CFGSYSUSER"), row, QLatin1String("PASSWORD"));
            break;
        }
    }
    if (stored.trimmed().isEmpty()) {
        m_state->setText(StudioUi::tr("口令未设置"));
    } else {
        m_state->setText(StudioUi::tr("口令已设置"));
    }
}

}  // namespace studio
}  // namespace arp

