#ifndef ARP_REALTIME_LIVE_DATA_SOURCE_H
#define ARP_REALTIME_LIVE_DATA_SOURCE_H

#include "arp/realtime/export.h"

#include <QMap>
#include <QString>
#include <QVector>

namespace arp {
namespace realtime {

/* 一个测点的当前值：实时值、品质、时标。遥信的 value 取 0 或 1。
 * hasBreakLimit 为真时 breakLimit 是断面里的越限状态（见 scada 的 break_limit：0 正常、1 上限、2 下限、3 上上限、4 下下限、5 变化）。
 * unacked 只对遥信有意义：变位未确认。 */
struct ARP_REALTIME_EXPORT LivePoint {
    LivePoint();

    double value;
    qint64 status;
    qint64 timeTag;
    bool hasBreakLimit;
    qint64 breakLimit;
    bool unacked;
};

/* 断面品质里人工操作的两位（与 scada 的 quality.h 一致）：封锁 Blocked、置数 Substituted。
 * 这两位不算品质无效，主接线图另画标记（docs/ui/sld-style.md 第 11 节）。 */
const qint64 kLiveQualityBlocked = 0x10;
const qint64 kLiveQualitySubstituted = 0x20;
/* 断面品质里表示值不可信的两位（与 scada 的 quality.h 一致）：非当前值 NonTopical、无效
 * Invalid。通讯中断时前置把端口下全部点置 Invalid（值保持），主接线图据此画通讯中断
 * （sld-runtime 第 2 节）。 */
const qint64 kLiveQualityNonTopical = 0x40;
const qint64 kLiveQualityInvalid = 0x80;

/* 人工置数与封锁的命令（docs/ui/sld-runtime.md 第 7 节）。action、pointType 的取值同实时库的
 * ManualAction（1 置数、2 取消置数、3 封锁、4 解除封锁）和 ManualPointType（1 遥测、2 遥信、3
 * 遥脉）。 */
struct ManualRequest {
    int action = 0;
    int pointType = 0;
    qint64 pointId = 0;
    // 置数值，只有置数用；遥信是 0 到 3 的整数。
    double value = 0.0;
    QString person;
};

/* 人机数据源：主接线图状态、实时数据窗口、告警窗口都从这里取值，不直接碰内存样例或共享段。
 * 内存实现用于样例和自检；实时库实现附着到 arp_rtdbmng 建立的共享段，一次加锁批量读断面。 */
class ARP_REALTIME_EXPORT LiveDataSource {
public:
    virtual ~LiveDataSource();

    virtual bool analog(qint64 signalId, LivePoint *out) const = 0;
    virtual bool digital(qint64 signalId, LivePoint *out) const = 0;

    /* 批量读：out 与 found 与 ids 一一对应，found[i] 为假表示该点不在断面里。 */
    virtual void analogBatch(const QVector<qint64> &ids, QVector<LivePoint> *out,
                             QVector<bool> *found) const = 0;
    virtual void digitalBatch(const QVector<qint64> &ids, QVector<LivePoint> *out,
                              QVector<bool> *found) const = 0;
    /* 遥脉（累计量）批量读，约定同上。缺省实现全部未找到，给只供遥测、遥信的数据源用。 */
    virtual void powerBatch(const QVector<qint64> &ids, QVector<LivePoint> *out,
                            QVector<bool> *found) const;

    /* 确认变位：写确认队列，由 scada 消费后清断面的 unacked。返回是否已排队。 */
    virtual bool acknowledge(qint64 yxSignalId, qint64 timeTag, const QString &person) = 0;

    /* 数据源是否可用：内存实现恒为真；实时库实现为已附着。 */
    virtual bool connected() const = 0;

    /* 下发人工置数或封锁：写实时库的人工操作队列，由 scada 执行并写操作记录。返回是否已排队；
     * 失败时 error 给出原因。缺省实现不支持。 */
    virtual bool requestManual(const ManualRequest &request, QString *error);
    /* 点的人工状态：0 没有、1 置数、2 封锁；点不在断面里或不支持时 -1。 */
    virtual int manualState(int pointType, qint64 pointId) const;
};

class ARP_REALTIME_EXPORT MemoryLiveDataSource : public LiveDataSource {
public:
    MemoryLiveDataSource();

    void setAnalog(qint64 signalId, const LivePoint &point);
    void setDigital(qint64 signalId, const LivePoint &point);
    void setPower(qint64 signalId, const LivePoint &point);

    bool analog(qint64 signalId, LivePoint *out) const override;
    bool digital(qint64 signalId, LivePoint *out) const override;
    void analogBatch(const QVector<qint64> &ids, QVector<LivePoint> *out,
                     QVector<bool> *found) const override;
    void digitalBatch(const QVector<qint64> &ids, QVector<LivePoint> *out,
                      QVector<bool> *found) const override;
    void powerBatch(const QVector<qint64> &ids, QVector<LivePoint> *out,
                    QVector<bool> *found) const override;
    bool acknowledge(qint64 yxSignalId, qint64 timeTag, const QString &person) override;
    bool connected() const override;
    /* 内存实现按 scada 的规则立即执行（样例和自检用）：置数与封锁互斥，封锁没有实时值的点拒绝；
     * 被拒时 error 给出原因（与 scada 写进操作记录的说法一致）。 */
    bool requestManual(const ManualRequest &request, QString *error) override;
    int manualState(int pointType, qint64 pointId) const override;

private:
    QMap<qint64, LivePoint> *pointsOf(int pointType);
    const QMap<qint64, LivePoint> *pointsOf(int pointType) const;

    void batch(const QMap<qint64, LivePoint> &points, const QVector<qint64> &ids,
               QVector<LivePoint> *out, QVector<bool> *found) const;

    QMap<qint64, LivePoint> m_analog;
    QMap<qint64, LivePoint> m_digital;
    QMap<qint64, LivePoint> m_power;
};

class ARP_REALTIME_EXPORT RtdbLiveDataSource : public LiveDataSource {
public:
    RtdbLiveDataSource();

    /* 附着到宿主已建立的共享段。失败时 error 给出原因，且 isAttached() 为假。已经附着时：现场数据还在刷新
     * 就直接返回真；心跳停了就先分离再附着（接回原段，或后台全部重启后接到新段），人机的重连靠它。 */
    bool attach(const QString &instanceName, QString *error);
    bool isAttached() const;

    bool analog(qint64 signalId, LivePoint *out) const override;
    bool digital(qint64 signalId, LivePoint *out) const override;
    void analogBatch(const QVector<qint64> &ids, QVector<LivePoint> *out,
                     QVector<bool> *found) const override;
    void digitalBatch(const QVector<qint64> &ids, QVector<LivePoint> *out,
                      QVector<bool> *found) const override;
    void powerBatch(const QVector<qint64> &ids, QVector<LivePoint> *out,
                    QVector<bool> *found) const override;
    bool acknowledge(qint64 yxSignalId, qint64 timeTag, const QString &person) override;
    /* 附着了，而且现场数据还在刷新：心跳写过又停了超过 rtdb::kDataSilentMs（前置停了、崩了）按断开，
     * 断面上停住的值不当现场值显示。从没写过心跳的（这台节点没有前置，比如只开人机）不算。 */
    bool connected() const override;
    bool requestManual(const ManualRequest &request, QString *error) override;
    int manualState(int pointType, qint64 pointId) const override;

private:
    bool m_attached;
};

} // namespace realtime
} // namespace arp

Q_DECLARE_TYPEINFO(arp::realtime::LivePoint, Q_MOVABLE_TYPE);

#endif
