#include "arp/report/report_period.h"

#include "arp/report/report_constants.h"

#include <QObject>
#include <QTime>

namespace arp {
namespace report {

namespace {

/* 偏移的取值上限，防止库里的异常值让日期运算溢出。 */
const qint64 kMaxOffset = 100000;

int normalizedNormalPeriod(int reportType)
{
    const int t = normalizeReportType(reportType);
    return t == kReportTypeMonthly || t == kReportTypeYearly ? t : kReportTypeDaily;
}

} // namespace

ReportPeriod::ReportPeriod(int reportType, const QDate &date)
    : m_type(normalizedNormalPeriod(reportType))
    , m_span(24)
    , m_minutesOffset(0)
    , m_customRange(false)
{
    if (m_type == kReportTypeMonthly) {
        const QDate first(date.year(), date.month(), 1);
        m_start = QDateTime(first, QTime(0, 0));
        m_span = first.daysInMonth();
    } else if (m_type == kReportTypeYearly) {
        m_start = QDateTime(QDate(date.year(), 1, 1), QTime(0, 0));
        m_span = 12;
    } else {
        m_start = QDateTime(date, QTime(0, 0));
        m_span = 24;
    }
}

ReportPeriod::ReportPeriod(int reportType, const QDateTime &baseStart, int span, int minutesOffset)
    : m_type(normalizedNormalPeriod(reportType))
    , m_span(span)
    , m_minutesOffset(qBound(0, minutesOffset, 59))
    , m_customRange(true)
{
    const QDate date = baseStart.isValid() ? baseStart.date() : QDate::currentDate();
    if (m_type == kReportTypeMonthly) {
        m_start = QDateTime(date, QTime(0, 0));
        m_span = span > 0 ? qBound(1, span, 31) : date.daysInMonth();
        if (date.day() == 1 && m_span == date.daysInMonth()) {
            m_customRange = false;
        }
    } else if (m_type == kReportTypeYearly) {
        const QDate first(date.year(), date.month(), 1);
        m_start = QDateTime(first, QTime(0, 0));
        m_span = span > 0 ? qBound(1, span, 12) : 12;
        if (first.month() == 1 && m_span == 12) {
            m_customRange = false;
        }
    } else {
        const QTime t = baseStart.isValid() ? QTime(baseStart.time().hour(), baseStart.time().minute(), 0)
                                            : QTime(0, 0);
        m_start = QDateTime(date, t);
        m_span = span > 0 ? qBound(1, span, 25) : 24;
        if (t == QTime(0, 0) && m_span == 24) {
            m_customRange = false;
        }
    }
}

QDateTime ReportPeriod::end() const
{
    if (m_type == kReportTypeMonthly) {
        return QDateTime(m_start.date().addDays(m_span), QTime(0, 0));
    }
    if (m_type == kReportTypeYearly) {
        return QDateTime(m_start.date().addMonths(m_span), QTime(0, 0));
    }
    return m_start.addSecs(static_cast<qint64>(m_span) * 3600);
}

bool ReportPeriod::is15MinSlot(qint64 offset) const
{
    return m_type == kReportTypeDaily && offset >= kTimeOffset15MinBase;
}

QDateTime ReportPeriod::slotStart(qint64 offset) const
{
    const qint64 bounded = qBound(-kMaxOffset, offset, kMaxOffset);
    if (is15MinSlot(bounded)) {
        return m_start.addSecs((bounded - kTimeOffset15MinBase) * 900);
    }
    if (m_type == kReportTypeMonthly) {
        return QDateTime(m_start.date().addDays(static_cast<int>(bounded)), QTime(0, 0));
    }
    if (m_type == kReportTypeYearly) {
        return QDateTime(m_start.date().addMonths(static_cast<int>(bounded)), QTime(0, 0));
    }
    return m_start.addSecs(bounded * 3600 + static_cast<qint64>(m_minutesOffset) * 60);
}

QDateTime ReportPeriod::slotEnd(qint64 offset) const
{
    if (is15MinSlot(offset)) {
        return slotStart(offset).addSecs(900);
    }
    return slotStart(offset + 1);
}

bool ReportPeriod::isSlotValid(qint64 offset) const
{
    if (is15MinSlot(offset)) {
        return slotStart(offset) <= end();
    }
    if (m_type == kReportTypeMonthly) {
        /* 负偏移是上个月的日子，照常取；超出本查询跨度天数的不取（2 月没有 30 日）。 */
        return offset < m_span;
    }
    if (m_type == kReportTypeYearly && m_customRange) {
        return offset < m_span;
    }
    if (m_type == kReportTypeDaily && m_customRange) {
        return offset <= m_span;
    }
    return true;
}

QString ReportPeriod::slotLabel(qint64 offset) const
{
    const QDateTime at = slotStart(offset);
    if (m_type == kReportTypeMonthly) {
        if (offset >= 0 && offset < m_span) {
            return m_customRange ? at.toString(QStringLiteral("MM-dd"))
                                 : QObject::tr("%1日").arg(at.date().day());
        }
        return offset < 0 ? at.toString(QStringLiteral("MM-dd")) : QString();
    }
    if (m_type == kReportTypeYearly) {
        if (offset >= 0 && offset < m_span) {
            return m_customRange ? at.toString(QStringLiteral("yyyy-MM"))
                                 : QObject::tr("%1月").arg(at.date().month());
        }
        return offset < 0 ? at.toString(QStringLiteral("yyyy-MM")) : QString();
    }
    if (is15MinSlot(offset)) {
        if (at == m_start.addDays(1) && m_start.time() == QTime(0, 0)) {
            return QStringLiteral("24:00");
        }
        return at.toString(QStringLiteral("HH:mm"));
    }
    if (!m_customRange && offset >= 0 && offset <= 24) {
        return QStringLiteral("%1:%2")
            .arg(offset, 2, 10, QLatin1Char('0'))
            .arg(m_minutesOffset, 2, 10, QLatin1Char('0'));
    }
    if (m_customRange && offset >= 0 && offset <= m_span) {
        return at.date() == m_start.date() ? at.toString(QStringLiteral("HH:mm"))
                                           : at.toString(QStringLiteral("MM-dd HH:mm"));
    }
    return at.toString(QStringLiteral("MM-dd HH:mm"));
}

QString ReportPeriod::title() const
{
    if (m_type == kReportTypeMonthly) {
        return m_start.date().toString(QStringLiteral("yyyy-MM"));
    }
    if (m_type == kReportTypeYearly) {
        return m_start.date().toString(QStringLiteral("yyyy"));
    }
    if (m_customRange) {
        return QObject::tr("%1 %2h").arg(m_start.toString(QStringLiteral("yyyy-MM-dd HH:mm"))).arg(m_span);
    }
    return m_start.date().toString(QStringLiteral("yyyy-MM-dd"));
}

QString ReportPeriod::rangeText() const
{
    if (m_type == kReportTypeDaily) {
        return QObject::tr("%1 ～ %2")
            .arg(m_start.toString(QStringLiteral("yyyy-MM-dd HH:mm")),
                 end().toString(QStringLiteral("yyyy-MM-dd HH:mm")));
    }
    return QObject::tr("%1 ～ %2")
        .arg(m_start.date().toString(QStringLiteral("yyyy-MM-dd")),
             end().date().addDays(-1).toString(QStringLiteral("yyyy-MM-dd")));
}

} // namespace report
} // namespace arp
