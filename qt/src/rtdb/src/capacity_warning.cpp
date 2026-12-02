#include "arp/rtdb/capacity_warning.h"

namespace arp {
namespace rtdb {

namespace {

// 每类数据的名称与对应的宿主选项。SOE、遥控结果、命令、遥控下行、确认、人工操作只有队列，没有断面槽。
struct TargetInfo {
    const char *pointName;   // kNoSlot 时说的「××点数」
    const char *queueName;   // kQueueFull 时说的「××队列」
    const char *pointOption;
    const char *queueOption;
};

const TargetInfo kTargets[] = {
    {"遥测点数", "遥测队列", "--analog", "--yc-queue"},
    {"遥信点数", "遥信队列", "--digital", "--yx-queue"},
    {"遥脉点数", "遥脉队列", "--power", "--ym-queue"},
    {"遥信点数", "SOE 队列", "--digital", "--soe-queue"},
    {"遥控点数", "遥控结果队列", "", "--control-result-queue"},
    {"", "命令队列", "", "--command-queue"},
    {"", "遥控下行队列", "", "--control-down-queue"},
    {"", "变位确认队列", "", "--ack-queue"},
    {"", "人工操作队列", "", "--manual-queue"},
    {"自动遥调目标上限", "", "--auto-setpoint-slots", ""},
    {"", "虚装置下行队列", "", "--virtual-down-queue"},
};

int pointLimitOf(const Capacity &capacity, CapacityWarning::Target target)
{
    switch (target) {
    case CapacityWarning::Target::Analog:
        return capacity.analogPoints;
    case CapacityWarning::Target::Digital:
    case CapacityWarning::Target::Soe:
        return capacity.digitalPoints;
    case CapacityWarning::Target::Power:
        return capacity.powerPoints;
    case CapacityWarning::Target::AutoSetpoint:
        return capacity.autoSetpointSlots;
    case CapacityWarning::Target::ControlResult:
    case CapacityWarning::Target::Command:
    case CapacityWarning::Target::ControlDown:
    case CapacityWarning::Target::Ack:
    case CapacityWarning::Target::Manual:
    case CapacityWarning::Target::VirtualDown:
        break;
    }
    return 0;
}

int queueDepthOf(const Capacity &capacity, CapacityWarning::Target target)
{
    switch (target) {
    case CapacityWarning::Target::Analog:
        return capacity.ycQueue;
    case CapacityWarning::Target::Digital:
        return capacity.yxQueue;
    case CapacityWarning::Target::Power:
        return capacity.ymQueue;
    case CapacityWarning::Target::Soe:
        return capacity.soeQueue;
    case CapacityWarning::Target::ControlResult:
        return capacity.controlResultQueue;
    case CapacityWarning::Target::Command:
        return capacity.commandQueue;
    case CapacityWarning::Target::ControlDown:
        return capacity.controlDownQueue;
    case CapacityWarning::Target::Ack:
        return capacity.ackQueue;
    case CapacityWarning::Target::Manual:
        return capacity.manualQueue;
    case CapacityWarning::Target::VirtualDown:
        return capacity.virtualDownQueue;
    case CapacityWarning::Target::AutoSetpoint:
        break;
    }
    return 0;
}

} // namespace

CapacityWarning::CapacityWarning(const RtdbMng *db, qint64 intervalMs)
    : m_db(db)
    , m_intervalMs(intervalMs < 0 ? 0 : intervalMs)
{
    for (int i = 0; i < kTargetCount; ++i) {
        for (int j = 0; j < 2; ++j) {
            m_entries[i][j].pending = 0;
        }
    }
}

bool CapacityWarning::note(Target target, WriteStatus status, std::int64_t pointId,
                           QString *text)
{
    return record(target, status, false, pointId, 1, text);
}

bool CapacityWarning::noteBatch(Target target, WriteStatus status, int rejected, QString *text)
{
    if (rejected <= 0) {
        return false;
    }
    return record(target, status, true, 0, rejected, text);
}

bool CapacityWarning::record(Target target, WriteStatus status, bool batch, std::int64_t pointId,
                             int rejected, QString *text)
{
    if (status != kNoSlot && status != kQueueFull) {
        return false;
    }
    const int index = static_cast<int>(target);
    if (index < 0 || index >= kTargetCount) {
        return false;
    }
    Entry &entry = m_entries[index][status == kNoSlot ? 0 : 1];
    if (entry.lastReport.isValid() && !entry.lastReport.hasExpired(m_intervalMs)) {
        entry.pending += rejected;
        return false;
    }
    if (text != nullptr) {
        *text = describe(target, status, batch, pointId, rejected, entry.pending);
    }
    entry.pending = 0;
    entry.lastReport.start();
    return true;
}

QString CapacityWarning::describe(Target target, WriteStatus status, bool batch,
                                  std::int64_t pointId, int rejected, qint64 earlier) const
{
    const TargetInfo &info = kTargets[static_cast<int>(target)];
    const Capacity capacity = m_db != nullptr ? m_db->capacity() : Capacity();
    const QString what = !batch
        ? QStringLiteral("点 %1 ").arg(static_cast<qlonglong>(pointId))
        : QStringLiteral("成批写入中有 %1 条").arg(rejected);
    const QString since = earlier > 0
        ? QStringLiteral("（上次报告以来又有 %1 次）").arg(earlier)
        : QString();
    if (status == kNoSlot) {
        return QStringLiteral("实时库容量不够：%1已到上限 %2，%3写不进%4。"
                              "需要加大实时库宿主 arp_rtdbmng 的 %5，或给它 --db-config "
                              "按配置库点数定容量，再重启实时库")
            .arg(QString::fromUtf8(info.pointName))
            .arg(pointLimitOf(capacity, target))
            .arg(what)
            .arg(since)
            .arg(QString::fromLatin1(info.pointOption));
    }
    return QStringLiteral("实时库%1满（深度 %2），%3这次没写进%4。"
                          "取队列的 scada 跟不上，或队列太小（arp_rtdbmng 的 %5）")
        .arg(QString::fromUtf8(info.queueName))
        .arg(queueDepthOf(capacity, target))
        .arg(what)
        .arg(since)
        .arg(QString::fromLatin1(info.queueOption));
}

} // namespace rtdb
} // namespace arp
