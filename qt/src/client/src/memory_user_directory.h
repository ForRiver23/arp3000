#ifndef ARP_CLIENT_MEMORY_USER_DIRECTORY_H
#define ARP_CLIENT_MEMORY_USER_DIRECTORY_H

#include "arp/ui/user_directory.h"

namespace arp {
namespace client {

/* 内存样例用户：维护、监视无口令；值班员的口令只从环境变量 ARP_CLIENT_SAMPLE_PASSWORD 读。
 * 接入 CFGSYSUSER 后换成数据库实现，这里的样例用户随之删除。 */
class MemoryUserDirectory : public arp::ui::UserDirectory {
public:
    MemoryUserDirectory();

    QList<arp::ui::UserRecord> users() const override;
    bool authenticate(const QString &name, const QString &password, arp::ui::Role *role,
                      QString *error) const override;

    static QString operatorPasswordVariable();
};

} // namespace client
} // namespace arp

#endif
