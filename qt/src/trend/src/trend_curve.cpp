#include "arp/trend/trend_curve.h"

namespace arp {
namespace trend {

bool TrendCurve::isEnergy() const { return registration.SIGTYPE == history::kSigTypePower; }

QList<hisstore::HistoryPoint> TrendCurve::shiftedPoints() const {
    if (shiftMs == 0) {
        return points;
    }
    QList<hisstore::HistoryPoint> out = points;
    for (int i = 0; i < out.size(); ++i) {
        out[i].timeMs += shiftMs;
    }
    return out;
}

}  // namespace trend
}  // namespace arp
