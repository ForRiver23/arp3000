#include "arp/wf/checker.h"

#include "arp/wf/wf_config.h"

namespace arp {
namespace wf {

Checker::~Checker() {}

void completeRequest(const WfConfig &config, OperationRequest *request) {
    const arp::RTCONTROL *control =
        request->CTRLSIGNALID != 0 ? config.findControl(request->CTRLSIGNALID) : nullptr;
    if (request->EQUIPID == 0 && control != nullptr) {
        request->EQUIPID = control->EQUIPID;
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
    if (request->BAYID <= 0 && control != nullptr && control->BAYID > 0) {
        request->BAYID = control->BAYID;
    }
    if (request->BAYID <= 0 && request->EQUIPID > 0) {
        const arp::CFGEQUIP *equip = config.findEquip(request->EQUIPID);
        if (equip != nullptr && equip->BAYID > 0) {
            request->BAYID = equip->BAYID;
        }
    }
    if (request->SITEID <= 0 && control != nullptr && control->SITEID > 0) {
        request->SITEID = control->SITEID;
    }
    if (request->SITEID <= 0 && request->BAYID > 0) {
        const arp::CFGBAY *bay = config.findBay(request->BAYID);
        if (bay != nullptr && bay->SITEID > 0) {
            request->SITEID = bay->SITEID;
        }
    }
}

}  // namespace wf
}  // namespace arp
