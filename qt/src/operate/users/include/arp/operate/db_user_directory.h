#ifndef ARP_OPERATE_DB_USER_DIRECTORY_H
#define ARP_OPERATE_DB_USER_DIRECTORY_H

#include "arp/ui/user_directory.h"

namespace arp {

namespace db {
class Database;
}

namespace operate {

/*
 * 用户目录的数据库实现：用户来自 CFGSYSUSER，权限来自它所在的 CFGSYSUSERGROUP。
 * 口令按库里的原样比对（NS3000 的登录比对就是这样，见 README）。
 * 本类不持有连接，传入的 Database 必须已经打开，并且比本对象活得久。
 */
class DbUserDirectory : public ui::UserDirectory {
public:
    explicit DbUserDirectory(db::Database *database);

    /* 能登录的用户：有口令、且至少有一项操作或监视权限。按 PERSONID 升序。 */
    QList<ui::UserRecord> users() const;

    /* 比对失败（用户不存在、口令错误、库里没有口令）一律返回「用户名或口令错误」，错误信息不带口令。 */
    bool authenticate(const QString &name, const QString &password,
                      ui::Role *role, QString *error) const;

private:
    db::Database *m_database;
};

} // namespace operate
} // namespace arp

#endif  // ARP_OPERATE_DB_USER_DIRECTORY_H
