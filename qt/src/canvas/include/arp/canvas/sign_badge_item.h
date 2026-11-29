#ifndef ARP_CANVAS_SIGN_BADGE_ITEM_H
#define ARP_CANVAS_SIGN_BADGE_ITEM_H

#include "arp/canvas/export.h"

#include "arp/canvas/element_info.h"

#include <QGraphicsItem>
#include <QList>
#include <QRectF>
#include <QString>

namespace arp {
namespace canvas {

/* 角标上的一块：同一短字、同一类（闭锁或提示）的标示牌合成一块，count 是块数。 */
struct SignBadge {
    QString text;
    int count = 1;
    bool blocking = false;
};

/* 把一个设备的在挂牌按短字合成角标：闭锁类在前、提示类在后，各类内按第一次出现的顺序。 */
ARP_CANVAS_EXPORT QList<SignBadge> signBadgesOf(const QList<ElementSignInfo> &signs);
/* 角标上写的字：一块写「禁合」，多块写「禁合×2」。 */
ARP_CANVAS_EXPORT QString signBadgeLabel(const SignBadge &badge);

/*
 * 运行画面上一次设备的安全标示牌角标（docs/ui/sld-runtime.md 第 8.3 节）：小圆角牌一块一行往上摞，
 * 第一块的左下角对着图形本体右上角（各隔 2），不压设备主符号、不压从顶边中间引出的连线，也不压摆在
 * 图形右侧垂直居中的名称；横向只占最宽一块，不伸到相邻设备上。闭锁类红底白字、提示类黄底黑字，
 * 外圈 1 像素白描边与合位红、检修黄分开。
 * 不闪、不收鼠标（点、右键都落到下面的图元上），不随图元旋转。
 */
class ARP_CANVAS_EXPORT SignBadgeItem : public QGraphicsItem {
public:
    explicit SignBadgeItem(const QString &elementId, QGraphicsItem *parent = nullptr);

    QString elementId() const { return m_elementId; }
    /* body 是图元图形本体在场景里的范围。 */
    void setBadges(const QList<SignBadge> &badges, const QRectF &body);
    const QList<SignBadge> &badges() const { return m_badges; }

    QRectF boundingRect() const override;
    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget) override;

    /* 角标牌的高（场景单位），与人工置数的小方牌一样高。 */
    static const qreal kHeight;

private:
    QString m_elementId;
    QList<SignBadge> m_badges;
    QList<QRectF> m_chips;
    QRectF m_bounds;
};

}  // namespace canvas
}  // namespace arp

#endif
