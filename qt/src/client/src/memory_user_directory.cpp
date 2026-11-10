#include "memory_user_directory.h"

#include <QByteArray>
#include <QCoreApplication>

namespace arp {
namespace client {

namespace {

QString maintenanceName()
{
    return QCoreApplication::translate("arp::client::MemoryUserDirectory", "维护");
}

QString monitorName()
{
    return QCoreApplication::translate("arp::client::MemoryUserDirectory", "监视");
}

QString operatorName()
{
    return QCoreApplication::translate("arp::client::MemoryUserDirectory", "值班员");
}

QString translated(const char *text)
{
    return QCoreApplication::translate("arp::client::MemoryUserDirectory", text);
}

} // namespace

MemoryUserDirectory::MemoryUserDirectory()
{
}

QString MemoryUserDirectory::operatorPasswordVariable()
{
    return QStringLiteral("ARP_CLIENT_SAMPLE_PASSWORD");
}

QList<arp::ui::UserRecord> MemoryUserDirectory::users() const
{
    QList<arp::ui::UserRecord> list;
    arp::ui::UserRecord maintenance = {maintenanceName(), arp::ui::Role::Maintenance, false};
    arp::ui::UserRecord monitor = {monitorName(), arp::ui::Role::Monitor, false};
    arp::ui::UserRecord operatorUser = {operatorName(), arp::ui::Role::Operator, true};
    list.append(maintenance);
    list.append(monitor);
    list.append(operatorUser);
    return list;
}

bool MemoryUserDirectory::authenticate(const QString &name, const QString &password,
                                       arp::ui::Role *role, QString *error) const
{
    const QString trimmed = name.trimmed();
    const QList<arp::ui::UserRecord> all = users();
    for (int i = 0; i < all.size(); ++i) {
        const arp::ui::UserRecord &user = all.at(i);
        if (user.name != trimmed) {
            continue;
        }
        if (!user.passwordRequired && !password.isEmpty()) {
            if (error != nullptr) {
                *error = translated("该用户未设置口令");
            }
            return false;
        }
        if (user.passwordRequired) {
            const QString sample = QString::fromUtf8(qgetenv("ARP_CLIENT_SAMPLE_PASSWORD"));
            if (sample.isEmpty()) {
                if (error != nullptr) {
                    *error = translated("值班员口令未配置：请设置环境变量 ARP_CLIENT_SAMPLE_PASSWORD");
                }
                return false;
            }
            if (password != sample) {
                if (error != nullptr) {
                    *error = translated("口令不正确");
                }
                return false;
            }
        }
        if (role != nullptr) {
            *role = user.role;
        }
        return true;
    }
    if (error != nullptr) {
        *error = translated("用户不存在");
    }
    return false;
}

} // namespace client
} // namespace arp
