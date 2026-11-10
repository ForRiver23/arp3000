#ifndef ARP_SYMBOLS_H
#define ARP_SYMBOLS_H

// 图符库：种类、目录、矢量绘制与画布显示策略。
// 种类编号只在 symbol_kind.h 定义一次，种类属性（名称、尺寸、端子、状态数）只在 symbol_kind_info.cpp 定义一次。
// 界面分组与策略走 SymbolCatalog::tr()（英文源文；译文由 studio 置于 qt/i18n/）。
// GRANAME、EQUIPTYPENAME 由 schema 描述列直显，不经 tr。

#include "arp/symbols/symbol_canvas_display.h"
#include "arp/symbols/symbol_catalog.h"
#include "arp/symbols/symbol_kind.h"
#include "arp/symbols/symbol_kind_info.h"
#include "arp/symbols/symbol_renderer.h"
#include "arp/symbols/symbol_tables.h"

#endif
