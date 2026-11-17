#ifndef ARP_CLIENT_PICTURE_CHECK_H
#define ARP_CLIENT_PICTURE_CHECK_H

class QString;

namespace arp {
namespace client {

/* --pictures-check <arp_db_sqlite> <01_schema.sql>：
 * 运行画面从配置库读（docs/ui/sld-runtime.md 第 8 节）。临时 SQLite 库里放合成画面，
 * 核对起始画面、跳转按钮、返回、开始菜单的画面清单、没存过的画面的提示、
 * 本机记住上一次画面、库里没有画面时的提示。通过返回 0。 */
int runClientPicturesCheck(const QString &driver, const QString &schema);

} // namespace client
} // namespace arp

#endif
