#ifndef ARP_SYMBOLS_SYMBOL_SECONDARY_ALIGN_H
#define ARP_SYMBOLS_SYMBOL_SECONDARY_ALIGN_H

#include <QtGlobal>

// 二次图元目录：无现场 STDEQUIPTYPE 行时 GRATYPE 置 0，仅占 SYMBOLFILEINFO 描述列。

namespace arp
{
namespace symbols
{

const qint64 kGrpSecondary = 4; // SYMBOLGRPINFO.GRPID，组名目录数据「二次」

// 目录项 GRAID（SYMBOLFILEINFO.GRAID）
const qint64 kGraAnnunciatorPanel = 4001; // 光字牌
const qint64 kGraSignalLamp = 4002; // 信号灯
const qint64 kGraSoftStrap = 4003; // 软压板
const qint64 kGraHardStrap = 4004; // 硬压板

} // namespace symbols
} // namespace arp

#endif
