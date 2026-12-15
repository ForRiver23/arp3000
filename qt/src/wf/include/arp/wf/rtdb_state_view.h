#ifndef ARP_WF_RTDB_STATE_VIEW_H
#define ARP_WF_RTDB_STATE_VIEW_H

#include "arp/wf/export.h"

#include "arp/wf/state_view.h"

namespace arp {
namespace rtdb {
class RtdbMng;
}

namespace wf {

// 实时库断面：读 RTDIGITAL、RTANALOG 的断面（REALVALUE、STATUS）。实时库要已打开或已附着。
// 加锁超时、点不在断面里时都是「找不到」，五防按状态不明处理。
class ARP_WF_EXPORT RtdbStateView : public StateView {
public:
    explicit RtdbStateView(const rtdb::RtdbMng *realtime);

    bool readDigital(qint64 YXSIGNALID, PointState *out) const override;
    bool readAnalog(qint64 YCSIGNALID, PointState *out) const override;
    const rtdb::RtdbMng *realtime() const { return m_realtime; }

private:
    const rtdb::RtdbMng *m_realtime;
};

}  // namespace wf
}  // namespace arp

#endif
