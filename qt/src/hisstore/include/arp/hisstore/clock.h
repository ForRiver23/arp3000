#ifndef ARP_HISSTORE_CLOCK_H
#define ARP_HISSTORE_CLOCK_H

#include "arp/hisstore/export.h"

#include <QElapsedTimer>
#include <QtGlobal>

namespace arp {
namespace hisstore {

/*
 * 历史存储用的时钟。
 * 墙钟返回系统时间。加速时钟只给自检用：虚拟时间从 startMs 开始，
 * 每真实走 1 毫秒，虚拟时间走 scale 毫秒。产品运行时不用加速时钟。
 * 外部时钟只给自检和基准用：时间就是 *source 的当前值，调用方改它就是走时，
 * 结果与机器快慢无关。source 必须比时钟和它的所有副本活得久。
 */
class ARP_HISSTORE_QUERY_EXPORT Clock {
public:
    static Clock wall();
    static Clock accelerated(qint64 startMs, double scale);
    static Clock external(const qint64 *source);

    qint64 nowMs() const;
    /* 单调毫秒读数（墙钟与加速时钟不受系统墙钟回拨影响；外部时钟跟随 *source）。 */
    qint64 monotonicMs() const;
    bool isAccelerated() const;
    double scale() const;

private:
    Clock(bool accelerated, qint64 startMs, double scale);

    const qint64 *m_source;
    bool m_accelerated;
    qint64 m_startMs;
    double m_scale;
    QElapsedTimer m_timer;
};

} // namespace hisstore
} // namespace arp

#endif
