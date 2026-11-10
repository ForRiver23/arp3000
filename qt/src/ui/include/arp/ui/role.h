#ifndef ARP_UI_ROLE_H
#define ARP_UI_ROLE_H

namespace arp {
namespace ui {

/* 登录角色，数值越大权限越高。与 CFGSYSUSER 等表的映射见 qt/src/ui/README.md，取值待配置库确认。 */
enum class Role {
    Anonymous,
    Monitor,
    Operator,
    Maintenance
};

inline int roleRank(Role role)
{
    return static_cast<int>(role);
}

} // namespace ui
} // namespace arp

#endif
