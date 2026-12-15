#include "duty_people.h"

#include "arp/ui/role.h"
#include "arp/ui/session.h"
#include "arp/ui/user_directory.h"

#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>

namespace arp {
namespace client {

DutyPeopleBox::DutyPeopleBox(const ui::Session *session, const ui::UserDirectory *directory,
                             bool withWatch, QWidget *parent)
    : QGroupBox(tr("人员"), parent),
      m_session(session),
      m_directory(directory),
      m_operatorLabel(new QLabel(tr("操作人："), this)),
      m_operatorPasswordLabel(new QLabel(tr("操作人口令："), this)),
      m_operator(new QLabel(this)),
      m_operatorPassword(new QLineEdit(this)),
      m_supervisor(new QComboBox(this)),
      m_supervisorPassword(new QLineEdit(this)),
      m_watch(nullptr) {
    setObjectName(QStringLiteral("people.box"));
    m_operator->setObjectName(QStringLiteral("people.operator"));
    m_operatorPassword->setObjectName(QStringLiteral("people.operatorPassword"));
    m_operatorPassword->setEchoMode(QLineEdit::Password);
    m_supervisor->setObjectName(QStringLiteral("people.supervisor"));
    m_supervisor->setEditable(true);
    m_supervisorPassword->setObjectName(QStringLiteral("people.supervisorPassword"));
    m_supervisorPassword->setEchoMode(QLineEdit::Password);
    QFormLayout *form = new QFormLayout(this);
    form->addRow(m_operatorLabel, m_operator);
    form->addRow(m_operatorPasswordLabel, m_operatorPassword);
    form->addRow(tr("监护人："), m_supervisor);
    form->addRow(tr("监护人口令："), m_supervisorPassword);
    if (withWatch) {
        m_watch = new QComboBox(this);
        m_watch->setObjectName(QStringLiteral("people.watch"));
        m_watch->setEditable(true);
        form->addRow(tr("值班负责人："), m_watch);
    }
    refreshUsers();
}

void DutyPeopleBox::refreshUsers() {
    m_operatorPassword->clear();
    m_supervisorPassword->clear();
    const bool loggedIn = m_session != nullptr && m_session->isLoggedIn();
    m_operator->setText(loggedIn ? m_session->userName() : tr("未登录"));
    const QString keep = m_supervisor->currentText();
    m_supervisor->clear();
    if (m_watch != nullptr) {
        m_watch->clear();
        m_watch->addItem(QString());
    }
    const QList<ui::UserRecord> users =
        m_directory != nullptr ? m_directory->users() : QList<ui::UserRecord>();
    for (int i = 0; i < users.size(); ++i) {
        if (ui::roleRank(users.at(i).role) < ui::roleRank(ui::Role::Operator)) {
            continue;
        }
        if (!loggedIn || users.at(i).name != m_session->userName()) {
            m_supervisor->addItem(users.at(i).name);
        }
        if (m_watch != nullptr) {
            m_watch->addItem(users.at(i).name);
        }
    }
    m_supervisor->setCurrentText(keep);
}

QString DutyPeopleBox::operatorName() const {
    return m_session != nullptr && m_session->isLoggedIn() ? m_session->userName() : QString();
}

QString DutyPeopleBox::supervisorName() const { return m_supervisor->currentText().trimmed(); }

QString DutyPeopleBox::watchName() const {
    return m_watch != nullptr ? m_watch->currentText().trimmed() : QString();
}

void DutyPeopleBox::fill(const QString &operatorPassword, const QString &supervisor,
                         const QString &supervisorPassword, const QString &watch) {
    m_operatorPassword->setText(operatorPassword);
    m_supervisor->setCurrentText(supervisor);
    m_supervisorPassword->setText(supervisorPassword);
    if (m_watch != nullptr) {
        m_watch->setCurrentText(watch);
    }
}

void DutyPeopleBox::setOperatorTitle(const QString &title) {
    m_operatorLabel->setText(tr("%1：").arg(title));
    m_operatorPasswordLabel->setText(tr("%1口令：").arg(title));
}

void DutyPeopleBox::setSupervisorEnabled(bool enabled) {
    m_supervisor->setEnabled(enabled);
    m_supervisorPassword->setEnabled(enabled);
    if (!enabled) {
        m_supervisorPassword->clear();
    }
}

bool DutyPeopleBox::verifyOperator(QString *error) {
    QString reason;
    ui::Role role = ui::Role::Anonymous;
    const QString operatorName = this->operatorName();
    if (operatorName.isEmpty() || m_directory == nullptr) {
        reason = tr("请先登录");
    } else if (m_session == nullptr || !m_session->allows(ui::Role::Operator)) {
        reason = tr("%1 没有操作权限").arg(operatorName);
    } else if (!m_directory->authenticate(operatorName, m_operatorPassword->text(), &role,
                                          &reason)) {
        reason = tr("%1口令不对：%2")
                     .arg(m_operatorLabel->text().remove(QStringLiteral("：")))
                     .arg(reason);
    } else if (ui::roleRank(role) < ui::roleRank(ui::Role::Operator)) {
        reason = tr("%1 没有操作权限").arg(operatorName);
    }
    m_operatorPassword->clear();
    if (!reason.isEmpty() && error != nullptr) {
        *error = reason;
    }
    return reason.isEmpty();
}

bool DutyPeopleBox::verify(QString *error) {
    QString reason;
    ui::Role role = ui::Role::Anonymous;
    const QString operatorName = this->operatorName();
    const QString supervisor = supervisorName();
    if (operatorName.isEmpty() || m_directory == nullptr) {
        reason = tr("请先登录");
    } else if (m_session == nullptr || !m_session->allows(ui::Role::Operator)) {
        reason = tr("%1 没有操作权限").arg(operatorName);
    } else if (!m_directory->authenticate(operatorName, m_operatorPassword->text(), &role,
                                          &reason)) {
        reason = tr("操作人口令不对：%1").arg(reason);
    } else if (ui::roleRank(role) < ui::roleRank(ui::Role::Operator)) {
        reason = tr("%1 没有操作权限").arg(operatorName);
    } else if (supervisor.isEmpty()) {
        reason = tr("请选择监护人");
    } else if (supervisor == operatorName) {
        reason = tr("监护人不能是操作人本人");
    } else if (!m_directory->authenticate(supervisor, m_supervisorPassword->text(), &role,
                                          &reason)) {
        reason = tr("监护人口令不对：%1").arg(reason);
    } else if (ui::roleRank(role) < ui::roleRank(ui::Role::Operator)) {
        reason = tr("%1 没有监护权限").arg(supervisor);
    }
    m_operatorPassword->clear();
    m_supervisorPassword->clear();
    if (!reason.isEmpty() && error != nullptr) {
        *error = reason;
    }
    return reason.isEmpty();
}

}  // namespace client
}  // namespace arp
