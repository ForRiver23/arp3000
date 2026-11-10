#ifndef ARP_STUDIO_SESSION_AUTH_H
#define ARP_STUDIO_SESSION_AUTH_H

#include <QString>

namespace arp {
namespace studio {

class StudioStore;

struct StudioLoginResult {
    StudioLoginResult()
        : accepted(false) {}

    bool accepted;
    QString personId;
    QString personName;
    QString groupId;
    QString error;
};

/* 对照 CFGSYSUSER 的人员名称、口令、用户组和已有权限列。
 * 口令只在这次校验里使用，不写入结果。 */
StudioLoginResult authenticateUser(StudioStore* store, const QString& personName, const QString& password);

/* 可选写入 USERLOGINFO、HTUSERLOG 里已有的列。没有这两张表时不新建。 */
void noteLogin(StudioStore* store, const StudioLoginResult& result);


}  // namespace studio
}  // namespace arp

#endif
