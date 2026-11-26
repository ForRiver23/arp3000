#ifndef ARP_CALC_POINT_SOURCE_H
#define ARP_CALC_POINT_SOURCE_H

#include "arp/calc/export.h"

#include <QtGlobal>

namespace arp {
namespace calc {

/* 取点的信号类型。Lua 里对应 yc、yx、ym、calc 四个函数。 */
enum class PointType { Analog = 1, Digital = 2, Accumulator = 3, Calculation = 4 };

/*
 * 一个点的当前值。quality 是实时库 STATUS 那一套品质位，原样交给脚本；
 * usable 由取点的一方按品质判断（例如 scada 用 arp::scada::quality::blocksValue），
 * 为假时脚本拿到的是缺数。arp_calc 不解释品质位，所以不依赖实时库。
 */
struct PointValue {
    double value = 0.0;
    qint64 quality = 0;
    bool usable = true;
};

/* 取点接口。由宿主实现（scada 进程接实时库，自检接内存表）。 */
class ARP_CALC_EXPORT PointSource {
public:
    virtual ~PointSource();
    /* 找不到这个点时返回假。 */
    virtual bool readPoint(PointType type, qint64 id, PointValue *out) = 0;
};

} // namespace calc
} // namespace arp

#endif
