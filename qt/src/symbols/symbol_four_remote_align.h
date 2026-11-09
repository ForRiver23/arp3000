#ifndef ARP_SYMBOLS_SYMBOL_FOUR_REMOTE_ALIGN_H
#define ARP_SYMBOLS_SYMBOL_FOUR_REMOTE_ALIGN_H

#include <QtGlobal>

// 四遥显示目录。无 STDEQUIPTYPE 对应行，GRATYPE 置 0。

namespace arp
{
namespace symbols
{

const qint64 kGrpFourRemote = 6; // SYMBOLGRPINFO.GRPID

const qint64 kGraAnalogDisplay = 6001; // 遥测显示
const qint64 kGraRemoteControl = 6002; // 遥控
const qint64 kGraSetpoint = 6003; // 遥调

} // namespace symbols
} // namespace arp

#endif
