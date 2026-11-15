#include "history_link.h"

namespace arp {
namespace client {

void historyFilterFor(AlarmCategory category, QList<history::EventCategory> *categories,
                      history::EventLevel *level) {
    typedef history::EventCategory E;
    *level = history::EventLevel::Any;
    categories->clear();
    switch (category) {
        case AlarmCategory::Overview:
            *categories << E::Cos << E::Soe << E::Limit << E::Protection << E::Operation
                        << E::System << E::Vqc;
            break;
        case AlarmCategory::Cos:
            *categories << E::Cos;
            break;
        case AlarmCategory::Soe:
            *categories << E::Soe;
            break;
        case AlarmCategory::Operation:
            *categories << E::Operation;
            break;
        case AlarmCategory::Protection:
            *categories << E::Protection << E::SelfCheck;
            break;
        case AlarmCategory::Vqc:
            *categories << E::Vqc;
            break;
        case AlarmCategory::Wufang:
            *categories << E::Ticket;
            break;
        case AlarmCategory::SystemComm:
            *categories << E::System;
            break;
        case AlarmCategory::OverLimit:
            *categories << E::Limit;
            break;
        case AlarmCategory::Accident:
            *categories << E::Cos << E::Soe;
            *level = history::EventLevel::Accident;
            break;
        case AlarmCategory::Forecast:
            *categories << E::Cos << E::Soe;
            *level = history::EventLevel::Forecast;
            break;
        case AlarmCategory::Notice:
            *categories << E::Cos << E::Soe;
            *level = history::EventLevel::Notice;
            break;
    }
}

}  // namespace client
}  // namespace arp
