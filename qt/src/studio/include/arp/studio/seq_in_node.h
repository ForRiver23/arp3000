#ifndef ARP_STUDIO_SEQ_IN_NODE_H
#define ARP_STUDIO_SEQ_IN_NODE_H

#include "arp/studio/export.h"

#include <QString>

namespace arp {
namespace studio {

class StudioStore;

/* 一次节点内序号（SEQINNODE）重算的变更统计。幂等重跑时全部字段为 0。 */
struct SeqInNodeReport {
    int nodesProcessed = 0;
    int unitsProcessed = 0;
    int unitSeqUpdated = 0;
    int analogUpdated = 0;
    int digitalUpdated = 0;
    int controlUpdated = 0;
    int powerUpdated = 0;
    int setUpdated = 0;

    int totalUpdated() const {
        return unitSeqUpdated + analogUpdated + digitalUpdated + controlUpdated + powerUpdated +
               setUpdated;
    }
};

/*
 * 按 NS3000-S 契约集中重算五遥节点内序号（SEQINNODE）：
 * - 按逻辑节点 NODEALIAID 分组，同节点内按有效逻辑装置号（UNITLOGICID > 0 时主备双机共享槽位，
 *   否则按 UNITID 独立成组）稳定排序，并回填 RTUNITINFO.UNITINNODESEQID；
 * - 对每个逻辑装置先按其 CFGUNITMODEL 同名模板点表全集分配 1-based 节点内序号槽位，再映射
 *   RTANALOG.SEQINNODE、RTDIGITAL.(SEQINNODE/CLOSESEQINNODE/OPENSEQINNODE)、
 *   RTCONTROL.(CLOSESEQINNODE/TRIPSEQINNODE/STOPSEQINNODE)、RTPOWER.SEQINNODE、
 *   ARPSET.SEQINNODE，同时同步点表上的 NODEALIAID 与 UNITLOGICID；
 * - 模板外手工加点按 (POINTID, 主键) 确定性追加，幂等重算且仅对值真正变化的行写回（不标脏未改行）。
 * nodeAliasFilter 为空时重算全部逻辑节点；非空时仅重算指定 NODEALIAID。
 */
ARP_STUDIO_CORE_EXPORT bool rebuildSeqInNode(StudioStore *store, const QString &nodeAliasFilter = QString(),
                      SeqInNodeReport *report = nullptr, QString *error = nullptr);

}  // namespace studio
}  // namespace arp

#endif
