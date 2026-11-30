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

/* 角标上的一块：同一短字、同一作用范围、同一类（闭锁或提示）的标示牌合成一块，count 是块数。
 * text 带作用范围的后缀：所属间隔「禁操·间」、全站「禁操·站」，本设备不带。rank 越小越要紧。 */
struct SignBadge {
    QString text;
    int count = 1;
    bool blocking = false;
    int rank = 0;
};

/* 把一个设备的在挂牌按短字和作用范围合成角标，按要紧程度排：禁操、禁合、禁分、提示；同一档内
 * 按第一次出现的顺序。 */
ARP_CANVAS_EXPORT QList<SignBadge> signBadgesOf(const QList<ElementSignInfo> &signs);
/* 一块的字：一块写「禁合」，多块写「禁合×2」。 */
ARP_CANVAS_EXPORT QString signBadgeLabel(const SignBadge &badge);
/* 主接线图上那一行角标的字：最要紧的一块，后面「+N」是其余的块数，如「禁合×2 +1」。 */
ARP_CANVAS_EXPORT QString signBadgeSummary(const QList<SignBadge> &badges);

/*
 * 运行画面上一次设备的安全标示牌角标（docs/ui/sld-runtime.md 第 8.3 节）：只画一行一块小圆角牌，
 * 写最要紧的一块加「+N」（signBadgeSummary），完整清单在信息卡里。牌的左下角贴住图形本体（贴身的
 * 本体范围，SymbolRenderer::bodyRect）右上角，一眼看得出是这台设备的，不往上摞到上方设备的支线上。
 * 屏幕上的字保底：视图按画面缩放比给 setViewScale，牌以左下角为原点反向放缩，字在屏幕上总在
 * kMinScreenPixels～kMaxScreenPixels 之间（全图缩小时不小于 13 像素，放大看局部时不大过 20 像素）。
 * 闭锁类红底白字、提示类黄底黑字，外圈 1 像素白描边与合位红、检修黄分开。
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

    /* 那一行角标上写的字（signBadgeSummary）。 */
    QString label() const { return m_label; }
    /* 视图的缩放比（画面单位到屏幕像素）：按它反向放缩，字在屏幕上保底、封顶。 */
    void setViewScale(qreal viewScale);
    /* 角标牌的高与字的像素大小（画面单位，未放缩时），屏幕上字的下限、上限。 */
    static const qreal kHeight;
    static const int kFontPixels;
    static const qreal kMinScreenPixels;
    static const qreal kMaxScreenPixels;

private:
    QString m_elementId;
    QList<SignBadge> m_badges;
    QString m_label;
    QRectF m_chip;
    QRectF m_bounds;
};

}  // namespace canvas
}  // namespace arp

#endif
