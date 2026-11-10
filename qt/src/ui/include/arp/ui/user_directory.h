#ifndef ARP_UI_USER_DIRECTORY_H
#define ARP_UI_USER_DIRECTORY_H

#include "arp/ui/role.h"

#include <QList>
#include <QString>

namespace arp {
namespace ui {

struct UserRecord {
    QString name;
    Role role;
    bool passwordRequired;
};

/* 用户目录接口。现在由内存实现提供样例用户；接入 CFGSYSUSER 后换成数据库实现，界面不变。 */
class UserDirectory {
public:
    virtual ~UserDirectory();

    virtual QList<UserRecord> users() const = 0;
    virtual bool authenticate(const QString &name, const QString &password,
                              Role *role, QString *error) const = 0;
};

} // namespace ui
} // namespace arp

#endif
