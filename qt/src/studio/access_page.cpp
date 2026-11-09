#include "access_page.h"

#include "studio_style.h"
#include "studio_ui.h"

#include <QEvent>
#include <QFormLayout>
#include <QLabel>
#include <QStringList>
#include <QVBoxLayout>

AccessPage::AccessPage(QWidget* parent)
    : QWidget(parent),
      m_user(nullptr),
      m_summary(nullptr),
      m_gap(nullptr),
      m_grant() {
    setObjectName(QString::fromLatin1("page.access"));
    QLabel* hint = new QLabel(
        StudioUi::tr("After login, menus follow the existing columns of CFGSYSUSER, CFGSYSUSERGROUP, and STDUSERGROUPAUTHORITY."),
        this);
    hint->setObjectName(QString::fromLatin1("access.hint"));
    hint->setWordWrap(true);

    m_user = new QLabel(StudioUi::tr("Not logged in"), this);
    m_user->setObjectName(QString::fromLatin1("access.user"));
    m_user->setWordWrap(true);

    m_summary = new QLabel(this);
    m_summary->setObjectName(QString::fromLatin1("access.summary"));
    m_summary->setWordWrap(true);

    m_gap = new QLabel(
        StudioUi::tr("Object-level permissions are not implemented: rows are not filtered by substation, bay, equipment, or point. Monitor and interlock bits only switch pages."),
        this);
    m_gap->setObjectName(QString::fromLatin1("access.gap"));
    m_gap->setWordWrap(true);

    QFormLayout* form = new QFormLayout;
    StudioStyle::polish(form);
    form->addRow(StudioUi::tr("Current user"), m_user);
    form->addRow(StudioUi::tr("Menu"), m_summary);

    QVBoxLayout* root = new QVBoxLayout(this);
    StudioStyle::polish(root);
    root->addWidget(hint);
    root->addLayout(form);
    root->addWidget(m_gap);
    root->addStretch(1);
    showGrant(MenuGrant());
}

void AccessPage::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() != QEvent::LanguageChange) {
        return;
    }
    QLabel* hint = findChild<QLabel*>(QString::fromLatin1("access.hint"));
    if (hint != nullptr) {
        hint->setText(StudioUi::tr("After login, menus follow the existing columns of CFGSYSUSER, CFGSYSUSERGROUP, and STDUSERGROUPAUTHORITY."));
    }
    if (m_gap != nullptr) {
        m_gap->setText(StudioUi::tr("Object-level permissions are not implemented: rows are not filtered by substation, bay, equipment, or point. Monitor and interlock bits only switch pages."));
    }
    QFormLayout* form = findChild<QFormLayout*>();
    if (form != nullptr) {
        QWidget* userLabel = form->labelForField(m_user);
        QWidget* menuLabel = form->labelForField(m_summary);
        if (userLabel != nullptr) {
            static_cast<QLabel*>(userLabel)->setText(StudioUi::tr("Current user"));
        }
        if (menuLabel != nullptr) {
            static_cast<QLabel*>(menuLabel)->setText(StudioUi::tr("Menu"));
        }
    }
    showGrant(m_grant);
}

void AccessPage::showGrant(const MenuGrant& grant) {
    m_grant = grant;
    if (!grant.loggedIn) {
        m_user->setText(StudioUi::tr("Not logged in"));
    } else if (grant.personName.trimmed().isEmpty()) {
        m_user->setText(StudioUi::tr("PERSONID=%1").arg(grant.personId));
    } else {
        m_user->setText(grant.personName);
    }
    QStringList lines;
    for (int page = 0; page < kStudioPageCount; ++page) {
        QString line = studioPageTitle(page) + StudioUi::tr(":");
        if (!grant.pages[page].visible) {
            line += StudioUi::tr("Hidden");
        } else if (grant.pages[page].writable) {
            line += StudioUi::tr("Visible, editable");
        } else {
            line += StudioUi::tr("Visible, read-only");
        }
        lines.append(line);
    }
    m_summary->setText(lines.join(QString::fromLatin1("\n")));
}
