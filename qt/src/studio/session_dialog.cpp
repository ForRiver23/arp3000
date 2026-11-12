#include "session_dialog.h"

#include "store.h"
#include "studio_ui.h"

#include <QEvent>

namespace arp {
namespace studio {

namespace {

QString groupName(const StudioStore* store, const QString& groupId) {
    const QString table = QLatin1String("CFGSYSUSERGROUP");
    const int count = store->rowCount(table);
    for (int row = 0; row < count; ++row) {
        if (store->cell(table, row, QLatin1String("ID")) == groupId) {
            return store->cell(table, row, QLatin1String("USERGROUPNAME")).trimmed();
        }
    }
    return QString();
}

}  // namespace

SessionDialog::SessionDialog(StudioStore* store, QWidget* parent)
    : arp::ui::LoginDialog(parent),
      m_store(store) {
    retranslateHeading();
    reload();
}

void SessionDialog::reload() {
    if (m_store == nullptr) {
        return;
    }
    QList<arp::ui::LoginChoice> choices;
    const QString table = QLatin1String("CFGSYSUSER");
    const int count = m_store->rowCount(table);
    for (int row = 0; row < count; ++row) {
        const QString id = m_store->cell(table, row, QLatin1String("PERSONID"));
        const QString name = m_store->cell(table, row, QLatin1String("PERSONNAME")).trimmed();
        const QString group = groupName(m_store, m_store->cell(table, row, QLatin1String("USERGROUPID")));
        arp::ui::LoginChoice choice;
        choice.key = id;
        choice.name = name.isEmpty() ? id : name;
        choice.detail = group.isEmpty() ? StudioUi::tr("人员编号 %1").arg(id) : StudioUi::tr("用户组：%1").arg(group);
        choice.passwordRequired = !m_store->cell(table, row, QLatin1String("PASSWORD")).trimmed().isEmpty();
        choices.append(choice);
    }
    setChoices(choices);
}

void SessionDialog::changeEvent(QEvent* event) {
    arp::ui::LoginDialog::changeEvent(event);
    if (event->type() == QEvent::LanguageChange) {
        retranslateHeading();
        reload();
    }
}

void SessionDialog::retranslateHeading() {
    setHeading(StudioUi::tr("arp3000 组态工具"), StudioUi::tr("登录后按用户组权限显示可以打开和修改的配置页。"));
    setHint(StudioUi::tr("未设置口令的用户留空。已设置口令时需要输入，输入不回显，也不写入记录。"));
}

}  // namespace studio
}  // namespace arp
