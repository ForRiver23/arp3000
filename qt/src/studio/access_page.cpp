#include "access_page.h"

#include "studio_style.h"
#include "studio_ui.h"

#include <QEvent>
#include <QFormLayout>
#include <QLabel>
#include <QStringList>
#include <QVBoxLayout>

namespace arp {
namespace studio {

AccessPage::AccessPage(QWidget* parent)
    : QWidget(parent),
      m_user(nullptr),
      m_summary(nullptr),
      m_gap(nullptr),
      m_grant() {
    setObjectName(QString::fromLatin1("page.access"));
    QLabel* hint = new QLabel(
        StudioUi::tr("登录后按用户、用户组和标准组权限的已有列切换功能菜单。"),
        this);
    hint->setObjectName(QString::fromLatin1("access.hint"));
    hint->setWordWrap(true);

    m_user = new QLabel(StudioUi::tr("未登录"), this);
    m_user->setObjectName(QString::fromLatin1("access.user"));
    m_user->setWordWrap(true);

    m_summary = new QLabel(this);
    m_summary->setObjectName(QString::fromLatin1("access.summary"));
    m_summary->setWordWrap(true);

    m_gap = new QLabel(
        StudioUi::tr("对象级权限未实现：不按厂站、间隔、设备或点过滤。监视权限位和五防权限位只作为页面开关。"),
        this);
    m_gap->setObjectName(QString::fromLatin1("access.gap"));
    m_gap->setWordWrap(true);

    QFormLayout* form = new QFormLayout;
    StudioStyle::polish(form);
    form->addRow(StudioUi::tr("当前用户"), m_user);
    form->addRow(StudioUi::tr("菜单"), m_summary);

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
        hint->setText(StudioUi::tr("登录后按用户、用户组和标准组权限的已有列切换功能菜单。"));
    }
    if (m_gap != nullptr) {
        m_gap->setText(StudioUi::tr("对象级权限未实现：不按厂站、间隔、设备或点过滤。监视权限位和五防权限位只作为页面开关。"));
    }
    QFormLayout* form = findChild<QFormLayout*>();
    if (form != nullptr) {
        QWidget* userLabel = form->labelForField(m_user);
        QWidget* menuLabel = form->labelForField(m_summary);
        if (userLabel != nullptr) {
            static_cast<QLabel*>(userLabel)->setText(StudioUi::tr("当前用户"));
        }
        if (menuLabel != nullptr) {
            static_cast<QLabel*>(menuLabel)->setText(StudioUi::tr("菜单"));
        }
    }
    showGrant(m_grant);
}

void AccessPage::showGrant(const MenuGrant& grant) {
    m_grant = grant;
    if (!grant.loggedIn) {
        m_user->setText(StudioUi::tr("未登录"));
    } else if (grant.personName.trimmed().isEmpty()) {
        m_user->setText(StudioUi::tr("人员编号=%1").arg(grant.personId));
    } else {
        m_user->setText(grant.personName);
    }
    QStringList lines;
    for (int page = 0; page < kStudioPageCount; ++page) {
        QString line = studioPageTitle(page) + StudioUi::tr("：");
        if (!grant.pages[page].visible) {
            line += StudioUi::tr("隐藏");
        } else if (grant.pages[page].writable) {
            line += StudioUi::tr("可见，可改");
        } else {
            line += StudioUi::tr("可见，只读");
        }
        lines.append(line);
    }
    m_summary->setText(lines.join(QString::fromLatin1("\n")));
}

}  // namespace studio
}  // namespace arp

