#ifndef ARP_TREND_TREND_CURVE_H
#define ARP_TREND_TREND_CURVE_H

#include "arp/hisstore/history_aggregate.h"
#include "arp/hisstore/history_point.h"
#include "arp/history/registrations.h"
#include "arp/trend/curve_geometry.h"

#include <QColor>
#include <QList>
#include <QString>

namespace arp {
namespace trend {

/* 绘图区怎么画：逐点（原始、分钟）、包络（跨度超过 31 天时每个像素列一根最大最小竖线加平均线）、
 * 分段统计（小时、日统计：每段一个平均台阶，上下标出最大最小）。 */
enum class DrawMode { Points, Envelope, Buckets };

/* 小时、日统计的一段。 */
struct BucketBar {
    qint64 startMs = 0;
    qint64 endMs = 0;
    bool valid = false;
    double average = 0.0;
    double minimum = 0.0;
    double maximum = 0.0;
};

/*
 * 一条曲线：一条历史登记在查询区间里的数据。叠加出来的曲线（昨日、上周同日、今日）是同一个登记
 * 往前或往后几天的数据，按一天内时刻对齐时画的时候把时间加上 shiftMs，挪到查询区间里。
 */
struct TrendCurve {
    history::HTDAYSTORE registration;
    QString name;
    QString unit;
    QColor color;
    Qt::PenStyle penStyle = Qt::SolidLine;
    int overlayDays = 0;
    qint64 shiftMs = 0;
    bool visible = true;
    QList<hisstore::HistoryPoint> points;
    QList<BucketBar> buckets;
    /*
     * 读点之后在工作线程里先算好的（一年 8 条曲线在界面线程里算要将近一秒）：[rangeFromMs, rangeToMs)
     * （这条曲线自己的时间，叠加的没挪）上的不可用区间，包络时 envelope.size() 个像素列的包络。
     * 绘图区的范围（和宽）对得上时直接用，对不上（平移中、改了窗口大小）时自己算。
     */
    qint64 rangeFromMs = 0;
    qint64 rangeToMs = 0;
    QList<hisstore::TimeInterval> gaps;
    QList<EnvelopeColumn> envelope;

    bool isEnergy() const;
    /* 画的时候用的点：时间加上 shiftMs。 */
    QList<hisstore::HistoryPoint> shiftedPoints() const;
};

/* 游标处一条曲线的读数。curve 是这条曲线在绘图区曲线表里的下标（画游标处的圆点用）。 */
struct Reading {
    int curve = -1;
    QString name;
    QColor color;
    QString unit;
    bool found = false;
    double value = 0.0;
    QString quality;
    bool good = false;
    qint64 atMs = 0;
};

}  // namespace trend
}  // namespace arp

#endif
