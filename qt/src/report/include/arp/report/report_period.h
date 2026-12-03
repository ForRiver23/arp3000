#ifndef ARP_REPORT_REPORT_PERIOD_H
#define ARP_REPORT_REPORT_PERIOD_H

#include "arp/report/export.h"

#include <QDate>
#include <QDateTime>
#include <QString>
#include <QtGlobal>

namespace arp {
namespace report {

/*
 * 报表周期与时段，按本地时间。
 *  - 日报（17）：默认 date 当天 00:00 起 24 小时，支持自定义起始时分与跨度（1～25 小时）及整点分钟偏移；
 *    RPTTIMECELLU.OFFSETTIME < 100 为小时偏移，>= 100 为 15 分钟偏移（(offset - 100) * 15 分钟）。
 *  - 月报（18）：默认 date 所在月 1 日 00:00 起整月，支持自定义起始日与跨度（1～31 天）；单位是天。
 *  - 年报（19）：默认 date 所在年 1 月 1 日 00:00 起整年，支持自定义起始月与跨度（1～12 月）；单位是月。
 * 本部署不跨夏令时（与 hisstore 一致），小时按 3600 秒累加。
 */
class ARP_REPORT_EXPORT ReportPeriod {
public:
    ReportPeriod(int reportType, const QDate &date);
    ReportPeriod(int reportType, const QDateTime &baseStart, int span, int minutesOffset = 0);

    int reportType() const { return m_type; }
    int span() const { return m_span; }
    int minutesOffset() const { return m_minutesOffset; }
    bool isCustomRange() const { return m_customRange; }

    QDateTime start() const { return m_start; }
    QDateTime end() const;

    bool is15MinSlot(qint64 offset) const;
    QDateTime slotStart(qint64 offset) const;
    QDateTime slotEnd(qint64 offset) const;
    bool isSlotValid(qint64 offset) const;
    /* 时间单元格显示的文字：日报 "08:00"（含 15 分钟与分钟偏移），月报 "5日"，年报 "3月"。 */
    QString slotLabel(qint64 offset) const;
    /* 周期的文字：日报 "2026-01-10"，月报 "2026-01"，年报 "2026"。 */
    QString title() const;
    /* 查询范围文字，用于 ISQUERYSHOW=1 写入查询区单元格。 */
    QString rangeText() const;

private:
    int m_type;
    QDateTime m_start;
    int m_span;
    int m_minutesOffset;
    bool m_customRange;
};

} // namespace report
} // namespace arp

#endif
