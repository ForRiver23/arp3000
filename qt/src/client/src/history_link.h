#ifndef ARP_CLIENT_HISTORY_LINK_H
#define ARP_CLIENT_HISTORY_LINK_H

#include "alarm_model.h"

#include "arp/history/event_query.h"

#include <QList>

namespace arp {
namespace client {

/*
 * 告警窗「历史查询」打开事件页时勾哪些类别、选哪一级（docs/ui/history-query.md 第 4.4 节）：
 * 总览勾遥信变位、SOE、越限、保护事件、操作记录、系统事件、VQC；事故、预告、告知勾遥信变位和 SOE
 * 并选对应的级别；其余分类勾对应的一两类。
 */
void historyFilterFor(AlarmCategory category, QList<history::EventCategory> *categories,
                      history::EventLevel *level);

}  // namespace client
}  // namespace arp

#endif
