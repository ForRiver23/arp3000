#ifndef ARP_CLIENT_ELEMENT_CARD_H
#define ARP_CLIENT_ELEMENT_CARD_H

#include "arp/canvas/element_info.h"

#include <QFrame>
#include <QList>
#include <QString>

class QGridLayout;
class QLabel;
class QPaintEvent;
class QVBoxLayout;

namespace arp {
namespace client {

/*
 * 运行主接线图的悬停信息卡（docs/ui/sld-runtime.md 第 6 节）：设备名、厂站与间隔、开关位置、挂牌，
 * 每个关联信号的描述、当前值、品质、时标，以及这个设备的未确认告警。样子同程序里的悬停提示：
 * 纸面调色板的白底、深灰细框（Style 画 PE_PanelTipLabel），零样式表；不抢焦点，由 SldView 摆在
 * 鼠标旁边。
 */
class ElementCard : public QFrame {
    Q_OBJECT
public:
    explicit ElementCard(QWidget *parent = nullptr);

    void setInfo(const arp::canvas::ElementInfo &info);
    QString elementId() const { return m_elementId; }
    /* 卡上全部文字，一段一行，自检用。 */
    QString plainText() const;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QLabel *addLabel(const QString &text, QWidget *parent);
    void clearRows();
    void fillSignals(const arp::canvas::ElementInfo &info);
    void fillAlarms(const arp::canvas::ElementInfo &info);
    void fillSigns(const arp::canvas::ElementInfo &info);

    QString m_elementId;
    int m_accentLevel;
    QLabel *m_title;
    QLabel *m_place;
    QLabel *m_state;
    QWidget *m_signalBox;
    QGridLayout *m_signalGrid;
    QWidget *m_alarmBox;
    QVBoxLayout *m_alarmList;
    QWidget *m_signBox;
    QVBoxLayout *m_signList;
    QList<QLabel *> m_rows;
};

}  // namespace client
}  // namespace arp

#endif
