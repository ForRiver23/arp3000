#include "arp/hisstore/curve_codec.h"

#include <QDataStream>
#include <QtGlobal>

namespace arp {
namespace hisstore {

QByteArray CurveCodec::encode(const QList<double> &values) {
    QByteArray blob;
    QDataStream stream(&blob, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_5_0);
    stream << static_cast<qint32>(kMagic);
    stream << static_cast<qint32>(kVersion);
    stream << static_cast<qint32>(values.size());
    for (int i = 0; i < values.size(); ++i) {
        stream << values.at(i);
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

double CurveCodec::missingValue() {
    return qQNaN();
}

bool CurveCodec::isMissing(double value) {
    return qIsNaN(value);
}

} // namespace hisstore
} // namespace arp
