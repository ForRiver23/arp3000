#include "arp/ui/user_directory.h"

namespace arp {
namespace ui {

UserDirectory::~UserDirectory()
{
}

void UserDirectory::recordLogin(const QString &name) const
{
    Q_UNUSED(name);
}

void UserDirectory::recordLogout(const QString &name, bool timedOut) const
{
    Q_UNUSED(name);
    Q_UNUSED(timedOut);
}

} // namespace ui
} // namespace arp
