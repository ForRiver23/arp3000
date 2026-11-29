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
        case kTicketResultPendingReview:
            return TicketState::PendingReview;
        case kTicketResultApproved:
            return TicketState::Approved;
        case kTicketResultReadyToExecute:
            return TicketState::ReadyToExecute;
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
        case TicketState::PendingReview:
            return kTicketResultPendingReview;
        case TicketState::Approved:
            return kTicketResultApproved;
        case TicketState::ReadyToExecute:
            return kTicketResultReadyToExecute;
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
