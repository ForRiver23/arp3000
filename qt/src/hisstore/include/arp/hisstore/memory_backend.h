#ifndef ARP_HISSTORE_MEMORY_BACKEND_H
#define ARP_HISSTORE_MEMORY_BACKEND_H

#include "arp/hisstore/export.h"

#include "arp/hisstore/history_backend.h"

namespace arp {
namespace hisstore {

/*
 * 内存后端：段保存在进程内存里，按与关系库后端一样的语义工作。
 * 用于自检和离线试验；查询层的一致性测试同时跑这个后端和关系库后端。
 */
class ARP_HISSTORE_QUERY_EXPORT MemoryBackend : public HistoryBackend {
public:
    MemoryBackend();

    bool writeSegment(const Segment &segment, QString *error) override;
    bool readSegments(qint64 linkId, int storeMode, qint64 fromMs, qint64 toMs,
                      QList<Segment> *out, QString *error) override;
    bool purgeBefore(int storeMode, qint64 cutoffMs, qint64 *deleted, QString *error) override;
    bool reconnect(QString *error) override;
    QString backendName() const override;

    int segmentCount() const;

private:
    QList<Segment> m_segments;
};

} // namespace hisstore
} // namespace arp

#endif
