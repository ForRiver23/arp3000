#include "arp/ui/role.h"

#include <QCoreApplication>

namespace arp {
namespace ui {

QString roleTitle(Role role)
{
    switch (role) {
    case Role::Monitor:
        return QCoreApplication::translate("arp::ui::Role", "监视");
    case Role::Operator:
        return QCoreApplication::translate("arp::ui::Role", "值班");
    case Role::Maintenance:
        return QCoreApplication::translate("arp::ui::Role", "维护");
    case Role::Anonymous:
        break;
    }
    return QCoreApplication::translate("arp::ui::Role", "未登录");
}

} // namespace ui
} // namespace arp
