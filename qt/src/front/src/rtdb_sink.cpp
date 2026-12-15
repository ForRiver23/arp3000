#include "arp/front/rtdb_sink.h"

#include "arp/front/front_log.h"

namespace arp {
namespace front {

namespace {

// 品质无效位，与 IEC 104 品质描述和 scada 的 quality.h 一致。
const std::int64_t kQualityInvalid = 0x80;
// SOE 队列满时的前置有界重发缓冲上限：保护突发跳闸时暂存，待 scada 消费空位后按原顺序补刷。
const std::size_t kMaxPendingSoe = 1024;
// SOE 队列仍然满时，被动触发补刷的最小退避间隔（毫秒），避免每次 YC/YX 写入重复拷贝与争锁。
const std::int64_t kPendingSoeRetryBackoffMs = 50;

}  // namespace

RtdbSink::RtdbSink(rtdb::RtdbMng* db)
    : m_db(db),
      m_rejected(0),
      m_capacityWarning(db),
      m_pendingSoe(),
      m_soeFlushBuf(),
      m_lastFailedSoeFlushMs(0)
{
}

void RtdbSink::tryFlushPendingSoe()
{
    if (m_pendingSoe.empty()) {
        return;
    }
    if (m_lastFailedSoeFlushMs != 0) {
        const std::int64_t nowMs = static_cast<std::int64_t>(rtdb::RtdbMng::monotonicNowMs());
        if (nowMs - m_lastFailedSoeFlushMs < kPendingSoeRetryBackoffMs) {
            return;
        }
    }
    flushPendingSoe();
}

rtdb::WriteStatus RtdbSink::writeAnalog(std::int64_t ycSignalId, double value, std::int64_t status,
                                        std::int64_t timeMs)
{
    tryFlushPendingSoe();
    rtdb::AnalogValue analog = rtdb::AnalogValue::empty();
    analog.YCSIGNALID = ycSignalId;
    analog.REALVALUE = value;
    analog.STATUS = status;
    analog.CURRENTTIMETAG = timeMs;
    const rtdb::WriteStatus writeStatus = m_db->writeYc(analog);
    if (writeStatus == rtdb::kQueueFull) {
        // 队列满时仍降级刷新断面（尊重人工态并推进 overflowGen），避免断链无效品质或最新值丢失。
        m_db->updateYcImageFromField(analog);
    }
    return recordStatus(writeStatus, rtdb::CapacityWarning::Target::Analog, ycSignalId);
}

rtdb::WriteStatus RtdbSink::writeDigital(std::int64_t yxSignalId, double value, std::int64_t status,
                                         std::int64_t timeMs)
{
    tryFlushPendingSoe();
    rtdb::DigitalValue digital = rtdb::DigitalValue::empty();
    digital.YXSIGNALID = yxSignalId;
    digital.REALVALUE = value;
    digital.STATUS = status;
    digital.CURRENTTIMETAG = timeMs;
    const rtdb::WriteStatus writeStatus = m_db->writeYx(digital);
    if (writeStatus == rtdb::kQueueFull) {
        m_db->updateYxImageFromField(digital);
    }
    return recordStatus(writeStatus, rtdb::CapacityWarning::Target::Digital, yxSignalId);
}

rtdb::WriteStatus RtdbSink::writePower(std::int64_t ymSignalId, double value, std::int64_t status,
                                       std::int64_t timeMs)
{
    tryFlushPendingSoe();
    rtdb::PowerValue power = rtdb::PowerValue::empty();
    power.YMSIGNALID = ymSignalId;
    power.REALVALUE = value;
    power.STATUS = status;
    power.CURRENTTIMETAG = timeMs;
    const rtdb::WriteStatus writeStatus = m_db->writeYm(power);
    if (writeStatus == rtdb::kQueueFull) {
        m_db->updatePowerImageFromField(power);
    }
    return recordStatus(writeStatus, rtdb::CapacityWarning::Target::Power, ymSignalId);
}

rtdb::WriteStatus RtdbSink::writeSoe(std::int64_t yxSignalId, double value, std::int64_t status,
                                     std::int64_t timeMs)
{
    flushPendingSoe();
    rtdb::SoeValue soe = rtdb::SoeValue::empty();
    soe.YXSIGNALID = yxSignalId;
    soe.REALVALUE = value;
    soe.STATUS = status;
    soe.CURRENTTIMETAG = timeMs;
    if (m_pendingSoe.empty()) {
        const rtdb::WriteStatus writeStatus = m_db->writeSoe(soe);
        if (writeStatus == rtdb::kOk) {
            return rtdb::kOk;
        }
        if (writeStatus == rtdb::kQueueFull && m_pendingSoe.size() < kMaxPendingSoe) {
            m_pendingSoe.push_back(soe);
        }
        return recordStatus(writeStatus, rtdb::CapacityWarning::Target::Soe, yxSignalId);
    }
    if (m_pendingSoe.size() < kMaxPendingSoe) {
        // 保持先入先出时序，追加到重发缓冲尾部，待队列空出后按序补刷。
        m_pendingSoe.push_back(soe);
    }
    return recordStatus(rtdb::kQueueFull, rtdb::CapacityWarning::Target::Soe, yxSignalId);
}

int RtdbSink::flushPendingSoe()
{
    if (m_pendingSoe.empty()) {
        m_lastFailedSoeFlushMs = 0;
        return 0;
    }
    m_soeFlushBuf.assign(m_pendingSoe.begin(), m_pendingSoe.end());
    rtdb::WriteStatus status = rtdb::kOk;
    std::size_t processed = 0;
    const int written = m_db->writeSoeBatch(m_soeFlushBuf, &status, &processed);
    for (std::size_t i = 0; i < processed && !m_pendingSoe.empty(); ++i) {
        m_pendingSoe.pop_front();
    }
    if (m_pendingSoe.empty() || processed > 0) {
        m_lastFailedSoeFlushMs = 0;
    } else {
        m_lastFailedSoeFlushMs = static_cast<std::int64_t>(rtdb::RtdbMng::monotonicNowMs());
    }
    return written;
}

void RtdbSink::writeAnalogBatch(const std::vector<rtdb::AnalogValue>& values)
{
    if (values.empty()) {
        return;
    }
    tryFlushPendingSoe();
    rtdb::WriteStatus status = rtdb::kOk;
    std::size_t processed = 0;
    const int written = m_db->writeYcBatch(values, &status, &processed);
    const std::size_t rejected = values.size() - static_cast<std::size_t>(written);
    if (status == rtdb::kQueueFull && processed < values.size()) {
        // 队列满时将剩余条目成批降级刷新断面，整批只推进一次 overflowGen。
        std::vector<rtdb::AnalogValue> overflow(values.begin() + static_cast<std::ptrdiff_t>(processed),
                                                values.end());
        m_db->updateYcImagesFromField(overflow);
    }
    if (rejected > 0) {
        m_rejected += static_cast<int>(rejected);
        const std::size_t sampleIdx = processed < values.size() ? processed : 0;
        QString text;
        if (m_capacityWarning.note(rtdb::CapacityWarning::Target::Analog, status,
                                   values[sampleIdx].YCSIGNALID, &text)) {
            logError(text);
        }
    }
}

void RtdbSink::writeDigitalBatch(const std::vector<rtdb::DigitalValue>& values)
{
    if (values.empty()) {
        return;
    }
    tryFlushPendingSoe();
    rtdb::WriteStatus status = rtdb::kOk;
    std::size_t processed = 0;
    const int written = m_db->writeYxBatch(values, &status, &processed);
    const std::size_t rejected = values.size() - static_cast<std::size_t>(written);
    if (status == rtdb::kQueueFull && processed < values.size()) {
        std::vector<rtdb::DigitalValue> overflow(values.begin() + static_cast<std::ptrdiff_t>(processed),
                                                 values.end());
        m_db->updateYxImagesFromField(overflow);
    }
    if (rejected > 0) {
        m_rejected += static_cast<int>(rejected);
        const std::size_t sampleIdx = processed < values.size() ? processed : 0;
        QString text;
        if (m_capacityWarning.note(rtdb::CapacityWarning::Target::Digital, status,
                                   values[sampleIdx].YXSIGNALID, &text)) {
            logError(text);
        }
    }
}

void RtdbSink::writePowerBatch(const std::vector<rtdb::PowerValue>& values)
{
    if (values.empty()) {
        return;
    }
    tryFlushPendingSoe();
    rtdb::WriteStatus status = rtdb::kOk;
    std::size_t processed = 0;
    const int written = m_db->writeYmBatch(values, &status, &processed);
    const std::size_t rejected = values.size() - static_cast<std::size_t>(written);
    if (status == rtdb::kQueueFull && processed < values.size()) {
        std::vector<rtdb::PowerValue> overflow(values.begin() + static_cast<std::ptrdiff_t>(processed),
                                               values.end());
        m_db->updatePowerImagesFromField(overflow);
    }
    if (rejected > 0) {
        m_rejected += static_cast<int>(rejected);
        const std::size_t sampleIdx = processed < values.size() ? processed : 0;
        QString text;
        if (m_capacityWarning.note(rtdb::CapacityWarning::Target::Power, status,
                                   values[sampleIdx].YMSIGNALID, &text)) {
            logError(text);
        }
    }
}

void RtdbSink::writeSoeBatch(const std::vector<rtdb::SoeValue>& values)
{
    if (values.empty()) {
        return;
    }
    flushPendingSoe();
    std::size_t processed = 0;
    rtdb::WriteStatus status = rtdb::kQueueFull;
    if (m_pendingSoe.empty()) {
        m_db->writeSoeBatch(values, &status, &processed);
        if (processed >= values.size() && status == rtdb::kOk) {
            return;
        }
    }
    const std::size_t remaining = values.size() - processed;
    if (status == rtdb::kQueueFull) {
        for (std::size_t i = processed; i < values.size() && m_pendingSoe.size() < kMaxPendingSoe;
             ++i) {
            m_pendingSoe.push_back(values[i]);
        }
    }
    if (remaining > 0) {
        m_rejected += static_cast<int>(remaining);
        QString text;
        if (m_capacityWarning.note(rtdb::CapacityWarning::Target::Soe, status,
                                   values[processed].YXSIGNALID, &text)) {
            logError(text);
        }
    }
}

int RtdbSink::pendingSoeCount() const
{
    return static_cast<int>(m_pendingSoe.size());
}

rtdb::WriteStatus RtdbSink::writeControlResult(std::int64_t ctrlSignalId, std::int64_t controlStep,
                                               std::int64_t resultCode, std::int64_t timeMs,
                                               std::int64_t targetKind,
                                               const QString& peerEndpoint,
                                               const QByteArray& txFrame,
                                               const QByteArray& rxFrame,
                                               std::int64_t requestId)
{
    rtdb::ControlResult result = rtdb::ControlResult();
    result.CTRLSIGNALID = ctrlSignalId;
    result.controlStep = controlStep;
    result.resultCode = resultCode;
    result.CURRENTTIMETAG = timeMs;
    result.targetKind = targetKind;
    result.requestId = requestId;
    if (!peerEndpoint.isEmpty()) {
        rtdb::copyUtf8Field(peerEndpoint.toUtf8().toStdString(), result.peerEndpoint,
                            sizeof(result.peerEndpoint));
    }
    if (!txFrame.isEmpty()) {
        result.txFrameLen = rtdb::copyRawFrame(txFrame.constData(),
                                               static_cast<std::size_t>(txFrame.size()),
                                               result.txFrame, sizeof(result.txFrame));
    }
    if (!rxFrame.isEmpty()) {
        result.rxFrameLen = rtdb::copyRawFrame(rxFrame.constData(),
                                               static_cast<std::size_t>(rxFrame.size()),
                                               result.rxFrame, sizeof(result.rxFrame));
    }
    return recordStatus(m_db->writeControlResult(result),
                        rtdb::CapacityWarning::Target::ControlResult, ctrlSignalId);
}

rtdb::WriteStatus RtdbSink::markInvalid(protocol::PointRole role, std::int64_t signalId,
                                        std::int64_t timeMs)
{
    if (role == protocol::RoleAnalog) {
        rtdb::AnalogValue analog = rtdb::AnalogValue();
        m_db->readYc(signalId, &analog);
        return writeAnalog(signalId, analog.REALVALUE, analog.STATUS | kQualityInvalid, timeMs);
    }
    if (role == protocol::RoleDigital) {
        rtdb::DigitalValue digital = rtdb::DigitalValue();
        m_db->readYx(signalId, &digital);
        return writeDigital(signalId, digital.REALVALUE, digital.STATUS | kQualityInvalid, timeMs);
    }
    if (role == protocol::RolePower) {
        rtdb::PowerValue power = rtdb::PowerValue();
        m_db->readPower(signalId, &power);
        return writePower(signalId, power.REALVALUE, power.STATUS | kQualityInvalid, timeMs);
    }
    return rtdb::kBadArgument;
}

void RtdbSink::markInvalidBatch(const std::vector<std::int64_t>& analogIds,
                                const std::vector<std::int64_t>& digitalIds,
                                const std::vector<std::int64_t>& powerIds, std::int64_t timeMs)
{
    if (!analogIds.empty()) {
        std::vector<rtdb::AnalogValue> images;
        std::vector<bool> found;
        m_db->readYcBatch(analogIds, &images, &found);
        std::vector<rtdb::AnalogValue> batch;
        batch.reserve(analogIds.size());
        for (std::size_t i = 0; i < analogIds.size(); ++i) {
            rtdb::AnalogValue v = rtdb::AnalogValue::empty();
            v.YCSIGNALID = analogIds[i];
            if (i < found.size() && found[i]) {
                v.REALVALUE = images[i].REALVALUE;
                v.STATUS = images[i].STATUS | kQualityInvalid;
            } else {
                v.STATUS = kQualityInvalid;
            }
            v.CURRENTTIMETAG = timeMs;
            batch.push_back(v);
        }
        writeAnalogBatch(batch);
    }
    if (!digitalIds.empty()) {
        std::vector<rtdb::DigitalValue> images;
        std::vector<bool> found;
        m_db->readYxBatch(digitalIds, &images, &found);
        std::vector<rtdb::DigitalValue> batch;
        batch.reserve(digitalIds.size());
        for (std::size_t i = 0; i < digitalIds.size(); ++i) {
            rtdb::DigitalValue v = rtdb::DigitalValue::empty();
            v.YXSIGNALID = digitalIds[i];
            if (i < found.size() && found[i]) {
                v.REALVALUE = images[i].REALVALUE;
                v.STATUS = images[i].STATUS | kQualityInvalid;
            } else {
                v.STATUS = kQualityInvalid;
            }
            v.CURRENTTIMETAG = timeMs;
            batch.push_back(v);
        }
        writeDigitalBatch(batch);
    }
    if (!powerIds.empty()) {
        std::vector<rtdb::PowerValue> images;
        std::vector<bool> found;
        m_db->readPowerBatch(powerIds, &images, &found);
        std::vector<rtdb::PowerValue> batch;
        batch.reserve(powerIds.size());
        for (std::size_t i = 0; i < powerIds.size(); ++i) {
            rtdb::PowerValue v = rtdb::PowerValue::empty();
            v.YMSIGNALID = powerIds[i];
            if (i < found.size() && found[i]) {
                v.REALVALUE = images[i].REALVALUE;
                v.STATUS = images[i].STATUS | kQualityInvalid;
            } else {
                v.STATUS = kQualityInvalid;
            }
            v.CURRENTTIMETAG = timeMs;
            batch.push_back(v);
        }
        writePowerBatch(batch);
    }
}

int RtdbSink::rejectedCount() const
{
    return m_rejected;
}

rtdb::WriteStatus RtdbSink::recordStatus(rtdb::WriteStatus status,
                                          rtdb::CapacityWarning::Target target,
                                          std::int64_t pointId)
{
    if (status != rtdb::kOk) {
        ++m_rejected;
        QString text;
        if (m_capacityWarning.note(target, status, pointId, &text)) {
            logError(text);
        }
    }
    return status;
}

}  // namespace front
}  // namespace arp
