#include "arp/report/report_period.h"

#include "arp/report/report_constants.h"

#include <QObject>
#include <QTime>

namespace arp {
namespace report {

namespace {

/* 偏移的取值上限，防止库里的异常值让日期运算溢出。 */
const qint64 kMaxOffset = 100000;

} // namespace

ReportPeriod::ReportPeriod(int reportType, const QDate &date)
    : m_type(reportType == kReportTypeMonthly || reportType == kReportTypeYearly ? reportType
                                                                                : kReportTypeDaily)
{
    if (m_type == kReportTypeMonthly) {
        m_first = QDate(date.year(), date.month(), 1);
    } else if (m_type == kReportTypeYearly) {
        m_first = QDate(date.year(), 1, 1);
    } else {
        m_first = date;
    }
}

QDateTime ReportPeriod::end() const
{
    if (m_type == kReportTypeMonthly) {
        return QDateTime(m_first.addMonths(1), QTime(0, 0));
    }
    if (m_type == kReportTypeYearly) {
        return QDateTime(m_first.addYears(1), QTime(0, 0));
    }
    return QDateTime(m_first.addDays(1), QTime(0, 0));
}

QDateTime ReportPeriod::slotStart(qint64 offset) const
{
    const int bounded = static_cast<int>(qBound(-kMaxOffset, offset, kMaxOffset));
    if (m_type == kReportTypeMonthly) {
        return QDateTime(m_first.addDays(bounded), QTime(0, 0));
    }
    if (m_type == kReportTypeYearly) {
        return QDateTime(m_first.addMonths(bounded), QTime(0, 0));
    }
    return QDateTime(m_first, QTime(0, 0)).addSecs(static_cast<qint64>(bounded) * 3600);
}

bool ReportPeriod::isSlotValid(qint64 offset) const
{
    if (m_type != kReportTypeMonthly) {
        return true;
    }
    /* 负偏移是上个月的日子，照常取；超出本月天数的不取（2 月没有 30 日）。 */
    return offset < m_first.daysInMonth();
}

QString ReportPeriod::slotLabel(qint64 offset) const
{
    const QDateTime at = slotStart(offset);
    if (m_type == kReportTypeMonthly) {
        if (offset >= 0 && offset < m_first.daysInMonth()) {
            return QObject::tr("%1日").arg(at.date().day());
        }
        return offset < 0 ? at.toString(QStringLiteral("MM-dd")) : QString();
    }
    if (m_type == kReportTypeYearly) {
        if (offset >= 0 && offset < 12) {
            return QObject::tr("%1月").arg(at.date().month());
        }
        return at.toString(QStringLiteral("yyyy-MM"));
    }
    if (offset >= 0 && offset <= 24) {
        return QStringLiteral("%1:00").arg(offset, 2, 10, QLatin1Char('0'));
    }
    return at.toString(QStringLiteral("MM-dd HH:00"));
}

QString ReportPeriod::title() const
{
    if (m_type == kReportTypeMonthly) {
        return m_first.toString(QStringLiteral("yyyy-MM"));
    }
    if (m_type == kReportTypeYearly) {
        return m_first.toString(QStringLiteral("yyyy"));
    }
    return m_first.toString(QStringLiteral("yyyy-MM-dd"));
}

} // namespace report
} // namespace arp
