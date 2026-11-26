#ifndef ARP_SYMBOLS_SYMBOL_CATALOG_H
#define ARP_SYMBOLS_SYMBOL_CATALOG_H

#include "arp/symbols/export.h"

#include "arp/symbols/symbol_kind.h"
#include "arp/symbols/symbol_tables.h"

#include <QCoreApplication>
#include <QList>
#include <QVector>

namespace arp
{
namespace symbols
{

// 内置图元目录：分组、策略、STDEQUIPTYPE 与 SYMBOLFILEINFO 的缺省行。全部行由 SymbolKindTable 派生，
// 种类定义只在 symbol_kind_info.cpp 一处。无画布、无绑点、无导入。
// 界面文案走 tr()（源字符串为英文，译文由 studio 的 qt/i18n/ 维护）。
// GRANAME、EQUIPTYPENAME 等描述列由调用方原样展示，不经 tr、不建翻译表。
class ARP_SYMBOLS_EXPORT SymbolCatalog
{
    Q_DECLARE_TR_FUNCTIONS(SymbolCatalog)

public:
    static QList<SYMBOLGRPINFO> builtinGroups();
    static QList<SYMBOLGRPPOLICYINFO> builtinGroupPolicies();
    static QList<STDEQUIPTYPE> builtinStdEquipTypes();
    static QList<SYMBOLFILEINFO> builtinSymbolFiles();
    // 曲线统计三个目录项（实时曲线、历史曲线、统计图）。
    static QList<SYMBOLFILEINFO> builtinCurveStatSymbols();
    // 二次：光字牌、信号灯、软压板、硬压板。
    static QList<SYMBOLFILEINFO> builtinSecondarySymbols();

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
