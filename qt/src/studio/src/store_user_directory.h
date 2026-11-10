#ifndef ARP_STUDIO_STORE_USER_DIRECTORY_H
#define ARP_STUDIO_STORE_USER_DIRECTORY_H

#include "arp/ui/user_directory.h"

namespace arp {
namespace studio {

class StudioStore;

/*
 * 没有接配置库时（显示合成数据）用的用户目录：用户来自缓存里的 CFGSYSUSER 与 CFGSYSUSERGROUP，
 * 角色规则与 arp::operate::DbUserDirectory 相同（用户和组都允许才算允许，组 SUPERUSERGROUP 非零为维护）。
 * 合成数据里没有口令的用户用空口令登录；接库时一律用 DbUserDirectory。
 */
class StoreUserDirectory : public arp::ui::UserDirectory {
public:
    explicit StoreUserDirectory(const StudioStore *store);

    QList<arp::ui::UserRecord> users() const override;
    bool authenticate(const QString &name, const QString &password, arp::ui::Role *role,
                      QString *error) const override;

private:
    bool roleOf(int userRow, arp::ui::Role *role) const;

    const StudioStore *m_store;
};

}  // namespace studio
}  // namespace arp

#endif
