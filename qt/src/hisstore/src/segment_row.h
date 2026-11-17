#ifndef ARP_HISSTORE_SEGMENT_ROW_H
#define ARP_HISSTORE_SEGMENT_ROW_H

#include "arp/hisstore/history_backend.h"

#include <QByteArray>
#include <QString>
#include <QtGlobal>

namespace arp {
namespace hisstore {

/*
 * HTDAYSTORE_DATA 的一行（模块内部用）。关系库后端与 ClickHouse 后端都经它在段和行之间换算，
 * 两种库存的内容逐字节一样，查询层看不出差别。
 *  - 分钟级：一天一行，YMD 是本地零点，CURVEVALUE 是版本 1 的时段数组（缺数为 NaN），
 *    CLOCKVALUE 是 24 个整点值；遥脉段 CLOCKMETER 是整点表底，CLOCKVALUE 是整点增量。
 *  - 秒级：一小时一行，YMD 是整点，CURVEVALUE 是版本 2 的变化点，CLOCKVALUE、CLOCKMETER 为空。
 *  - 统计列来自段的 stats；PEAKVALUE、VALLEYVALUE 写的是最大、最小值。
 * 时刻都是 Unix 纪元毫秒；库里的日期只到秒，读回的统计时刻是截到秒的。
 */
struct SegmentRow {
    qint64 LINKID;
    qint64 YMD;
    // 统计列有没有值：没有时 MAXVALUE 到 VALLEYVALUE 都写空。单个统计值是 NaN 时也写空。
    bool hasStats;
    double MAXVALUE;
    double MINVALUE;
    qint64 MAXTIME;
    qint64 MINTIME;
    double AVGVALUE;
    double SUMVALUE;
    bool hasClock;
    QByteArray CLOCKVALUE;
    bool hasMeter;
    QByteArray CLOCKMETER;
    bool hasCurve;
    QByteArray CURVEVALUE;

    SegmentRow();
};

/* 段换成一行。时段长度不合法、变化点超出一小时时返回假。 */
bool rowFromSegment(const Segment &segment, SegmentRow *row, QString *error);

/* 读回的一行换成段。storeMode 决定曲线的格式；秒级的曲线解不开时返回假。 */
bool segmentFromRow(const SegmentRow &row, int storeMode, Segment *segment, QString *error);

} // namespace hisstore
} // namespace arp

#endif
