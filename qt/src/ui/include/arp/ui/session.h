#ifndef ARP_UI_SESSION_H
#define ARP_UI_SESSION_H

#include "arp/ui/export.h"

#include "arp/ui/role.h"

#include <QString>

namespace arp {
namespace ui {

/* 当前会话：谁登录、什么角色。页面是否可见、是否可创建都由它判断。 */
class ARP_UI_EXPORT Session {
public:
    Session();

    bool isLoggedIn() const;
    QString userName() const;
    Role role() const;
    void begin(const QString &userName, Role role);
    void end();

    /* 匿名页总是允许；其余页要求已登录且角色不低于要求。 */
    bool allows(Role required) const;

private:
    QString m_userName;
    Role m_role;
    bool m_loggedIn;
};

} // namespace ui
} // namespace arp

#endif
