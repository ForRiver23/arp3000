#ifndef ARP_REPORT_REPORT_SIGNAL_MAPPER_H
#define ARP_REPORT_REPORT_SIGNAL_MAPPER_H

#include "arp/report/export.h"
#include "arp/report/report_schema.h"

#include <QList>
#include <QRect>
#include <QtGlobal>

namespace arp {
namespace report {

class ReportDocument;

/*
 * 编辑时把信号和时间铺到选区上，或批量清空选区绑定。坐标里 x 是列、y 是行。
 *
 *  - applyBindings：沿用旧版 VALUETYPE（statType = 0），运行时按对齐时间格偏移。
 *  - applyStatBindings：NS3000-S 47 种位域统计码（4352～8966），自动沿时间轴递增偏移
 *    （15 分钟类步长 15 分钟），并写入小数位与 UP/LOW 合格率限值。
 *  - fillTimeAxis：设置时间轴单元格，支持自定义起始偏移和日报 15 分钟编码（offset + 100）。
 *  - clearBindings：批量清除选区内的信号绑定、时间格、文字与公式。
 */
class ARP_REPORT_EXPORT ReportSignalMapper {
public:
    static int applyBindings(ReportDocument *document, const QRect &area,
                             const QList<HTDAYSTORE> &registrations, int valueType);

    static int applyStatBindings(ReportDocument *document, const QRect &area,
                                 const QList<HTDAYSTORE> &registrations, int statType,
                                 qint64 startOffset, int decimals, bool hasUpLimit = false,
                                 double upLimit = 100.0, bool hasLowLimit = false,
                                 double lowLimit = 0.0);

    static int fillTimeAxis(ReportDocument *document, const QRect &area);
    static int fillTimeAxis(ReportDocument *document, const QRect &area, qint64 startOffset,
                            bool fifteenMinuteMode);

    static int clearBindings(ReportDocument *document, const QRect &area);
};

} // namespace report
} // namespace arp

#endif
