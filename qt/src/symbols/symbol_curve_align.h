#ifndef ARP_SYMBOLS_SYMBOL_CURVE_ALIGN_H
#define ARP_SYMBOLS_SYMBOL_CURVE_ALIGN_H

#include <QtGlobal>

// 曲线与统计可放置图元：仅用 SYMBOLFILEINFO.GRATYPE / SYMBOLGRPINFO.GRPID。

namespace arp
{
namespace symbols
{

const qint64 kGrpCurveStat = 3; // SYMBOLGRPINFO.GRPID，分组名目录数据「曲线统计」

// SYMBOLFILEINFO.GRATYPE（目录内置类型号，不扩展 DDL）
const qint64 kGraRealtimeCurve = 301; // 实时曲线
const qint64 kGraHistCurve = 302; // 历史曲线
const qint64 kGraStatBar = 303; // 统计棒图
const qint64 kGraStatMax = 304; // 统计最大
const qint64 kGraStatMin = 305; // 统计最小
const qint64 kGraStatAvg = 306; // 统计平均

} // namespace symbols
} // namespace arp

#endif
