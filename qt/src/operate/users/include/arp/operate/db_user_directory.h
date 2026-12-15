#ifndef ARP_OPERATE_DB_USER_DIRECTORY_H
#define ARP_OPERATE_DB_USER_DIRECTORY_H

#include "arp/operate/users_export.h"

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
class ARP_OPERATE_USERS_EXPORT DbUserDirectory : public ui::UserDirectory {
public:
    /* allowEmptyPassword 只在本地示例库模式开启；生产配置库一律为 false，空口令账号不可登录。 */
    explicit DbUserDirectory(db::Database *database, bool allowEmptyPassword = false);

    /* 能登录的用户：至少有一项操作或监视权限（生产库还要求有口令）。按 PERSONID 升序。 */
    QList<ui::UserRecord> users() const override;

    /* 比对失败（用户不存在、口令错误、生产库里没有口令）一律返回「用户名或口令错误」，错误信息不带口令。 */
    bool authenticate(const QString &name, const QString &password,
                      ui::Role *role, QString *error) const override;

    /* 写入用户登录/注销记录（USERLOGINFO 与 HTUSERLOG）；失败只写日志，不阻断登录注销。 */
    void recordLogin(const QString &name) const override;
    void recordLogout(const QString &name, bool timedOut = false) const override;

    /* 直接写一条登录（loggedIn=true）或注销（loggedIn=false）记录，返回是否写库成功。 */
    bool writeLoginLog(const QString &name, bool loggedIn, bool timedOut = false,
                       QString *error = nullptr) const;

    /* 加盐迭代 SHA-256 口令摘要（66 字节 ASCII，适配 CFGSYSUSER.PASSWORD VARCHAR2(80)），及兼容旧明文的常量时间校验。 */
    static QString hashPassword(const QString &plain);
    static bool verifyPassword(const QString &stored, const QString &candidate);

private:
    db::Database *m_database;
    bool m_allowEmptyPassword;
};

} // namespace operate
} // namespace arp

#endif  // ARP_OPERATE_DB_USER_DIRECTORY_H
