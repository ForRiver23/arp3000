#include "arp/front/dispatch_convention.h"

#include <cfloat>
#include <cmath>

namespace arp {
namespace front {

namespace {

const double kCodeMin = -32768.0;
const double kCodeMax = 32767.0;
// 品质位里能上送的部分：IV、NT、SB、BL、OV。
const qint64 kForwardQualityMask = kForwardQualityInvalid | kForwardQualityNonTopical
                                   | kForwardQualitySubstituted | kForwardQualityBlocked
                                   | kForwardQualityOverflow;

// 码值四舍五入并截到 16 位有符号范围。先在 double 上比较（四舍五入后才越界的也算），
// 避免把超大的数转成整数。
qint16 clampCode(double code, bool* overflow)
{
    *overflow = false;
    if (code >= kCodeMax + 0.5) {
        *overflow = true;
        return static_cast<qint16>(kCodeMax);
    }
    if (code <= kCodeMin - 0.5) {
        *overflow = true;
        return static_cast<qint16>(kCodeMin);
    }
    return static_cast<qint16>(std::lround(code));
}

}  // namespace

AnalogForm dispatchAnalogFormOf(qint64 sigSubType)
{
    if (sigSubType == kDispatchAnalogNormalized) {
        return AnalogForm::Normalized;
    }
    if (sigSubType == kDispatchAnalogScaled) {
        return AnalogForm::Scaled;
    }
    return AnalogForm::ShortFloat;
}

double dispatchFullScaleOf(qint64 ycScope, double modelScope)
{
    if (ycScope > 0) {
        return static_cast<double>(ycScope);
    }
    return modelScope > 0.0 ? modelScope : 0.0;
}

double dispatchScaleFactorOf(double scale)
{
    return scale != 0.0 ? scale : 1.0;
}

qint16 dispatchNormalizedOf(double value, double fullScale, bool* overflow)
{
    const double scope = fullScale > 0.0 ? fullScale : 1.0;
    return clampCode(value / scope * kDispatchFullCode, overflow);
}

qint16 dispatchScaledOf(double value, double factor, bool* overflow)
{
    return clampCode(value * factor, overflow);
}

float dispatchShortFloatOf(double value, bool* overflow)
{
    *overflow = false;
    if (value > FLT_MAX) {
        *overflow = true;
        return FLT_MAX;
    }
    if (value < -FLT_MAX) {
        *overflow = true;
        return -FLT_MAX;
    }
    return static_cast<float>(value);
}

quint8 dispatchQualityOf(qint64 status, bool keepSubstituted)
{
    qint64 quality = status & kForwardQualityMask;
    if (!keepSubstituted) {
        quality &= ~static_cast<qint64>(kForwardQualitySubstituted);
    }
    return static_cast<quint8>(quality);
}

}  // namespace front
}  // namespace arp
