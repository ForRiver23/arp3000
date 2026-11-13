#ifndef ARP_REPORT_REPORT_SCHEMA_H
#define ARP_REPORT_REPORT_SCHEMA_H

/*
 * 报表用到的表结构。列只来自 db/ghlxagc-scada/source/oracle_structure.sql。
 * REPORTINFO、REPORTINFOU、CELLINFO、CELLINFOU 用 operate/hmi 的 report_types.h（L3 维护）；
 * 那里只列了表名、没展开列的表在这里按原列定义，字段名与列名一致。
 */

#include "report_types.h"

#include <QtGlobal>

namespace arp {
namespace report {

/*
 * 时间单元格（RPTTIMECELLU，旧表 RPTTIMECELL 列相同）。导出未给出主键，全部列可空。
 * CELLROW、CELLCOL 从 0 起，与 CELLINFOU.ROW1、COL 同一套坐标。
 * OFFSETTIME 是相对报表周期起点的偏移，单位随 REPORTTYPE：日报为小时，月报为天，年报为月。
 */
struct RPTTIMECELLU {
    qint64 TIMECELLID = 0; // NUMBER，可空
    qint64 REPORTID = 0;   // NUMBER，可空
    qint64 CELLROW = 0;    // NUMBER，可空
    qint64 CELLCOL = 0;    // NUMBER，可空
    qint64 OFFSETTIME = 0; // NUMBER，可空
};

} // namespace report
} // namespace arp

#endif
