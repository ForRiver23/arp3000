#ifndef ARP_HISTORY_RANGE_BAR_H
#define ARP_HISTORY_RANGE_BAR_H

#include <QDateTime>
#include <QWidget>

class QDateTimeEdit;

namespace arp {
namespace history {

/* 起止时间（到秒）和快捷按钮：今日、昨日、近 7 天、本月、上月。起止是 [起, 止)。 */
class RangeBar : public QWidget {
    Q_OBJECT

public:
    explicit RangeBar(QWidget *parent = nullptr);

    QDateTime from() const;
    QDateTime to() const;
    void setRange(const QDateTime &from, const QDateTime &to);
    /* 快捷：0 今日、1 昨日、2 近 7 天、3 本月、4 上月。 */
    void applyQuick(int which);

private:
    QDateTimeEdit *m_from;
    QDateTimeEdit *m_to;
};

}  // namespace history
}  // namespace arp

#endif
