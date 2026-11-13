#include "arp/front/rtdb_sink.h"

namespace arp {
namespace front {

RtdbSink::RtdbSink(rtdb::RtdbMng* db) : m_db(db), m_rejected(0) {}

rtdb::WriteStatus RtdbSink::writeAnalog(std::int64_t ycSignalId, double value, std::int64_t status,
                                        std::int64_t timeMs)
{
    rtdb::AnalogValue analog;
    analog.YCSIGNALID = ycSignalId;
    analog.REALVALUE = value;
    analog.STATUS = status;
    analog.CURRENTTIMETAG = timeMs;
    return recordStatus(m_db->writeYc(analog));
}

rtdb::WriteStatus RtdbSink::writeDigital(std::int64_t yxSignalId, double value, std::int64_t status,
                                         std::int64_t timeMs)
{
    rtdb::DigitalValue digital;
    digital.YXSIGNALID = yxSignalId;
    digital.REALVALUE = value;
    digital.STATUS = status;
    digital.CURRENTTIMETAG = timeMs;
    return recordStatus(m_db->writeYx(digital));
}

rtdb::WriteStatus RtdbSink::writePower(std::int64_t ymSignalId, double value, std::int64_t status,
                                       std::int64_t timeMs)
{
    rtdb::PowerValue power;
    power.YMSIGNALID = ymSignalId;
    power.REALVALUE = value;
    power.STATUS = status;
    power.CURRENTTIMETAG = timeMs;
    return recordStatus(m_db->writeYm(power));
}

rtdb::WriteStatus RtdbSink::writeSoe(std::int64_t yxSignalId, double value, std::int64_t status,
                                     std::int64_t timeMs)
{
    rtdb::SoeValue soe;
    soe.YXSIGNALID = yxSignalId;
    soe.REALVALUE = value;
    soe.STATUS = status;
    soe.CURRENTTIMETAG = timeMs;
    return recordStatus(m_db->writeSoe(soe));
}

rtdb::WriteStatus RtdbSink::writeControlResult(std::int64_t ctrlSignalId, std::int64_t controlStep,
                                               std::int64_t resultCode, std::int64_t timeMs)
{
    rtdb::ControlResult result;
    result.CTRLSIGNALID = ctrlSignalId;
    result.controlStep = controlStep;
    result.resultCode = resultCode;
    result.CURRENTTIMETAG = timeMs;
    return recordStatus(m_db->writeControlResult(result));
}

int RtdbSink::rejectedCount() const
{
    return m_rejected;
}

rtdb::WriteStatus RtdbSink::recordStatus(rtdb::WriteStatus status)
{
    if (status != rtdb::kOk) {
        ++m_rejected;
    }
    return status;
}

}  // namespace front
}  // namespace arp
