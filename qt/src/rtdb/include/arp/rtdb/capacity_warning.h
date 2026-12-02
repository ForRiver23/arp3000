#ifndef ARP_RTDB_CAPACITY_WARNING_H
#define ARP_RTDB_CAPACITY_WARNING_H

#include "arp/rtdb/rtdb_mng.h"

#include <QElapsedTimer>
#include <QString>
#include <QtGlobal>

#include <cstdint>

namespace arp {
namespace rtdb {

// 写实时库因容量被拒时给运行日志的提示：断面没有空槽（kNoSlot）说「实时库容量不够」并写出
// 点数上限，队列满（kQueueFull）写出队列深度，都说明该调哪个宿主选项。
// 同一种问题（写的数据类、被拒原因）第一次马上报，之后每 intervalMs 最多报一次，并带上这期间
// 又被拒的次数，点多时不刷屏。不加锁：每个写入方持有自己的一个，在写入的线程里用。
class ARP_RTDB_EXPORT CapacityWarning {
public:
    // 写的是哪类数据，决定报哪个上限。
    enum class Target {
        Analog,
        Digital,
        Power,
        Soe,
        ControlResult,
        Command,
        ControlDown,
        Ack,
        Manual,
        AutoSetpoint,
        VirtualDown
    };

    static const qint64 kDefaultIntervalMs = 60000;

    // db 是写入用的实时库，报告时从它读容量。
    explicit CapacityWarning(const RtdbMng *db, qint64 intervalMs = kDefaultIntervalMs);

    // 记一笔写入的结果。status 不是 kNoSlot、kQueueFull 时什么也不做，返回 false。
    // 该报的时候把一句话写进 text 并返回 true，调用方加上程序名写进自己的日志。
    bool note(Target target, WriteStatus status, std::int64_t pointId, QString *text);
    // 成批写入少写了 rejected 条（成批接口只返回写成的条数，原因按 status 给）。
    bool noteBatch(Target target, WriteStatus status, int rejected, QString *text);

private:
    static const int kTargetCount = 11;

    struct Entry {
        QElapsedTimer lastReport;
        qint64 pending;  // 上次报告以来又被拒、还没报的次数
    };

    bool record(Target target, WriteStatus status, bool batch, std::int64_t pointId, int rejected,
                QString *text);
    QString describe(Target target, WriteStatus status, bool batch, std::int64_t pointId,
                     int rejected, qint64 earlier) const;

    const RtdbMng *m_db;
    qint64 m_intervalMs;
    Entry m_entries[kTargetCount][2];
};

} // namespace rtdb
} // namespace arp

#endif
