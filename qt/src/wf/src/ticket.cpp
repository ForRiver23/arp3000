#include "arp/wf/ticket.h"

#include "arp/wf/wf_convention.h"

namespace arp {
namespace wf {

TicketState ticketStateOf(qint64 OPERRESULT) {
    switch (OPERRESULT) {
        case kTicketResultRehearsed:
            return TicketState::Rehearsed;
        case kTicketResultExecuting:
            return TicketState::Executing;
        case kTicketResultCompleted:
            return TicketState::Completed;
        case kTicketResultAborted:
            return TicketState::Aborted;
        default:
            return TicketState::Draft;
    }
}

qint64 operResultOf(TicketState state) {
    switch (state) {
        case TicketState::Rehearsed:
            return kTicketResultRehearsed;
        case TicketState::Executing:
            return kTicketResultExecuting;
        case TicketState::Completed:
            return kTicketResultCompleted;
        case TicketState::Aborted:
            return kTicketResultAborted;
        case TicketState::Draft:
            break;
    }
    return kTicketResultDraft;
}

bool ticketFinished(TicketState state) {
    return state == TicketState::Completed || state == TicketState::Aborted;
}

}  // namespace wf
}  // namespace arp
