#include "arp/front/dispatch_convention.h"

#include <QtNetwork/QHostAddress>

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

bool parseHostNetPortParam(const QString& text, HostNetParam* out)
{
    if (out == nullptr) {
        return false;
    }
    *out = HostNetParam();
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) {
        return false;
    }
    const QStringList parts = trimmed.split(QLatin1Char(','));
    if (parts.size() < 3) {
        return false;
    }
    bool countOk = false;
    bool portOk = false;
    const int n = parts.at(0).trimmed().toInt(&countOk);
    const int port = parts.at(1).trimmed().toInt(&portOk);
    if (!countOk || n < 1 || n > 6 || !portOk || port < 0 || port > 65535) {
        return false;
    }
    int ipSlotCount = n;
    if (parts.size() >= 2 + 2 * n + 2) {
        // 双网带 A/B 网关：2 + 2n + 2
        ipSlotCount = 2 * n;
    } else if (parts.size() == 2 + n + 1) {
        // 单网带 A 网关：2 + n + 1
        ipSlotCount = n;
    } else if (n >= 2 && parts.size() >= 2 + 2 * n) {
        // 双网省去网关：2 + 2n
        ipSlotCount = 2 * n;
    } else if (parts.size() >= 2 + n) {
        // 单网省去网关：2 + n
        ipSlotCount = n;
    } else {
        return false;
    }
    out->masterCount = n;
    out->listenPort = port;
    for (int i = 0; i < ipSlotCount; ++i) {
        const QString rawIp = parts.at(2 + i).trimmed();
        if (rawIp.isEmpty() || rawIp == QLatin1String("0.0.0.0")) {
            continue;
        }
        QHostAddress addr;
        if (!addr.setAddress(rawIp)) {
            continue;
        }
        bool v4Ok = false;
        const quint32 v4 = addr.toIPv4Address(&v4Ok);
        const QString canonical = v4Ok ? QHostAddress(v4).toString() : addr.toString();
        if (!out->allowedIps.contains(canonical)) {
            out->allowedIps.append(canonical);
        }
    }
    return true;
}

qint16 dispatchNormalizedOf(double value, double fullScale, bool* overflow, int fullCode)
{
    const double scope = fullScale > 0.0 ? fullScale : 1.0;
    const double codeScale = fullCode > 0 ? static_cast<double>(fullCode) : kDispatchFullCode;
    return clampCode(value / scope * codeScale, overflow);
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
