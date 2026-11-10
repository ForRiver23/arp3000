#include "arp/realtime/live_data_source.h"

#include "arp/rtdb/rtdb_mng.h"

#include <QByteArray>
#include <QCoreApplication>

#include <cstring>
#include <string>
#include <vector>

namespace arp {
namespace realtime {

namespace {

LivePoint fromAnalog(const rtdb::AnalogValue &raw)
{
    LivePoint point;
    point.value = raw.REALVALUE;
    point.status = static_cast<qint64>(raw.STATUS);
    point.timeTag = static_cast<qint64>(raw.CURRENTTIMETAG);
    point.hasBreakLimit = true;
    point.breakLimit = static_cast<qint64>(raw.BREAKLIMIT);
    return point;
}

LivePoint fromDigital(const rtdb::DigitalValue &raw)
{
    LivePoint point;
    point.value = raw.REALVALUE;
    point.status = static_cast<qint64>(raw.STATUS);
    point.timeTag = static_cast<qint64>(raw.CURRENTTIMETAG);
    point.unacked = raw.unacked != 0;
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

std::vector<std::int64_t> toIds(const QList<qint64> &ids)
{
    std::vector<std::int64_t> out;
    out.reserve(static_cast<size_t>(ids.size()));
    for (int i = 0; i < ids.size(); ++i) {
        out.push_back(static_cast<std::int64_t>(ids.at(i)));
    }
    return out;
}

} // namespace

LivePoint::LivePoint()
    : value(0.0),
      status(0),
      timeTag(0),
      hasBreakLimit(false),
      breakLimit(0),
      unacked(false)
{
}

LiveDataSource::~LiveDataSource()
{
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

void MemoryLiveDataSource::analogBatch(const QList<qint64> &ids, QList<LivePoint> *out,
                                       QList<bool> *found) const
{
    out->clear();
    found->clear();
    for (int i = 0; i < ids.size(); ++i) {
        LivePoint point;
        const bool present = analog(ids.at(i), &point);
        out->append(point);
        found->append(present);
    }
}

void MemoryLiveDataSource::digitalBatch(const QList<qint64> &ids, QList<LivePoint> *out,
                                        QList<bool> *found) const
{
    out->clear();
    found->clear();
    for (int i = 0; i < ids.size(); ++i) {
        LivePoint point;
        const bool present = digital(ids.at(i), &point);
        out->append(point);
        found->append(present);
    }
}

bool MemoryLiveDataSource::acknowledge(qint64 yxSignalId, qint64 timeTag, const QString &person)
{
    /* 内存实现模拟 scada 的消费：清掉该遥信的未确认标志。确认人与时标在这里不保存。 */
    Q_UNUSED(timeTag);
    Q_UNUSED(person);
    if (!m_digital.contains(yxSignalId)) {
        return false;
    }
    LivePoint point = m_digital.value(yxSignalId);
    point.unacked = false;
    m_digital.insert(yxSignalId, point);
    return true;
}

bool MemoryLiveDataSource::connected() const
{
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

void RtdbLiveDataSource::analogBatch(const QList<qint64> &ids, QList<LivePoint> *out,
                                     QList<bool> *found) const
{
    out->clear();
    found->clear();
    if (!m_attached) {
        for (int i = 0; i < ids.size(); ++i) {
            out->append(LivePoint());
            found->append(false);
        }
        return;
    }
    std::vector<rtdb::AnalogValue> raw;
    std::vector<bool> present;
    rtdb::RtdbMng::instance().readYcBatch(toIds(ids), &raw, &present);
    for (int i = 0; i < ids.size(); ++i) {
        const bool here = i < static_cast<int>(present.size()) && present[static_cast<size_t>(i)];
        out->append(here ? fromAnalog(raw[static_cast<size_t>(i)]) : LivePoint());
        found->append(here);
    }
}

void RtdbLiveDataSource::digitalBatch(const QList<qint64> &ids, QList<LivePoint> *out,
                                      QList<bool> *found) const
{
    out->clear();
    found->clear();
    if (!m_attached) {
        for (int i = 0; i < ids.size(); ++i) {
            out->append(LivePoint());
            found->append(false);
        }
        return;
    }
    std::vector<rtdb::DigitalValue> raw;
    std::vector<bool> present;
    rtdb::RtdbMng::instance().readYxBatch(toIds(ids), &raw, &present);
    for (int i = 0; i < ids.size(); ++i) {
        const bool here = i < static_cast<int>(present.size()) && present[static_cast<size_t>(i)];
        out->append(here ? fromDigital(raw[static_cast<size_t>(i)]) : LivePoint());
        found->append(here);
    }
}

bool RtdbLiveDataSource::acknowledge(qint64 yxSignalId, qint64 timeTag, const QString &person)
{
    if (!m_attached) {
        return false;
    }
    rtdb::AckValue ack;
    std::memset(&ack, 0, sizeof(ack));
    ack.YXSIGNALID = static_cast<std::int64_t>(yxSignalId);
    ack.CURRENTTIMETAG = static_cast<std::int64_t>(timeTag);
    /* 确认人是 UTF-8 字节，超过 63 字节截断（与 AckValue 的约定一致）。 */
    const QByteArray bytes = person.toUtf8();
    const int copy = bytes.size() < static_cast<int>(sizeof(ack.ackPerson) - 1)
        ? bytes.size() : static_cast<int>(sizeof(ack.ackPerson) - 1);
    std::memcpy(ack.ackPerson, bytes.constData(), static_cast<size_t>(copy));
    return rtdb::RtdbMng::instance().writeAck(ack) == rtdb::kOk;
}

bool RtdbLiveDataSource::connected() const
{
    return m_attached;
}

} // namespace realtime
} // namespace arp
