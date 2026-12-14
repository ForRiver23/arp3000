#ifndef ARP_WF_TICKET_H
#define ARP_WF_TICKET_H

#include "arp/wf/export.h"

#include "arp/operate/wf_types.h"

#include <QList>
#include <QtGlobal>

namespace arp {
namespace wf {

// 票的状态：开票 → [待审核 → 已审核] → 预演通过/就绪 → 执行 → 完成 / 中止（完成、中止时归档到历史票）。
// 存在 WFTICKET.OPERRESULT（取值见 wf_convention.h）。改票项后回到已开票，要重新预演和审核。
enum class TicketState {
    Draft,
    Rehearsed,
    Executing,
    Completed,
    Aborted,
    PendingReview,
    Approved,
    ReadyToExecute
};

ARP_WF_EXPORT TicketState ticketStateOf(qint64 OPERRESULT);
ARP_WF_EXPORT qint64 operResultOf(TicketState state);
// 完成或中止：票已结束，不能再预演、执行或改票项。
ARP_WF_EXPORT bool ticketFinished(TicketState state);

// 一张票：票头（WFTICKET）和票项（WFTICKETITEM，ITEMINDEX 从 1 起连续）。
struct Ticket {
    arp::WFTICKET head;
    QList<arp::WFTICKETITEM> items;

    TicketState state() const { return ticketStateOf(head.OPERRESULT); }
};

}  // namespace wf
}  // namespace arp

#endif
