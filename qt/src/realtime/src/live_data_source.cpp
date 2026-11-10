#include "arp/realtime/live_data_source.h"

#include "arp/rtdb/rtdb_mng.h"

#include <QCoreApplication>

#include <string>

namespace arp {
namespace realtime {

namespace {

LivePoint fromAnalog(const rtdb::AnalogValue &raw)
{
    LivePoint point;
    point.value = raw.REALVALUE;
    point.status = static_cast<qint64>(raw.STATUS);
    point.timeTag = static_cast<qint64>(raw.CURRENTTIMETAG);
    return point;
}

LivePoint fromDigital(const rtdb::DigitalValue &raw)
{
    LivePoint point;
    point.value = raw.REALVALUE;
    point.status = static_cast<qint64>(raw.STATUS);
    point.timeTag = static_cast<qint64>(raw.CURRENTTIMETAG);
    return point;
}

QString attachErrorText(rtdb::WriteStatus status)
{
    if (status == rtdb::kNoSegment) {
        return QCoreApplication::translate("arp::realtime::RtdbLiveDataSource",
                                           "共享段不存在：守护进程未启动，或实例名不对");
    }
    if (status == rtdb::kBadLayout) {
        return QCoreApplication::translate("arp::realtime::RtdbLiveDataSource",
                                           "共享段版本或布局不匹配");
    }
    return QCoreApplication::translate("arp::realtime::RtdbLiveDataSource", "附着共享段失败：代码 %1")
        .arg(static_cast<int>(status));
}

} // namespace

LiveDataSource::~LiveDataSource()
{
}

bool MemoryLiveDataSource::connected() const
{
    return true;
}

bool RtdbLiveDataSource::connected() const
{
    return m_attached;
}

MemoryLiveDataSource::MemoryLiveDataSource()
{
}

void MemoryLiveDataSource::setAnalog(qint64 signalId, const LivePoint &point)
{
    m_analog.insert(signalId, point);
}

void MemoryLiveDataSource::setDigital(qint64 signalId, const LivePoint &point)
{
    m_digital.insert(signalId, point);
}

bool MemoryLiveDataSource::analog(qint64 signalId, LivePoint *out) const
{
    if (!m_analog.contains(signalId) || out == nullptr) {
        return false;
    }
    *out = m_analog.value(signalId);
    return true;
}

bool MemoryLiveDataSource::digital(qint64 signalId, LivePoint *out) const
{
    if (!m_digital.contains(signalId) || out == nullptr) {
        return false;
    }
    *out = m_digital.value(signalId);
    return true;
}

RtdbLiveDataSource::RtdbLiveDataSource()
    : m_attached(false)
{
}

bool RtdbLiveDataSource::attach(const QString &instanceName, QString *error)
{
    const rtdb::WriteStatus status =
        rtdb::RtdbMng::instance().attachShared(instanceName.toStdString());
    m_attached = status == rtdb::kOk;
    if (!m_attached && error != nullptr) {
        *error = attachErrorText(status);
    }
    return m_attached;
}

bool RtdbLiveDataSource::isAttached() const
{
    return m_attached;
}

bool RtdbLiveDataSource::analog(qint64 signalId, LivePoint *out) const
{
    if (!m_attached || out == nullptr) {
        return false;
    }
    rtdb::AnalogValue raw;
    if (!rtdb::RtdbMng::instance().readYc(static_cast<std::int64_t>(signalId), &raw)) {
        return false;
    }
    *out = fromAnalog(raw);
    return true;
}

bool RtdbLiveDataSource::digital(qint64 signalId, LivePoint *out) const
{
    if (!m_attached || out == nullptr) {
        return false;
    }
    rtdb::DigitalValue raw;
    if (!rtdb::RtdbMng::instance().readYx(static_cast<std::int64_t>(signalId), &raw)) {
        return false;
    }
    *out = fromDigital(raw);
    return true;
}

} // namespace realtime
} // namespace arp
