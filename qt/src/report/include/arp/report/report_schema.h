#ifndef ARP_REPORT_REPORT_SCHEMA_H
#define ARP_REPORT_REPORT_SCHEMA_H

/*
 * 报表用到的表结构。列只来自 db/ghlxagc-scada/source/oracle_structure.sql。
 * REPORTINFO、REPORTINFOU、CELLINFO、CELLINFOU 用 operate/hmi 的 report_types.h（L3 维护）；
 * 那里只列了表名、没展开列的表在这里按原列定义，字段名与列名一致。
 */

#include "report_types.h"

#include "arp/acquire/history_tables.h"

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QtGlobal>

namespace arp {
namespace report {

/*
 * 时间单元格（RPTTIMECELLU，旧表 RPTTIMECELL 列相同）。导出未给出主键，全部列可空。
 * CELLROW、CELLCOL 从 0 起，与 CELLINFOU.ROW1、COL 同一套坐标。
 * OFFSETTIME 是相对报表周期起点的偏移：日报 < 100 为小时、>= 100 为 (offset-100)*15 分钟；
 * 月报为天；年报为月。
 */
struct RPTTIMECELLU {
    qint64 TIMECELLID = 0; // NUMBER，可空
    qint64 REPORTID = 0;   // NUMBER，可空
    qint64 CELLROW = 0;    // NUMBER，可空
    qint64 CELLCOL = 0;    // NUMBER，可空
    qint64 OFFSETTIME = 0; // NUMBER，可空
};

/*
 * 报表工作簿版面表（REPORTFILEINFOU，旧表 REPORTFILEINFO 列相同，旧表主键 ID）。
 * ID 对应 REPORTINFOU.REPORTID；CONTENT 存 UTF-8 JSON 工作簿（网格、合并格、样式、列宽行高、
 * 任意长度公式与静态文字、统计口径等），不再受 CELLINFOU.COMMENT1 50 字符限制。
 */
struct REPORTFILEINFOU {
    qint64 ID = 0;          // NUMBER，不可空
    QString FILENAME;       // VARCHAR2(600)，可空
    qint64 VERSION = 1;     // NUMBER，可空
    QByteArray CONTENT;     // BLOB，可空
    QDateTime LASTSAVETIME; // DATE，可空
};

/*
 * 报表模板缺省参数（REPORTMODEL），主键 REPORTID。
 * 用于新建报表时读取各周期默认 OFFSETTIME（跨度）、ROWDATA、COLDATA、查询区坐标等。
 */
struct REPORTMODEL {
    qint64 REPORTID = 0;      // NUMBER，不可空，主键
    QString REPORTNAME;       // VARCHAR2(80)，可空
    qint64 REPORTTYPE = 0;    // NUMBER，可空
    QDateTime BASEDATE;       // DATE，可空
    qint64 OFFSETTIME = 0;    // NUMBER，可空
    qint64 SITEID = 0;        // NUMBER，可空
    qint64 ROWDATA = 0;       // NUMBER，可空
    qint64 COLDATA = 0;       // NUMBER，可空
    qint64 ROWCAPTION = 0;    // NUMBER，可空
    qint64 COLCAPTION = 0;    // NUMBER，可空
    qint64 ROWQUERY = 0;      // NUMBER，可空
    qint64 COLQUERY = 0;      // NUMBER，可空
    qint64 ISQUERYSHOW = 0;   // NUMBER，可空
    qint64 ISAUTOPRINT = 0;   // NUMBER，可空
    QDateTime PRINTTIME;      // DATE，可空
    qint64 PRINTCOPIES = 1;   // NUMBER，可空
    qint64 REFRESHSEQCOL = 0; // NUMBER，可空
};

/*
 * 事件报表过滤规则（RULEINFOU，旧表 RULEINFO 列相同）。
 * 对应 REPORTTYPE & 0xF0 == 64 的事件类报表。
 */
struct RULEINFOU {
    qint64 RULEID = 0;   // NUMBER，不可空
    qint64 REPORTID = 0; // NUMBER，可空
    QString SQLRULE;     // NVARCHAR2(80)，可空
    QString VIEWRULE;    // NVARCHAR2(80)，可空
    qint64 LOGIC = 0;    // NUMBER，可空
};

/*
 * 历史存储登记（HTDAYSTORE），主键 ID，即 HTDAYSTORE_DATA.LINKID 与 CELLINFOU.LINKID。
 * SIGTYPE：1 遥测、3 遥脉。STOREMODE：1 分钟级（STOREPERIOD 为分钟）、2 秒级（STOREPERIOD 为秒）。
 * 结构与登记清单（读法、树、按信号找）用 hisstore 的 RegistrationList，与历史查询、曲线查询共用一份。
 */
typedef acquire::HTDAYSTORE HTDAYSTORE;

/*
 * 报表运行结果的存档（WEBREPORT），主键 ID。
 * 每次存档一行，DATE_BEGIN、DATE_END 是报表周期，DATE_OPER 是存档时间，WEBFILE 是运行结果的
 * HTML（UTF-8），WEBCREATED 为 1 表示文件已生成，ERRCODE 是缺数单元格的个数（0 表示完整）。
 */
struct WEBREPORT {
    qint64 ID = 0;         // NUMBER，不可空，主键
    qint64 REPORTID = 0;   // NUMBER，可空
    QDateTime DATE_OPER;   // DATE，可空
    QDateTime DATE_BEGIN;  // DATE，可空
    QDateTime DATE_END;    // DATE，可空
    qint64 ERRCODE = 0;    // NUMBER，可空
    qint64 WEBCREATED = 0; // NUMBER，可空
    QByteArray WEBFILE;    // BLOB，可空
};

} // namespace report
} // namespace arp

#endif
