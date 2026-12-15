#ifndef ARP_FRONT_RTDB_SINK_H
#define ARP_FRONT_RTDB_SINK_H

#include <QtCore/QByteArray>
#include <QtCore/QString>

#include <cstdint>
#include <deque>
#include <vector>

#include "arp/front/export.h"
#include "arp/protocol/types.h"
#include "arp/rtdb/capacity_warning.h"
#include "arp/rtdb/rtdb_mng.h"

namespace arp {
namespace front {

// 前置进程写实时库的出口。遥测写 RTANALOG 断面并压遥测队列；遥信写 RTDIGITAL 断面并压遥信队列；
// SOE 压 SOE 队列，队列满时暂存有界重试缓冲并在后续写入或周期心跳中补刷，避免保护突发 SOE 丢失。
// 品质对应 STATUS 列，0 表示有效；时间对应 CURRENTTIMETAG，按 Unix 纪元毫秒。
// 因容量被拒（点数到上限、队列满）时写错误日志，说明是实时库容量不够、上限多大（同一种问题每分钟最多一条）。
class ARP_FRONT_IO_EXPORT RtdbSink {
public:
    explicit RtdbSink(rtdb::RtdbMng* db);

    rtdb::WriteStatus writeAnalog(std::int64_t ycSignalId, double value, std::int64_t status,
                                  std::int64_t timeMs);
    rtdb::WriteStatus writeDigital(std::int64_t yxSignalId, double value, std::int64_t status,
                                   std::int64_t timeMs);
    // 累计量（遥脉，RTPOWER）：写断面并入遥脉队列。
    rtdb::WriteStatus writePower(std::int64_t ymSignalId, double value, std::int64_t status,
                                 std::int64_t timeMs);
    rtdb::WriteStatus writeSoe(std::int64_t yxSignalId, double value, std::int64_t status,
                               std::int64_t timeMs);
    // 成批写现场数据（按帧聚合，减少跨进程段锁次数）；队列满时剩余条目成批降级刷断面且整批只递增一次 overflowGen。
    void writeAnalogBatch(const std::vector<rtdb::AnalogValue>& values);
    void writeDigitalBatch(const std::vector<rtdb::DigitalValue>& values);
    void writePowerBatch(const std::vector<rtdb::PowerValue>& values);
    void writeSoeBatch(const std::vector<rtdb::SoeValue>& values);
    // 将因队列满暂存的 SOE 按先入先出补刷到实时库，返回本次成功补刷的条数。
    int flushPendingSoe();
    int pendingSoeCount() const;

    // 遥控结果：CTRLSIGNALID、controlStep、resultCode（取值见 scada 的 records.h）、时间、targetKind（0=RTCONTROL，1=ARPSET），
    // 以及可选的装置对端地址与收发原始控制帧摘要（布局 19，供 HTOPERATIONLOG 取证）。
    rtdb::WriteStatus writeControlResult(std::int64_t ctrlSignalId, std::int64_t controlStep,
                                         std::int64_t resultCode, std::int64_t timeMs,
                                         std::int64_t targetKind = 0,
                                         const QString& peerEndpoint = QString(),
                                         const QByteArray& txFrame = QByteArray(),
                                         const QByteArray& rxFrame = QByteArray(),
                                         std::int64_t requestId = 0);

    // 底层实时库句柄（供 PortChannel 回写自动遥调邮箱响应半区及查询双机任期）。
    rtdb::RtdbMng* db() const { return m_db; }

    // 通讯中断：把一个点的品质置无效（STATUS 加 IV 0x80），值保持断面里的值，断面里还没有的写 0。
    // role 为 RoleAnalog、RoleDigital、RolePower，其他角色不写。和普通写入一样进队列。
    rtdb::WriteStatus markInvalid(protocol::PointRole role, std::int64_t signalId,
                                  std::int64_t timeMs);
    // 整端口通讯中断成批置无效：按类别批量读断面并批量写入，避免逐点加解锁。
    void markInvalidBatch(const std::vector<std::int64_t>& analogIds,
                          const std::vector<std::int64_t>& digitalIds,
                          const std::vector<std::int64_t>& powerIds, std::int64_t timeMs);

    // 被拒绝（队列满、库未附着等）的写入次数。
    int rejectedCount() const;

private:
    void tryFlushPendingSoe();
    rtdb::WriteStatus recordStatus(rtdb::WriteStatus status, rtdb::CapacityWarning::Target target,
                                   std::int64_t pointId);

    rtdb::RtdbMng* m_db;
    int m_rejected;
    rtdb::CapacityWarning m_capacityWarning;
    std::deque<rtdb::SoeValue> m_pendingSoe;
    std::vector<rtdb::SoeValue> m_soeFlushBuf;
    std::int64_t m_lastFailedSoeFlushMs;
};

}  // namespace front
}  // namespace arp

#endif
