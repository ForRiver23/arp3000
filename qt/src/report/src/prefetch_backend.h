#ifndef ARP_REPORT_PREFETCH_BACKEND_H
#define ARP_REPORT_PREFETCH_BACKEND_H

#include "arp/hisstore/history_backend.h"

#include <QHash>
#include <QList>
#include <QPair>

namespace arp {
namespace report {

/*
 * 报表运行用的读缓存，套在 hisstore 的后端外面（只读）。
 * 一张报表对同一个登记要查几十个时段，HistoryQuery 每次都读两段；先用 prefetch 把整个周期
 * 的段读进来，之后落在已读范围里的 readSegments 直接从内存返回，范围外的仍交给下层后端。
 * 语义与下层相同：返回起点在 [segmentStartOf(from), to) 内的段，按起点升序。
 */
class PrefetchBackend : public hisstore::HistoryBackend {
public:
    explicit PrefetchBackend(hisstore::HistoryBackend *source);

    bool prefetch(qint64 linkId, int storeMode, qint64 fromMs, qint64 toMs, QString *error);
    /* 多个登记（同一存储方式、同一范围）经下层的 streamSegments 一次读。 */
    bool prefetchMany(const QList<qint64> &linkIds, int storeMode, qint64 fromMs, qint64 toMs,
                      QString *error);

    bool writeSegment(const hisstore::Segment &segment, QString *error) override;
    bool readSegments(qint64 linkId, int storeMode, qint64 fromMs, qint64 toMs,
                      QList<hisstore::Segment> *out, QString *error) override;
    bool purgeBefore(int storeMode, qint64 cutoffMs, qint64 *deleted, QString *error) override;
    bool reconnect(QString *error) override;
    QString backendName() const override;

private:
    struct Cached {
        qint64 fromSegment;
        qint64 toMs;
        QList<hisstore::Segment> segments;
    };

    hisstore::HistoryBackend *m_source;
    QHash<QPair<qint64, int>, Cached> m_cache;
};

} // namespace report
} // namespace arp

#endif
