#include "arp/front/rtdb_sink.h"

#include "arp/front/front_log.h"

namespace arp {
namespace front {

namespace {

// 品质无效位，与 IEC 104 品质描述和 scada 的 quality.h 一致。
const std::int64_t kQualityInvalid = 0x80;

}  // namespace

RtdbSink::RtdbSink(rtdb::RtdbMng* db) : m_db(db), m_rejected(0), m_capacityWarning(db) {}

rtdb::WriteStatus RtdbSink::writeAnalog(std::int64_t ycSignalId, double value, std::int64_t status,
                                        std::int64_t timeMs)
{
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
    rtdb::SoeValue soe = rtdb::SoeValue::empty();
    soe.YXSIGNALID = yxSignalId;
    soe.REALVALUE = value;
    soe.STATUS = status;
    soe.CURRENTTIMETAG = timeMs;
    return recordStatus(m_db->writeSoe(soe), rtdb::CapacityWarning::Target::Soe, yxSignalId);
}

rtdb::WriteStatus RtdbSink::writeControlResult(std::int64_t ctrlSignalId, std::int64_t controlStep,
                                               std::int64_t resultCode, std::int64_t timeMs)
{
    rtdb::ControlResult result = rtdb::ControlResult();
    result.CTRLSIGNALID = ctrlSignalId;
    result.controlStep = controlStep;
    result.resultCode = resultCode;
    result.CURRENTTIMETAG = timeMs;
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
