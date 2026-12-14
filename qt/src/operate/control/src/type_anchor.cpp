// 让五防、顺控、VQC、AGC 的结构体进入编译，确认能按 C++11 实例化。

#include "arp/operate/wf_types.h"
#include "arp/operate/seq_types.h"
#include "arp/operate/vqc_types.h"
#include "arp/operate/agc_types.h"

namespace arp {

qint64 controlTypeAnchor() {
    qint64 size = 0;
    size += static_cast<qint64>(sizeof(CFGWFSYSPARAM));
    size += static_cast<qint64>(sizeof(CFGWFRULE));
    size += static_cast<qint64>(sizeof(CFGWFRULEWARNINGTYPE));
    size += static_cast<qint64>(sizeof(CFGWFDEFAULTOPERTERM));
    size += static_cast<qint64>(sizeof(CFGWFEQUIPOPERTERM));
    size += static_cast<qint64>(sizeof(CFGWFEQUIPLOCK));
    size += static_cast<qint64>(sizeof(CFGWFKEYCOMMPARAM));
    size += static_cast<qint64>(sizeof(CFGWFLINKDEFINE));
    size += static_cast<qint64>(sizeof(CFGWFTICKETTEMPLATEPARA));
    size += static_cast<qint64>(sizeof(STDWFLOCKTYPE));
    size += static_cast<qint64>(sizeof(STDWFRUNMODE));
    size += static_cast<qint64>(sizeof(WFSYSINFO));
    size += static_cast<qint64>(sizeof(WFHOSTCFG));
    size += static_cast<qint64>(sizeof(WFSIGMAP));
    size += static_cast<qint64>(sizeof(WFDEFAULTOPERTERM));
    size += static_cast<qint64>(sizeof(WFEQUIPOPERTERM));
    size += static_cast<qint64>(sizeof(WFEQUIPLOCK));
    size += static_cast<qint64>(sizeof(WFTICKET));
    size += static_cast<qint64>(sizeof(WFTICKETITEM));
    size += static_cast<qint64>(sizeof(WFTICKETTEMPLATEPARA));
    size += static_cast<qint64>(sizeof(WFEXECUTETICKET));
    size += static_cast<qint64>(sizeof(WFHISTORYTICKET));
    size += static_cast<qint64>(sizeof(WFPRESAVEDTICKET));
    size += static_cast<qint64>(sizeof(WFTEMPSAVEDTICKET));
    size += static_cast<qint64>(sizeof(WFTYPICALTICKET));
    size += static_cast<qint64>(sizeof(WFKEYVIEW));
    size += static_cast<qint64>(sizeof(SEQDEVSTATUSGROUP));
    size += static_cast<qint64>(sizeof(SEQDEVSTATUS));
    size += static_cast<qint64>(sizeof(SEQCTRLTICKET));
    size += static_cast<qint64>(sizeof(SEQCTRLTICKETITEM));
    size += static_cast<qint64>(sizeof(VQCSYS));
    size += static_cast<qint64>(sizeof(VQCADJUSTOBJ));
    size += static_cast<qint64>(sizeof(VQCACTCUSTOM));
    size += static_cast<qint64>(sizeof(VQCOTHER));
    size += static_cast<qint64>(sizeof(VQCXDL_BUS));
    size += static_cast<qint64>(sizeof(VQCXDL_FEED));
    size += static_cast<qint64>(sizeof(HTVQCLOG));
    size += static_cast<qint64>(sizeof(AGVCADJUSTOBJ));
    size += static_cast<qint64>(sizeof(HTAGVCFILE));
    return size;
}

} // namespace arp
