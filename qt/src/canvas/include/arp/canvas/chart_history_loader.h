#ifndef ARP_CANVAS_CHART_HISTORY_LOADER_H
#define ARP_CANVAS_CHART_HISTORY_LOADER_H

#include "arp/canvas/export.h"

#include "arp/canvas/chart_painter.h"

#include <QDateTime>
#include <QList>
#include <QString>

namespace arp {
namespace hisstore {
class HistoryBackend;
class RegistrationList;
}  // namespace hisstore

namespace canvas {

class CanvasSceneData;
struct CanvasElement;

/* 一幅运行画面上一个历史曲线或统计图元件的取数结果。 */
struct ChartHistoryResult {
    QString elementId;
    QList<ChartSeries> series;
};

/*
 * 运行画面上的历史曲线、统计图从历史存储（HTDAYSTORE / HTDAYSTORE_DATA）读数，与曲线查询、报表
 * 共用 hisstore::HistoryQuery 和 RegistrationList，不依赖具体后端（关系库与 ClickHouse 相同）。
 * 实时曲线（curveType == 0）由 SldRefresher 实时采样，这里跳过。
 *
 * 时间窗口与横轴：
 *  - 日曲线（curveType == 1）：当天 [00:00, min(次日 00:00, now))，横轴 0..24 小时；
 *    柱形（style == 2）或统计值（valueType 1 平均、2 最大、3 最小）按整点分桶；
 *    时刻值折线/阶梯按原始变化点取样（超过 720 点时按槽抽稀并保留缺数断点）。
 *  - 月曲线（curveType == 2）：当月 [1 日 00:00, min(下月 1 日 00:00, now))，按日分桶，横轴 1..月末日。
 *  - 年曲线（curveType == 3）：当年 [1 月 1 日 00:00, min(次年 1 月 1 日 00:00, now))，按月分桶，横轴 1..12。
 *
 * 不可用品质区间或没有数据的桶写入 NaN，画图时断开不连线或跳过该柱。
 */
ARP_CANVAS_EXPORT bool sceneHasHistoryCharts(const CanvasSceneData &scene);

ARP_CANVAS_EXPORT bool loadChartHistoryElement(const CanvasSceneData &scene, const CanvasElement &element,
                             hisstore::HistoryBackend *backend,
                             const hisstore::RegistrationList &registrations, const QDateTime &now,
                             QList<ChartSeries> *out, QString *error);

ARP_CANVAS_EXPORT QList<ChartHistoryResult> loadChartHistoryScene(const CanvasSceneData &scene,
                                                hisstore::HistoryBackend *backend,
                                                const hisstore::RegistrationList &registrations,
                                                const QDateTime &now, QString *error);

}  // namespace canvas
}  // namespace arp

#endif
