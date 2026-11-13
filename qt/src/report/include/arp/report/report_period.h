#ifndef ARP_REPORT_REPORT_PERIOD_H
#define ARP_REPORT_REPORT_PERIOD_H

#include <QDate>
#include <QDateTime>
#include <QString>
#include <QtGlobal>

namespace arp {
namespace report {

/*
 * 报表周期与时段，按本地时间。
 *  - 日报：date 当天 00:00 起一天，时段单位是小时；
 *  - 月报：date 所在月 1 日 00:00 起一个月，单位是天；
 *  - 年报：date 所在年 1 月 1 日 00:00 起一年，单位是月。
 * 时间单元格的 OFFSETTIME 是时段相对周期起点的偏移，单位如上。偏移可以超出周期
 * （日报的 24 是次日 00:00，常用于表底），只有月报里超出本月天数的日偏移不是有效时段。
 * 本部署不跨夏令时（与 hisstore 一致），小时按 3600 秒累加。
 */
class ReportPeriod {
public:
    ReportPeriod(int reportType, const QDate &date);

    int reportType() const { return m_type; }
    QDateTime start() const { return slotStart(0); }
    QDateTime end() const;

    QDateTime slotStart(qint64 offset) const;
    QDateTime slotEnd(qint64 offset) const { return slotStart(offset + 1); }
    bool isSlotValid(qint64 offset) const;
    /* 时间单元格显示的文字：日报 "08:00"，月报 "5日"，年报 "3月"；超出常规范围时带日期。 */
    QString slotLabel(qint64 offset) const;
    /* 周期的文字：日报 "2026-01-10"，月报 "2026-01"，年报 "2026"。 */
    QString title() const;

private:
    int m_type;
    QDate m_first;
};

} // namespace report
} // namespace arp

#endif
