#include "arp/config/config_values.h"

#include "table_specs.h"

#include <QByteArray>
#include <QDateTime>
#include <QLatin1String>

#include <cstddef>

namespace arp {
namespace config {

namespace {

/* 在装载规格里按列名找字段。查找是线性的，一张表几十列。 */
template <typename Row>
QVariant valueOf(const TableSpec<Row> &spec, const ConfigRow<Row> &row, const QString &column) {
    if (row.isNull(column)) {
        return QVariant();
    }
    for (std::size_t i = 0; i < spec.ints.size(); ++i) {
        if (column == QLatin1String(spec.ints[i].name)) {
            return QVariant(static_cast<qlonglong>(row.row.*(spec.ints[i].field)));
        }
    }
    for (std::size_t i = 0; i < spec.reals.size(); ++i) {
        if (column == QLatin1String(spec.reals[i].name)) {
            return QVariant(row.row.*(spec.reals[i].field));
        }
    }
    for (std::size_t i = 0; i < spec.texts.size(); ++i) {
        if (column == QLatin1String(spec.texts[i].name)) {
            return QVariant(row.row.*(spec.texts[i].field));
        }
    }
    for (std::size_t i = 0; i < spec.times.size(); ++i) {
        if (column == QLatin1String(spec.times[i].name)) {
            return QVariant(row.row.*(spec.times[i].field));
        }
    }
    for (std::size_t i = 0; i < spec.blobs.size(); ++i) {
        if (column == QLatin1String(spec.blobs[i].name)) {
            return QVariant(row.row.*(spec.blobs[i].field));
        }
    }
    return QVariant();
}

} // namespace

QVariant columnValue(const ConfigRow<arp::RTANALOG> &row, const QString &column) {
    static const TableSpec<arp::RTANALOG> spec = rtAnalogSpec();
    return valueOf(spec, row, column);
}

QVariant columnValue(const ConfigRow<arp::RTDIGITAL> &row, const QString &column) {
    static const TableSpec<arp::RTDIGITAL> spec = rtDigitalSpec();
    return valueOf(spec, row, column);
}

QVariant columnValue(const ConfigRow<arp::RTCONTROL> &row, const QString &column) {
    static const TableSpec<arp::RTCONTROL> spec = rtControlSpec();
    return valueOf(spec, row, column);
}

QVariant columnValue(const ConfigRow<arp::RTPOWER> &row, const QString &column) {
    static const TableSpec<arp::RTPOWER> spec = rtPowerSpec();
    return valueOf(spec, row, column);
}

QVariant columnValue(const ConfigRow<arp::RTCALCULATION> &row, const QString &column) {
    static const TableSpec<arp::RTCALCULATION> spec = rtCalculationSpec();
    return valueOf(spec, row, column);
}

} // namespace config
} // namespace arp
