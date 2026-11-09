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
// 界面文案走 tr()（源字符串为英文，译文由 studio 的 qt/i18n/ 维护）。
// GRANAME、EQUIPTYPENAME 等描述列由调用方原样展示，不经 tr、不建翻译表。
class SymbolCatalog
{
    Q_DECLARE_TR_FUNCTIONS(SymbolCatalog)

public:
    static QList<SYMBOLGRPINFO> builtinGroups();
    static QList<SYMBOLGRPPOLICYINFO> builtinGroupPolicies();
    static QList<STDEQUIPTYPE> builtinStdEquipTypes();
    static QList<SYMBOLFILEINFO> builtinSymbolFiles();

    static QVector<SYMBOLFILEINFO> symbolsInGroup(qint64 grpId);
    static STDEQUIPTYPE stdEquipTypeById(qint64 equipTypeId);
    static SYMBOLFILEINFO symbolByEquipType(qint64 equipType);
    static SYMBOLFILEINFO symbolByGraType(qint64 graType);
    static SYMBOLFILEINFO symbolByGraId(qint64 graId);

    // 仅返回 schema 描述列，供界面直显（与 studio Qt5 i18n 分工：名称不二次翻译）。
    static QString symbolDisplayName(const SYMBOLFILEINFO &row);
    static QString equipTypeDisplayName(const STDEQUIPTYPE &row);
};

} // namespace symbols
} // namespace arp

#endif
