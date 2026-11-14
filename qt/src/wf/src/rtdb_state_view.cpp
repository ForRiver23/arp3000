#include "arp/wf/rtdb_state_view.h"

#include "arp/rtdb/rtdb_mng.h"

namespace arp {
namespace wf {

RtdbStateView::RtdbStateView(const rtdb::RtdbMng *realtime) : m_realtime(realtime) {}

bool RtdbStateView::readDigital(qint64 YXSIGNALID, PointState *out) const {
    rtdb::DigitalValue value;
    if (m_realtime == nullptr || !m_realtime->readYx(YXSIGNALID, &value)) {
        return false;
    }
    out->value = value.REALVALUE;
    out->quality = value.STATUS;
    out->usable = qualityUsable(value.STATUS);
    return true;
}

bool RtdbStateView::readAnalog(qint64 YCSIGNALID, PointState *out) const {
    rtdb::AnalogValue value;
    if (m_realtime == nullptr || !m_realtime->readYc(YCSIGNALID, &value)) {
        return false;
    }
    out->value = value.REALVALUE;
    out->quality = value.STATUS;
    out->usable = qualityUsable(value.STATUS);
    return true;
}

}  // namespace wf
}  // namespace arp
