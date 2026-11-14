#include "arp/wf/checker.h"

#include "arp/wf/wf_config.h"

namespace arp {
namespace wf {

Checker::~Checker() {}

void completeRequest(const WfConfig &config, OperationRequest *request) {
    if (request->EQUIPID == 0 && request->CTRLSIGNALID != 0) {
        const arp::RTCONTROL *control = config.findControl(request->CTRLSIGNALID);
        if (control != nullptr) {
            request->EQUIPID = control->EQUIPID;
        }
    }
    if (request->EQUIPID == 0 && request->YXID != 0) {
        request->EQUIPID = config.equipOfDigital(request->YXID);
    }
    if (request->YXID == 0 && request->EQUIPID != 0) {
        const arp::CFGEQUIP *equip = config.findEquip(request->EQUIPID);
        if (equip != nullptr && equip->STATEYXID > 0) {
            request->YXID = equip->STATEYXID;
        }
    }
}

}  // namespace wf
}  // namespace arp
