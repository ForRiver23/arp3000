#include "session_dialog.h"

#include "field_rules.h"
#include "store.h"
#include "studio_style.h"
#include "studio_ui.h"

#include <QComboBox>
#include <QEvent>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

SessionDialog::SessionDialog(StudioStore* store, QWidget* parent)
    : QDialog(parent),
      m_store(store),
      m_user(nullptr),
      m_password(nullptr),
      m_state(nullptr) {
    setObjectName(QString::fromLatin1("login.dialog"));
    setWindowTitle(StudioUi::tr("登录"));

    QLabel* hint = new QLabel(
        StudioUi::tr("未设置口令的用户留空。已设置口令时需要输入，输入不回显，也不写入记录。"),
        this);
    hint->setObjectName(QString::fromLatin1("login.hint"));
    hint->setWordWrap(true);

    m_user = new QComboBox(this);
    m_user->setObjectName(QString::fromLatin1("login.user"));
    m_password = new QLineEdit(this);
    m_password->setObjectName(QString::fromLatin1("login.password"));
    m_password->setEchoMode(QLineEdit::Password);
    m_state = new QLabel(this);
    m_state->setObjectName(QString::fromLatin1("login.state"));

    QFormLayout* form = new QFormLayout;
    StudioStyle::polish(form);
    form->addRow(StudioUi::tr("用户"), m_user);
    form->addRow(StudioUi::tr("口令状态"), m_state);
    form->addRow(StudioUi::tr("口令"), m_password);

    QPushButton* submit = new QPushButton(StudioUi::tr("登录"), this);
    submit->setObjectName(QString::fromLatin1("login.submit"));
    QPushButton* cancel = new QPushButton(StudioUi::tr("取消"), this);
    cancel->setObjectName(QString::fromLatin1("login.cancel"));
    connect(submit, SIGNAL(clicked(bool)), this, SLOT(onSubmit()));
    connect(cancel, SIGNAL(clicked(bool)), this, SLOT(hide()));
    connect(m_user, SIGNAL(currentIndexChanged(int)), this, SLOT(onUserChanged()));

    QHBoxLayout* buttons = new QHBoxLayout;
    StudioStyle::polish(buttons);
    buttons->addWidget(submit);
    buttons->addWidget(cancel);
    buttons->addStretch(1);

    QVBoxLayout* root = new QVBoxLayout(this);
    StudioStyle::polish(root);
    root->addWidget(hint);
    root->addLayout(form);
    root->addLayout(buttons);
    reload();
}

void SessionDialog::changeEvent(QEvent* event) {
    QDialog::changeEvent(event);
    if (event->type() != QEvent::LanguageChange) {
        return;
    }
    setWindowTitle(StudioUi::tr("登录"));
    QLabel* hint = findChild<QLabel*>(QString::fromLatin1("login.hint"));
    if (hint != nullptr) {
        hint->setText(StudioUi::tr("未设置口令的用户留空。已设置口令时需要输入，输入不回显，也不写入记录。"));
    }
    QPushButton* submit = findChild<QPushButton*>(QString::fromLatin1("login.submit"));
    if (submit != nullptr) {
        submit->setText(StudioUi::tr("登录"));
    }
    QPushButton* cancel = findChild<QPushButton*>(QString::fromLatin1("login.cancel"));
    if (cancel != nullptr) {
        cancel->setText(StudioUi::tr("取消"));
    }
    QFormLayout* form = findChild<QFormLayout*>();
    if (form != nullptr) {
        QWidget* userLabel = form->labelForField(m_user);
        QWidget* stateLabel = form->labelForField(m_state);
        QWidget* passwordLabel = form->labelForField(m_password);
        if (userLabel != nullptr) {
            static_cast<QLabel*>(userLabel)->setText(StudioUi::tr("用户"));
        }
        if (stateLabel != nullptr) {
            static_cast<QLabel*>(stateLabel)->setText(StudioUi::tr("口令状态"));
        }
        if (passwordLabel != nullptr) {
            static_cast<QLabel*>(passwordLabel)->setText(StudioUi::tr("口令"));
        }
    }
    refreshState();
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
        m_state->setText(StudioUi::tr("未设置"));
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
    m_state->setText(passwordDisplay(stored));
}
