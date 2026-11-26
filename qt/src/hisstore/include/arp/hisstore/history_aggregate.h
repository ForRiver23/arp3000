#ifndef ARP_HISSTORE_HISTORY_AGGREGATE_H
#define ARP_HISSTORE_HISTORY_AGGREGATE_H

#include "arp/hisstore/export.h"

#include "arp/hisstore/history_point.h"

#include <QList>
#include <QtGlobal>

namespace arp {
namespace hisstore {

/* 一段时间区间 [startMs, endMs)。 */
struct TimeInterval {
    qint64 startMs;
    qint64 endMs;

    TimeInterval(qint64 start = 0, qint64 end = 0)
        : startMs(start)
        , endMs(end)
    {
    }
};

/*
 * 区间 [t1, t2) 上的聚合，阶梯保持语义：每个点的值保持到下一个点。
 * 只统计品质可用的时间（isGoodPoint）。最大、最小按时间加权之外的值域取值，
 * 时间取该值第一次出现的区间起点；平均是时间加权平均，即 ∑(v·Δt) / ∑Δt，只对可用时间求和。
 * 首：区间起点 t1 处的值；末：区间终点 t2 之前最后一段的值。
 */
struct ARP_HISSTORE_QUERY_EXPORT HistoryAggregate {
    bool hasValue;
    double maxValue;
    double minValue;
    qint64 maxTimeMs;
    qint64 minTimeMs;
    double avgValue;
    bool hasFirst;
    double firstValue;
    bool hasLast;
    double lastValue;
    qint64 validMs;
    qint64 invalidMs;

    HistoryAggregate();
};

/*
 * 在 points 上算 [t1, t2) 的聚合，并把不可用的区间放进 invalid（可为空指针）。
 * points 必须按时间升序。t1 之前的最后一个点是 t1 处的初始状态；没有则 t1 起是无数据。
 * 无数据和品质不可用都算不可用。同一时刻有多个点时，最后一个生效。
 * 不可用区间相邻时合并。
 */
ARP_HISSTORE_QUERY_EXPORT HistoryAggregate aggregatePoints(const QList<HistoryPoint> &points, qint64 t1, qint64 t2,
                                 QList<TimeInterval> *invalid);

} // namespace hisstore
} // namespace arp

#endif
