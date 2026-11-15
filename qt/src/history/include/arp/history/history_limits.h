#ifndef ARP_HISTORY_HISTORY_LIMITS_H
#define ARP_HISTORY_HISTORY_LIMITS_H

namespace arp {
namespace history {

// 用户还没答复的取值（docs/ui/history-query.md 第 8 节第 2、3 条），集中在这里，答复后只改这里。
const int kEventPageSize = 500;
const int kEventExportLimit = 100000;
const int kMaxSamplePoints = 8;

// 一次查询的区间上限（第 4.1 节）：事件一年；采样值的秒级登记 7 天（按桶聚合要读原始数据），
// 分钟级登记原始粒度 31 天、分钟以上粒度一年。
const int kEventRangeDays = 366;
const int kSecondRangeDays = 7;
const int kMinuteRawRangeDays = 31;
const int kMinuteRangeDays = 366;

// 采样值表最多列这么多行，打印最多这么多行；再多提示缩短时间或改粗粒度。
const int kSampleRowLimit = 100000;
const int kPrintRowLimit = 5000;

}  // namespace history
}  // namespace arp

#endif
