#ifndef ARP_HISSTORE_HISTORY_BACKEND_H
#define ARP_HISSTORE_HISTORY_BACKEND_H

#include "arp/hisstore/export.h"

#include "arp/hisstore/day_record.h"
#include "arp/hisstore/history_point.h"

#include <QList>
#include <QString>
#include <QtGlobal>

namespace arp {
namespace hisstore {

/*
 * 一个存储段：某个 LINKID、某个粒度、从 startMs 起的一天（分钟级）或一小时（秒级）。
 * points 是段内的变化点，按时间升序。段的第一个点在 startMs，承接段开始前的值；
 * 所以查询只需要读当前段和前一段，不需要更早的数据。
 * 分钟级：periodMs 是时段长度，每个时段都有一个点（缺数的时段是 NaN 且品质无效）。
 * stats 是写库时随段保存的统计，供快速汇总，精确查询不依赖它。
 */
struct ARP_HISSTORE_QUERY_EXPORT Segment {
    qint64 linkId;
    int storeMode;
    qint64 startMs;
    qint64 periodMs;
    /* 遥脉（能量）段：CLOCKMETER 写整点表底，CLOCKVALUE 写整点增量。遥测段为假。 */
    bool energy;
    QList<HistoryPoint> points;
    DayStats stats;

    Segment();
};

/*
 * 逐段接收 HistoryBackend::streamSegments 的结果。段只在 onSegment 期间有效。
 * onSegment 返回假时读取提前结束，streamSegments 仍返回真：要报错的接收方自己记下原因。
 */
class ARP_HISSTORE_QUERY_EXPORT SegmentSink {
public:
    virtual ~SegmentSink();
    virtual bool onSegment(const Segment &segment) = 0;
};

/*
 * 存储后端接口。关系库、内存和以后的时序数据库都实现这个接口，
 * 查询层（HistoryQuery）只通过它读数据，所以查询结果与后端无关。
 * 每个后端都必须通过 hisstore_query 自检里的同一套一致性测试。
 *
 * 语义：
 *  - writeSegment 按 (linkId, storeMode, startMs) 覆盖同一段。writeSegments 是一批 writeSegment。
 *  - readSegments 返回与 [fromMs, toMs) 有交的段，按 startMs 升序，段内点保持原样。
 *  - purgeBefore 删除结束时间不晚于 cutoffMs 的段，只删 storeMode 对应的段。deleted 为删除行数。
 */
class ARP_HISSTORE_QUERY_EXPORT HistoryBackend {
public:
    virtual ~HistoryBackend();

    virtual bool writeSegment(const Segment &segment, QString *error) = 0;
    /*
     * 一批段一起写，每段的语义同 writeSegment。返回假时调用方把整批都当作没写过，下次整批重写
     * （写同一段是覆盖，已经写进去的部分再写一次结果不变）。缺省实现逐段调 writeSegment；
     * 关系库后端在支持的驱动上把一批放进一个事务，一批只提交一次。
     */
    virtual bool writeSegments(const QList<Segment> &segments, QString *error);
    virtual bool readSegments(qint64 linkId, int storeMode, qint64 fromMs, qint64 toMs,
                              QList<Segment> *out, QString *error) = 0;
    /*
     * 多个登记（同一 storeMode）同一区间一次读，逐段交给 sink，不把整个区间的段一次装进内存。
     * 交出的段与对每个 linkId 调 readSegments 相同；同一登记的段按起点升序，不同登记之间的先后不定，
     * 接收方按 Segment::linkId 分开。缺省实现逐个登记调 readSegments；关系库后端一条语句读完
     * （LINKID IN (...)，逐行解码）。
     */
    virtual bool streamSegments(const QList<qint64> &linkIds, int storeMode, qint64 fromMs,
                                qint64 toMs, SegmentSink *sink, QString *error);
    virtual bool purgeBefore(int storeMode, qint64 cutoffMs, qint64 *deleted, QString *error) = 0;
    /* 连接断开后重连。没有连接概念的后端直接返回真。 */
    virtual bool reconnect(QString *error) = 0;
    virtual QString backendName() const = 0;

protected:
    HistoryBackend();

private:
    HistoryBackend(const HistoryBackend &) = delete;
    HistoryBackend &operator=(const HistoryBackend &) = delete;
};

} // namespace hisstore
} // namespace arp

#endif
