#include "arp/history/range_bar.h"

#include "arp/ui/metrics.h"

#include <QDateTimeEdit>
#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>

namespace arp {
namespace history {

RangeBar::RangeBar(QWidget *parent) : QWidget(parent) {
    setObjectName(QStringLiteral("history.range"));
    QHBoxLayout *row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(ui::Metrics::gap());
    QLabel *label = new QLabel(tr("时间"), this);
    m_from = new QDateTimeEdit(this);
    m_from->setObjectName(QStringLiteral("history.from"));
    m_to = new QDateTimeEdit(this);
    m_to->setObjectName(QStringLiteral("history.to"));
    const QString format = QStringLiteral("yyyy-MM-dd HH:mm:ss");
    m_from->setDisplayFormat(format);
    m_to->setDisplayFormat(format);
    m_from->setCalendarPopup(true);
    m_to->setCalendarPopup(true);
    label->setBuddy(m_from);
    row->addWidget(label);
    row->addWidget(m_from);
    row->addWidget(new QLabel(tr("至"), this));
    row->addWidget(m_to);
    const QString names[] = {tr("今日"), tr("昨日"), tr("近 7 天"), tr("本月"), tr("上月")};
    for (int i = 0; i < 5; ++i) {
        QToolButton *button = new QToolButton(this);
        button->setObjectName(QStringLiteral("history.quick%1").arg(i));
        button->setText(names[i]);
        button->setToolButtonStyle(Qt::ToolButtonTextOnly);
        row->addWidget(button);
        connect(button, &QToolButton::clicked, this, [this, i]() { applyQuick(i); });
    }
    applyQuick(0);
}

QDateTime RangeBar::from() const { return m_from->dateTime(); }

QDateTime RangeBar::to() const { return m_to->dateTime(); }

void RangeBar::setRange(const QDateTime &from, const QDateTime &to) {
    m_from->setDateTime(from.toLocalTime());
    m_to->setDateTime(to.toLocalTime());
}

void RangeBar::applyQuick(int which) {
    const QDate today = QDate::currentDate();
    const QDate monthStart(today.year(), today.month(), 1);
    QDate start = today;
    QDate end = today.addDays(1);
    switch (which) {
        case 1:
            start = today.addDays(-1);
            end = today;
            break;
        case 2:
            start = today.addDays(-6);
            break;
        case 3:
            start = monthStart;
            end = monthStart.addMonths(1);
            break;
        case 4:
            start = monthStart.addMonths(-1);
            end = monthStart;
            break;
        default:
            break;
    }
    setRange(QDateTime(start, QTime(0, 0)), QDateTime(end, QTime(0, 0)));
}

}  // namespace history
}  // namespace arp
