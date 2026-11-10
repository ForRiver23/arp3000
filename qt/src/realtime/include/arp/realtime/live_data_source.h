#ifndef ARP_REALTIME_LIVE_DATA_SOURCE_H
#define ARP_REALTIME_LIVE_DATA_SOURCE_H

#include <QList>
#include <QMap>
#include <QString>

namespace arp {
namespace realtime {

/* 一个测点的当前值：实时值、品质、时标。遥信的 value 取 0 或 1。
 * hasBreakLimit 为真时 breakLimit 是断面里的越限状态（见 scada 的 break_limit：0 正常、1 上限、2 下限、3 上上限、4 下下限、5 变化）。
 * unacked 只对遥信有意义：变位未确认。 */
struct LivePoint {
    LivePoint();

    double value;
    qint64 status;
    qint64 timeTag;
    bool hasBreakLimit;
    qint64 breakLimit;
    bool unacked;
};

/* 人机数据源：主接线图状态、实时六页、告警窗口都从这里取值，不直接碰内存样例或共享段。
 * 内存实现用于样例和自检；实时库实现附着到 arp_rtdbmng 建立的共享段，一次加锁批量读断面。 */
class LiveDataSource {
public:
    virtual ~LiveDataSource();

    virtual bool analog(qint64 signalId, LivePoint *out) const = 0;
    virtual bool digital(qint64 signalId, LivePoint *out) const = 0;

    /* 批量读：out 与 found 与 ids 一一对应，found[i] 为假表示该点不在断面里。 */
    virtual void analogBatch(const QList<qint64> &ids, QList<LivePoint> *out,
                             QList<bool> *found) const = 0;
    virtual void digitalBatch(const QList<qint64> &ids, QList<LivePoint> *out,
                              QList<bool> *found) const = 0;

    /* 确认变位：写确认队列，由 scada 消费后清断面的 unacked。返回是否已排队。 */
    virtual bool acknowledge(qint64 yxSignalId, qint64 timeTag, const QString &person) = 0;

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
    void analogBatch(const QList<qint64> &ids, QList<LivePoint> *out,
                     QList<bool> *found) const override;
    void digitalBatch(const QList<qint64> &ids, QList<LivePoint> *out,
                      QList<bool> *found) const override;
    bool acknowledge(qint64 yxSignalId, qint64 timeTag, const QString &person) override;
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
    void analogBatch(const QList<qint64> &ids, QList<LivePoint> *out,
                     QList<bool> *found) const override;
    void digitalBatch(const QList<qint64> &ids, QList<LivePoint> *out,
                      QList<bool> *found) const override;
    bool acknowledge(qint64 yxSignalId, qint64 timeTag, const QString &person) override;
    bool connected() const override;

private:
    bool m_attached;
};

} // namespace realtime
} // namespace arp

#endif
