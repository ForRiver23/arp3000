#ifndef ARP_REALTIME_LIVE_DATA_SOURCE_H
#define ARP_REALTIME_LIVE_DATA_SOURCE_H

#include <QMap>
#include <QString>

namespace arp {
namespace realtime {

/* 一个测点的当前值：实时值、品质、时标。遥信的 value 取 0 或 1。 */
struct LivePoint {
    LivePoint() : value(0.0), status(0), timeTag(0) {}

    double value;
    qint64 status;
    qint64 timeTag;
};

/* 人机数据源：主接线图状态、实时六页、告警窗口都从这里取值，不直接碰内存样例或共享段。
 * 内存实现用于样例和自检；实时库实现附着到 arp_rtdbmng 建立的共享段，读断面。 */
class LiveDataSource {
public:
    virtual ~LiveDataSource();

    virtual bool analog(qint64 signalId, LivePoint *out) const = 0;
    virtual bool digital(qint64 signalId, LivePoint *out) const = 0;
    /* 数据源是否可用：内存实现恒为真；实时库实现为已附着。 */
    virtual bool connected() const = 0;
};

class MemoryLiveDataSource : public LiveDataSource {
public:
    MemoryLiveDataSource();

    void setAnalog(qint64 signalId, const LivePoint &point);
    void setDigital(qint64 signalId, const LivePoint &point);

    bool analog(qint64 signalId, LivePoint *out) const override;
    bool digital(qint64 signalId, LivePoint *out) const override;
    bool connected() const override;

private:
    QMap<qint64, LivePoint> m_analog;
    QMap<qint64, LivePoint> m_digital;
};

class RtdbLiveDataSource : public LiveDataSource {
public:
    RtdbLiveDataSource();

    /* 附着到宿主已建立的共享段。失败时 error 给出原因，且 isAttached() 为假。 */
    bool attach(const QString &instanceName, QString *error);
    bool isAttached() const;

    bool analog(qint64 signalId, LivePoint *out) const override;
    bool digital(qint64 signalId, LivePoint *out) const override;
    bool connected() const override;

private:
    bool m_attached;
};

} // namespace realtime
} // namespace arp

#endif
