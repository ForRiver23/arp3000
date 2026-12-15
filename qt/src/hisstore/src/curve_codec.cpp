#include "arp/hisstore/curve_codec.h"

#include <QDataStream>
#include <QtGlobal>

#include <cmath>

namespace arp {
namespace hisstore {

QByteArray CurveCodec::encode(const QList<double> &values) {
    if (values.size() > kMaxPoints) {
        return QByteArray();
    }
    QByteArray blob;
    QDataStream stream(&blob, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_5_0);
    stream << static_cast<qint32>(kMagic);
    stream << static_cast<qint32>(kVersion);
    stream << static_cast<qint32>(values.size());
    for (int i = 0; i < values.size(); ++i) {
        const double v = values.at(i);
        stream << (std::isfinite(v) ? v : missingValue());
    }
    return blob;
}

bool CurveCodec::decode(const QByteArray &blob, QList<double> *values) {
    if (values == nullptr) {
        return false;
    }
    QDataStream stream(blob);
    stream.setVersion(QDataStream::Qt_5_0);
    qint32 magic = 0;
    qint32 version = 0;
    qint32 count = 0;
    stream >> magic >> version >> count;
    if (stream.status() != QDataStream::Ok || magic != kMagic || version != kVersion) {
        return false;
    }
    if (count < 0 || count > kMaxPoints) {
        return false;
    }
    QList<double> decoded;
    for (qint32 i = 0; i < count; ++i) {
        double value = 0.0;
        stream >> value;
        if (stream.status() != QDataStream::Ok) {
            return false;
        }
        decoded.append(value);
    }
    if (!stream.atEnd()) {
        return false;
    }
    *values = decoded;
    return true;
}

QByteArray CurveCodec::encodeChanges(const QList<HistoryPoint> &points, qint64 baseMs) {
    if (points.size() > kMaxPoints) {
        return QByteArray();
    }
    QByteArray blob;
    QDataStream stream(&blob, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_5_0);
    stream << static_cast<qint32>(kMagic);
    stream << static_cast<qint32>(kVersionChanges);
    stream << static_cast<qint32>(points.size());
    for (int i = 0; i < points.size(); ++i) {
        const HistoryPoint &point = points.at(i);
        const qint64 offset = point.timeMs - baseMs;
        if (offset < 0 || offset > 0x7fffffffLL) {
            return QByteArray();
        }
        stream << static_cast<qint32>(offset);
        stream << (std::isfinite(point.value) ? point.value : missingValue());
        stream << static_cast<qint32>(point.quality);
    }
    return blob;
}

bool CurveCodec::decodeChanges(const QByteArray &blob, qint64 baseMs, QList<HistoryPoint> *points) {
    if (points == nullptr) {
        return false;
    }
    QDataStream stream(blob);
    stream.setVersion(QDataStream::Qt_5_0);
    qint32 magic = 0;
    qint32 version = 0;
    qint32 count = 0;
    stream >> magic >> version >> count;
    if (stream.status() != QDataStream::Ok || magic != kMagic || version != kVersionChanges) {
        return false;
    }
    if (count < 0 || count > kMaxPoints) {
        return false;
    }
    QList<HistoryPoint> decoded;
    for (qint32 i = 0; i < count; ++i) {
        qint32 offset = 0;
        double value = 0.0;
        qint32 quality = 0;
        stream >> offset >> value >> quality;
        if (stream.status() != QDataStream::Ok || offset < 0) {
            return false;
        }
        decoded.append(HistoryPoint(baseMs + offset, value, quality));
    }
    if (!stream.atEnd()) {
        return false;
    }
    *points = decoded;
    return true;
}

double CurveCodec::missingValue() {
    return qQNaN();
}

bool CurveCodec::isMissing(double value) {
    return !std::isfinite(value);
}

} // namespace hisstore
} // namespace arp
