#ifndef ARP_SYMBOLS_SYMBOL_SCHEMA_DEFAULTS_H
#define ARP_SYMBOLS_SYMBOL_SCHEMA_DEFAULTS_H

#include <QString>

// STDEQUIPTYPE / SYMBOLFILEINFO 描述列缺省字面量（非 tr、非界面文案）。
// 运行时展示名以库表或同步后的列值为准；中文等由组态入库，不在此写死。

namespace arp
{
namespace symbols
{

inline QString schemaPrimaryTag()
{
    return QString::fromLatin1("primary");
}

inline QString schemaNewEnergyTag()
{
    return QString::fromLatin1("new_energy");
}

inline QString schemaStationTag()
{
    return QString::fromLatin1("station");
}

} // namespace symbols
} // namespace arp

#endif
