#ifndef ARP_SYMBOLS_SYMBOL_CURVE_ALIGN_H
#define ARP_SYMBOLS_SYMBOL_CURVE_ALIGN_H

#include <QtGlobal>

// 曲线与统计可放置图元（三个目录项）：SYMBOLFILEINFO.GRATYPE / SYMBOLGRPINFO.GRPID。

namespace arp
{
namespace symbols
{

const qint64 kGrpCurveStat = 3; // SYMBOLGRPINFO.GRPID

const qint64 kGraRealtimeCurve = 301; // 实时曲线
const qint64 kGraHistCurve = 302; // 历史曲线
const qint64 kGraStatChart = 303; // 统计图（含棒图、最大、最小、平均）

const qint64 kGraCurveStatFirst = kGraRealtimeCurve;
const qint64 kGraCurveStatLast = kGraStatChart;

} // namespace symbols
} // namespace arp

#endif
