#include "store_user_directory.h"

#include "arp/studio/studio_store.h"
#include "studio_ui.h"

namespace arp {
namespace studio {

namespace {

const char kUsers[] = "CFGSYSUSER";
const char kGroups[] = "CFGSYSUSERGROUP";

/* 权限列：空和 0 都算没有权限，其余非零算有。 */
bool flagOf(const QString &value) {
    bool ok = false;
    const qlonglong number = value.trimmed().toLongLong(&ok);
    return ok && number != 0;
}

}  // namespace

StoreUserDirectory::StoreUserDirectory(const StudioStore *store) : m_store(store) {}

bool StoreUserDirectory::roleOf(int userRow, arp::ui::Role *role) const {
    const QString users = QLatin1String(kUsers);
    const QString groups = QLatin1String(kGroups);
    const int group = m_store->findRow(groups, QStringLiteral("ID"),
                                       m_store->cell(users, userRow, QStringLiteral("USERGROUPID")));
    if (group < 0) {
        return false;
    }
    const bool operate = flagOf(m_store->cell(users, userRow, QStringLiteral("ALLOWOPER"))) &&
                         flagOf(m_store->cell(groups, group, QStringLiteral("ALLOWOPER")));
    const bool monitor = flagOf(m_store->cell(users, userRow, QStringLiteral("ALLOWMON"))) &&
                         flagOf(m_store->cell(groups, group, QStringLiteral("ALLOWMON")));
    if (!operate && !monitor) {
        return false;
    }
    if (flagOf(m_store->cell(groups, group, QStringLiteral("SUPERUSERGROUP")))) {
        *role = arp::ui::Role::Maintenance;
    } else if (operate) {
        *role = arp::ui::Role::Operator;
    } else {
        *role = arp::ui::Role::Monitor;
    }
    return true;
}

QList<arp::ui::UserRecord> StoreUserDirectory::users() const {
    QList<arp::ui::UserRecord> out;
    const QString users = QLatin1String(kUsers);
    for (int r = 0; r < m_store->rowCount(users); ++r) {
        arp::ui::Role role = arp::ui::Role::Monitor;
        if (!roleOf(r, &role)) {
            continue;
        }
        arp::ui::UserRecord record;
        record.name = m_store->cell(users, r, QStringLiteral("PERSONNAME"));
        record.role = role;
        record.passwordRequired = !m_store->cell(users, r, QStringLiteral("PASSWORD")).isEmpty();
        out.append(record);
    }
    return out;
}

bool StoreUserDirectory::authenticate(const QString &name, const QString &password,
                                      arp::ui::Role *role, QString *error) const {
    const QString users = QLatin1String(kUsers);
    const int row = m_store->findRow(users, QStringLiteral("PERSONNAME"), name);
    arp::ui::Role decided = arp::ui::Role::Monitor;
    if (row < 0 || m_store->cell(users, row, QStringLiteral("PASSWORD")) != password) {
        if (error != nullptr) {
            *error = StudioUi::tr("用户名或口令错误");
        }
        return false;
    }
    if (!roleOf(row, &decided)) {
        if (error != nullptr) {
            *error = StudioUi::tr("用户已停用，不能登录");
        }
        return false;
    }
    if (role != nullptr) {
        *role = decided;
    }
    return true;
}

}  // namespace studio
}  // namespace arp
