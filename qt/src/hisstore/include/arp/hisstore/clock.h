#ifndef ARP_HISSTORE_CLOCK_H
#define ARP_HISSTORE_CLOCK_H

#include <QElapsedTimer>
#include <QtGlobal>

namespace arp {
namespace hisstore {

/*
 * 历史存储用的时钟。
 * 墙钟返回系统时间。加速时钟只给自检用：虚拟时间从 startMs 开始，
 * 每真实走 1 毫秒，虚拟时间走 scale 毫秒。产品运行时不用加速时钟。
 */
class Clock {
public:
    static Clock wall();
    static Clock accelerated(qint64 startMs, double scale);

    qint64 nowMs() const;
    bool isAccelerated() const;
    double scale() const;

private:
    Clock(bool accelerated, qint64 startMs, double scale);

    bool m_accelerated;
    qint64 m_startMs;
    double m_scale;
    QElapsedTimer m_timer;
};

} // namespace hisstore
} // namespace arp

#endif
