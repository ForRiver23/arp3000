#include "arp/ui/session.h"

namespace arp {
namespace ui {

Session::Session()
    : m_role(Role::Anonymous),
      m_loggedIn(false)
{
}

bool Session::isLoggedIn() const
{
    return m_loggedIn;
}

QString Session::userName() const
{
    return m_userName;
}

Role Session::role() const
{
    return m_role;
}

void Session::begin(const QString &userName, Role role)
{
    m_userName = userName;
    m_role = role;
    m_loggedIn = true;
}

void Session::end()
{
    m_userName.clear();
    m_role = Role::Anonymous;
    m_loggedIn = false;
}

bool Session::allows(Role required) const
{
    if (required == Role::Anonymous) {
        return true;
    }
    return m_loggedIn && roleRank(m_role) >= roleRank(required);
}

} // namespace ui
} // namespace arp
