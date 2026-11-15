#ifndef ARP_HISTORY_HISTORY_LIMITS_H
#define ARP_HISTORY_HISTORY_LIMITS_H

namespace arp {
namespace history {

// 用户还没答复的取值（docs/ui/history-query.md 第 8 节第 2、3 条），集中在这里，答复后只改这里。
const int kEventPageSize = 500;
const int kEventExportLimit = 100000;
const int kMaxSamplePoints = 8;

// 一次查询的区间上限（第 4.1 节）。事件一年。
// 采样值：分钟、小时、日粒度用 hisstore 的按桶聚合在工作线程里逐段算，不把原始点读进内存，界面不卡；
// 原始粒度要把原始点读进来。按 arp_hisstore_query_perf_check 实测（SQLite 文件库，8 个点，
// 最坏情况：分钟级每分钟都变、秒级每秒都变）定的：
//  - 分钟级登记分段 3 年：整点桶 1.5 秒、零点桶 1.9 秒、分钟桶 5.0 秒（表格只留前 10 万行）；
//    改前读全再逐段扫，一年整点桶一个点就要 4.1 秒，还卡界面，所以原来只放一年。
//  - 秒级登记分段 31 天：每秒都变时整点桶 5.1 秒（2140 万点逐段累计），每 5 秒变时 1.0 秒；
//    原来 7 天是因为要把原始点全读进内存。
//  - 原始粒度不变：分钟级 31 天（4.5 万行）、秒级 7 天（每秒都变时一个点 60 万点）。
// 工作线程跑查询时界面线程的最长停顿实测 17 毫秒（分钟级 3 年整点桶，8 个点）。
const int kEventRangeDays = 366;
const int kSecondRangeDays = 31;
const int kSecondRawRangeDays = 7;
const int kMinuteRawRangeDays = 31;
const int kMinuteRangeDays = 1096;

// 曲线查询一次把原始点全读进内存（游标读数、统计、导出要用），一年分钟数据每条约 53 万点，
// 8 条约 420 万点；所以仍是一年，有秒级登记时 7 天（每秒都变时 8 条约 480 万点）。
const int kCurveRangeDays = 366;
const int kCurveSecondRangeDays = 7;

// 采样值表最多列这么多行，打印最多这么多行；再多提示缩短时间或改粗粒度。
const int kSampleRowLimit = 100000;
const int kPrintRowLimit = 5000;

}  // namespace history
}  // namespace arp

#endif
