#ifndef ARP_UI_SESSION_CHANNEL_H
#define ARP_UI_SESSION_CHANNEL_H

#include "arp/ui/export.h"

#include "arp/ui/session.h"

#include <QString>

namespace arp {
namespace ui {

/* 登录共享通道的协议（UTF-8 文本行）。
 * 每次推送两行：「arp_session 1」，然后是状态行：
 *   user<TAB>名字<TAB>角色数值    已登录
 *   none                          未登录
 * 不传口令。通道名缺省为 arp_session_<操作系统用户名>。 */
const char kSessionHeader[] = "arp_session 1";

ARP_UI_EXPORT QString defaultSessionChannelName();
ARP_UI_EXPORT QString encodeSessionState(const Session &session);
ARP_UI_EXPORT bool decodeSessionState(const QString &line, Session *session);

} // namespace ui
} // namespace arp

#endif
