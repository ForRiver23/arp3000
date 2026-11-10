#ifndef ARP_CANVAS_CHART_SCHEMA_RECORDS_H
#define ARP_CANVAS_CHART_SCHEMA_RECORDS_H

// Realtime: RTANALOG (STOREMODE, STOREPERIOD).
// History / statistic read-only: HTDAYSTORE_DATA (no HTFAULTCURVELOG, no extra curve tables).

#include <QByteArray>
#include <QDate>
#include <QString>
#include <QtGlobal>

namespace arp {
namespace canvas {

enum class ChartElementKind {
    None = 0,
    RealtimeCurve = 1,
    HistoryCurve = 2,
    StatisticChart = 3
};

struct ChartElementConfig {
    ChartElementKind kind = ChartElementKind::None;
    qint64 analogSignalId = 0;
    qint64 storeMode = 0;
    qint64 storePeriod = 0;
    qint64 dayStoreId = 0;
    qint64 linkId = 0;
};

struct HtDayStoreDataRow {
    qint64 ID = 0;
    qint64 LINKID = 0;
    QDate YMD;
    double MAXVALUE = 0.0;
    double MINVALUE = 0.0;
    double AVGVALUE = 0.0;
    double SUMVALUE = 0.0;
    double PEAKVALUE = 0.0;
    double VALLEYVALUE = 0.0;
    QByteArray CURVEVALUE;
};

struct ChartPreviewSeries {
    QString title;
    QList<double> values;
    bool placeholder = false;
};

} // namespace canvas
} // namespace arp

#endif
