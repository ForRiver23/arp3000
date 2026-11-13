#ifndef ARP_REPORT_REPORT_SIGNAL_MAPPER_H
#define ARP_REPORT_REPORT_SIGNAL_MAPPER_H

#include "arp/report/report_schema.h"

#include <QList>
#include <QRect>

namespace arp {
namespace report {

class ReportDocument;

/*
 * 编辑时把信号和时间铺到选区上。坐标里 x 是列、y 是行。
 *
 * 信号（applyBindings）：按报表的时间轴方向铺。纵向时间轴（时间在行上）每个信号占选区的一列，
 * 选区内这一列的每一行都绑定同一个信号，运行时按各行的时间单元格取不同时段；横向时每个信号占一行。
 * 信号个数多于列（行）数时多出的不铺。单元格的 LINKID 是 HTDAYSTORE.ID，SIGNALID、SIGTYPE、
 * SIGNALNAME、BAYNAME、EQUIPNAME 取自登记，VALUETYPE 是给定的取值类型。
 *
 * 时间轴（fillTimeAxis）：纵向时把选区第一列从上到下设成偏移 0、1、2…的时间单元格，横向时设选区第一行。
 */
class ReportSignalMapper {
public:
    static int applyBindings(ReportDocument *document, const QRect &area,
                             const QList<HTDAYSTORE> &registrations, int valueType);

    static int fillTimeAxis(ReportDocument *document, const QRect &area);
};

} // namespace report
} // namespace arp

#endif
