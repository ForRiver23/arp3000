#include "access_page.h"

#include "studio_style.h"
#include "textutil.h"

#include <QFormLayout>
#include <QLabel>
#include <QStringList>
#include <QVBoxLayout>

AccessPage::AccessPage(QWidget* parent)
    : QWidget(parent),
      m_user(nullptr),
      m_summary(nullptr),
      m_gap(nullptr) {
    setObjectName(QString::fromLatin1("page.access"));
    QLabel* hint = new QLabel(
        zh("登录后按 CFGSYSUSER、CFGSYSUSERGROUP、STDUSERGROUPAUTHORITY 的已有列切换功能菜单。"),
        this);
    hint->setWordWrap(true);

    m_user = new QLabel(zh("未登录"), this);
    m_user->setObjectName(QString::fromLatin1("access.user"));
    m_user->setWordWrap(true);

    m_summary = new QLabel(this);
    m_summary->setObjectName(QString::fromLatin1("access.summary"));
    m_summary->setWordWrap(true);

    m_gap = new QLabel(
        zh("对象级权限未实现：不按厂站、间隔、设备或点过滤。监视权限位和五防权限位只作为页面开关。"),
        this);
    m_gap->setObjectName(QString::fromLatin1("access.gap"));
    m_gap->setWordWrap(true);

    QFormLayout* form = new QFormLayout;
    StudioStyle::polish(form);
    form->addRow(zh("当前用户"), m_user);
    form->addRow(zh("菜单"), m_summary);

    QVBoxLayout* root = new QVBoxLayout(this);
    StudioStyle::polish(root);
    root->addWidget(hint);
    root->addLayout(form);
    root->addWidget(m_gap);
    root->addStretch(1);
    showGrant(MenuGrant());
}

void AccessPage::showGrant(const MenuGrant& grant) {
    if (!grant.loggedIn) {
        m_user->setText(zh("未登录"));
    } else if (grant.personName.trimmed().isEmpty()) {
        m_user->setText(zh("PERSONID=%1").arg(grant.personId));
    } else {
        m_user->setText(grant.personName);
    }
    QStringList lines;
    for (int page = 0; page < kStudioPageCount; ++page) {
        QString line = studioPageTitle(page) + zh("：");
        if (!grant.pages[page].visible) {
            line += zh("隐藏");
        } else if (grant.pages[page].writable) {
            line += zh("可见，可改");
        } else {
            line += zh("可见，只读");
        }
        lines.append(line);
    }
    m_summary->setText(lines.join(QString::fromLatin1("\n")));
}
