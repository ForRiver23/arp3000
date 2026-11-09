#ifndef ARP_SYMBOLS_SYMBOL_RUN_STATUS_ALIGN_H
#define ARP_SYMBOLS_SYMBOL_RUN_STATUS_ALIGN_H

#include <QtGlobal>

// 运行状态目录项。无 STDEQUIPTYPE 对应行，GRATYPE 置 0。

namespace arp
{
namespace symbols
{

const qint64 kGrpRunStatus = 5; // SYMBOLGRPINFO.GRPID，组名「运行状态」

const qint64 kGraRemoteLocal = 5001; // 远方就地
const qint64 kGraNetStatus = 5002; // 网络状态

} // namespace symbols
} // namespace arp

#endif
