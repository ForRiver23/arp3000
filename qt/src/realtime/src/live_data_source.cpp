#include "arp/realtime/live_data_source.h"

#include "arp/rtdb/rtdb_mng.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDateTime>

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

LivePoint fromPower(const rtdb::PowerValue &raw)
{
    LivePoint point;
    point.value = raw.REALVALUE;
    point.status = static_cast<qint64>(raw.STATUS);
    point.timeTag = static_cast<qint64>(raw.CURRENTTIMETAG);
    return point;
}

/* 没附着时每个点都是未找到。 */
void allMissing(const QVector<qint64> &ids, QVector<LivePoint> *out, QVector<bool> *found)
{
    out->reserve(ids.size());
    found->reserve(ids.size());
    for (int i = 0; i < ids.size(); ++i) {
        out->append(LivePoint());
        found->append(false);
    }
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

std::vector<std::int64_t> toIds(const QVector<qint64> &ids)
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

bool LiveDataSource::requestManual(const ManualRequest &request, QString *error) {
    Q_UNUSED(request);
    if (error != nullptr) {
        *error = QCoreApplication::translate("arp::realtime::LiveDataSource", "这个数据源不能人工置数");
    }
    return false;
}

int LiveDataSource::manualState(int pointType, qint64 pointId) const {
    Q_UNUSED(pointType);
    Q_UNUSED(pointId);
    return -1;
}

LiveDataSource::~LiveDataSource()
{
}

void LiveDataSource::powerBatch(const QVector<qint64> &ids, QVector<LivePoint> *out,
                                QVector<bool> *found) const
{
    out->clear();
    found->clear();
    allMissing(ids, out, found);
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

void MemoryLiveDataSource::setPower(qint64 signalId, const LivePoint &point)
{
    m_power.insert(signalId, point);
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

void MemoryLiveDataSource::batch(const QMap<qint64, LivePoint> &points, const QVector<qint64> &ids,
                                 QVector<LivePoint> *out, QVector<bool> *found) const
{
    out->clear();
    found->clear();
    out->reserve(ids.size());
    found->reserve(ids.size());
    for (int i = 0; i < ids.size(); ++i) {
        const QMap<qint64, LivePoint>::const_iterator it = points.constFind(ids.at(i));
        out->append(it != points.constEnd() ? it.value() : LivePoint());
        found->append(it != points.constEnd());
    }
}

void MemoryLiveDataSource::analogBatch(const QVector<qint64> &ids, QVector<LivePoint> *out,
                                       QVector<bool> *found) const
{
    batch(m_analog, ids, out, found);
}

void MemoryLiveDataSource::digitalBatch(const QVector<qint64> &ids, QVector<LivePoint> *out,
                                        QVector<bool> *found) const
{
    batch(m_digital, ids, out, found);
}

void MemoryLiveDataSource::powerBatch(const QVector<qint64> &ids, QVector<LivePoint> *out,
                                      QVector<bool> *found) const
{
    batch(m_power, ids, out, found);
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

QMap<qint64, LivePoint> *MemoryLiveDataSource::pointsOf(int pointType) {
    if (pointType == 3) {
        return &m_power;
    }
    return pointType == 1 ? &m_analog : (pointType == 2 ? &m_digital : nullptr);
}

const QMap<qint64, LivePoint> *MemoryLiveDataSource::pointsOf(int pointType) const {
    if (pointType == 3) {
        return &m_power;
    }
    return pointType == 1 ? &m_analog : (pointType == 2 ? &m_digital : nullptr);
}

int MemoryLiveDataSource::manualState(int pointType, qint64 pointId) const {
    const QMap<qint64, LivePoint> *points = pointsOf(pointType);
    if (points == nullptr || !points->contains(pointId)) {
        return -1;
    }
    const qint64 status = points->value(pointId).status;
    if (status & kLiveQualityBlocked) {
        return 2;
    }
    return (status & kLiveQualitySubstituted) ? 1 : 0;
}

bool MemoryLiveDataSource::requestManual(const ManualRequest &request, QString *error) {
    const auto fail = [error](const QString &msg) {
        if (error != nullptr) {
            *error = msg;
        }
        return false;
    };
    QMap<qint64, LivePoint> *points = pointsOf(request.pointType);
    if (points == nullptr) {
        return fail(QCoreApplication::translate("arp::realtime::LiveDataSource", "不支持这类点"));
    }
    const int state = manualState(request.pointType, request.pointId);
    LivePoint point = points->value(request.pointId);
    const qint64 manualBits = kLiveQualityBlocked | kLiveQualitySubstituted;
    switch (request.action) {
        case 1:
            if (state == 2) {
                return fail(QCoreApplication::translate("arp::realtime::LiveDataSource",
                                                        "点已封锁，先解除封锁"));
            }
            point.value = request.value;
            point.status = kLiveQualitySubstituted;
            break;
        case 3:
            if (state < 0) {
                return fail(
                    QCoreApplication::translate("arp::realtime::LiveDataSource", "点没有实时值"));
            }
            if (state == 1) {
                return fail(QCoreApplication::translate("arp::realtime::LiveDataSource",
                                                        "点已置数，先取消置数"));
            }
            point.status |= kLiveQualityBlocked;
            break;
        case 2:
        case 4:
            if (state != (request.action == 2 ? 1 : 2)) {
                return fail(request.action == 2 ? QCoreApplication::translate(
                                                      "arp::realtime::LiveDataSource", "点没有置数")
                                                : QCoreApplication::translate(
                                                      "arp::realtime::LiveDataSource", "点没有封锁"));
            }
            point.status &= ~manualBits;
            break;
        default:
            return fail(
                QCoreApplication::translate("arp::realtime::LiveDataSource", "不认识的操作"));
    }
    points->insert(request.pointId, point);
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
    rtdb::RtdbMng &db = rtdb::RtdbMng::instance();
    if (db.isOpen()) {
        // 已经附着：现场数据还在刷新就不动。心跳停了时先分离再按名字附着：前置只是停着，接回的还是原来的段；
        // 后台全部重启过、宿主建了新段，就接到新段上。不分离的话一直对着停掉的旧段，再附着也只会得到
        // 「已打开」，人机就再也接不回来。
        if (!db.dataStale(QDateTime::currentMSecsSinceEpoch())) {
            m_attached = true;
            return true;
        }
        db.close();
    }
    const rtdb::WriteStatus status = db.attachShared(instanceName.toStdString());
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

void RtdbLiveDataSource::analogBatch(const QVector<qint64> &ids, QVector<LivePoint> *out,
                                     QVector<bool> *found) const
{
    out->clear();
    found->clear();
    if (!m_attached) {
        allMissing(ids, out, found);
        return;
    }
    std::vector<rtdb::AnalogValue> raw;
    std::vector<bool> present;
    rtdb::RtdbMng::instance().readYcBatch(toIds(ids), &raw, &present);
    out->reserve(ids.size());
    found->reserve(ids.size());
    for (int i = 0; i < ids.size(); ++i) {
        const bool here = i < static_cast<int>(present.size()) && present[static_cast<size_t>(i)];
        out->append(here ? fromAnalog(raw[static_cast<size_t>(i)]) : LivePoint());
        found->append(here);
    }
}

void RtdbLiveDataSource::digitalBatch(const QVector<qint64> &ids, QVector<LivePoint> *out,
                                      QVector<bool> *found) const
{
    out->clear();
    found->clear();
    if (!m_attached) {
        allMissing(ids, out, found);
        return;
    }
    std::vector<rtdb::DigitalValue> raw;
    std::vector<bool> present;
    rtdb::RtdbMng::instance().readYxBatch(toIds(ids), &raw, &present);
    out->reserve(ids.size());
    found->reserve(ids.size());
    for (int i = 0; i < ids.size(); ++i) {
        const bool here = i < static_cast<int>(present.size()) && present[static_cast<size_t>(i)];
        out->append(here ? fromDigital(raw[static_cast<size_t>(i)]) : LivePoint());
        found->append(here);
    }
}

void RtdbLiveDataSource::powerBatch(const QVector<qint64> &ids, QVector<LivePoint> *out,
                                    QVector<bool> *found) const
{
    out->clear();
    found->clear();
    if (!m_attached) {
        allMissing(ids, out, found);
        return;
    }
    std::vector<rtdb::PowerValue> raw;
    std::vector<bool> present;
    rtdb::RtdbMng::instance().readPowerBatch(toIds(ids), &raw, &present);
    out->reserve(ids.size());
    found->reserve(ids.size());
    for (int i = 0; i < ids.size(); ++i) {
        const bool here = i < static_cast<int>(present.size()) && present[static_cast<size_t>(i)];
        out->append(here ? fromPower(raw[static_cast<size_t>(i)]) : LivePoint());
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
    if (!m_attached) {
        return false;
    }
    return !rtdb::RtdbMng::instance().dataStale(QDateTime::currentMSecsSinceEpoch());
}

bool RtdbLiveDataSource::requestManual(const ManualRequest &request, QString *error) {
    if (!m_attached) {
        if (error != nullptr) {
            *error = QCoreApplication::translate("arp::realtime::LiveDataSource", "实时数据中断");
        }
        return false;
    }
    rtdb::ManualCommand command;
    std::memset(&command, 0, sizeof(command));
    command.action = request.action;
    command.pointType = request.pointType;
    command.pointId = static_cast<std::int64_t>(request.pointId);
    command.value = request.value;
    // 时刻由 scada 取执行时刻。操作人是 UTF-8，超过 63 字节截断。
    command.CURRENTTIMETAG = 0;
    const QByteArray bytes = request.person.toUtf8();
    const int copy = qMin(bytes.size(), static_cast<int>(sizeof(command.operatorName) - 1));
    std::memcpy(command.operatorName, bytes.constData(), static_cast<size_t>(copy));
    const rtdb::WriteStatus status = rtdb::RtdbMng::instance().writeManual(command);
    if (status == rtdb::kOk) {
        return true;
    }
    if (error != nullptr) {
        *error = status == rtdb::kQueueFull
                     ? QCoreApplication::translate("arp::realtime::LiveDataSource",
                                                   "人工操作队列满了，稍后再试")
                     : QCoreApplication::translate("arp::realtime::LiveDataSource",
                                                   "实时库没有收下这条命令");
    }
    return false;
}

int RtdbLiveDataSource::manualState(int pointType, qint64 pointId) const {
    if (!m_attached) {
        return -1;
    }
    return rtdb::RtdbMng::instance().manualState(pointType, static_cast<std::int64_t>(pointId));
}

} // namespace realtime
} // namespace arp
