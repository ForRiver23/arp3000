#ifndef ARP_SYMBOLS_SYMBOL_CATALOG_H
#define ARP_SYMBOLS_SYMBOL_CATALOG_H

#include "symbol_tables.h"

#include <QList>
#include <QVector>

namespace arp
{
namespace symbols
{

// 内置行业一次图元与新能源图元分组、命名及元数据目录（无画布、无绑点、无导入）。
class SymbolCatalog
{
public:
    static QList<SYMBOLGRPINFO> builtinGroups();
    static QList<SYMBOLGRPPOLICYINFO> builtinGroupPolicies();
    static QList<STDEQUIPTYPE> builtinStdEquipTypes();
    static QList<SYMBOLFILEINFO> builtinSymbolFiles();

    static QVector<SYMBOLFILEINFO> symbolsInGroup(qint64 grpId);
    static STDEQUIPTYPE stdEquipTypeById(qint64 equipTypeId);
    static SYMBOLFILEINFO symbolByEquipType(qint64 equipType);
    static SYMBOLFILEINFO symbolByGraId(qint64 graId);
};

} // namespace symbols
} // namespace arp

#endif
