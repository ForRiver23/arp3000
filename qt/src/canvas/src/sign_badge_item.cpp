#include "arp/canvas/sign_badge_item.h"

#include "arp/ui/metrics.h"
#include "arp/ui/symbol_colors.h"

#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QPen>

namespace arp {
namespace canvas {

namespace {

// 角标与图形本体、各块之间的空隙，块内左右留白，字的像素大小（场景单位，同人工置数的小方牌）。
const qreal kGap = 2.0;
const qreal kPadding = 4.0;
const int kFontPixels = 12;

QFont badgeFont() {
    QFont font(arp::ui::Metrics::fontFamily());
    font.setPixelSize(kFontPixels);
    font.setBold(true);
    return font;
}

}  // namespace

const qreal SignBadgeItem::kHeight = 18.0;

QList<SignBadge> signBadgesOf(const QList<ElementSignInfo> &signs) {
    QList<SignBadge> blocking;
    QList<SignBadge> notice;
    for (int i = 0; i < signs.size(); ++i) {
        const ElementSignInfo &sign = signs.at(i);
        QList<SignBadge> &group = sign.blocking ? blocking : notice;
        bool merged = false;
        for (int j = 0; j < group.size() && !merged; ++j) {
            if (group.at(j).text == sign.shortText) {
                group[j].count += 1;
                merged = true;
            }
        }
        if (!merged) {
            SignBadge badge;
            badge.text = sign.shortText;
            badge.blocking = sign.blocking;
            group.append(badge);
        }
    }
    return blocking + notice;
}

QString signBadgeLabel(const SignBadge &badge) {
    return badge.count > 1 ? QStringLiteral("%1×%2").arg(badge.text).arg(badge.count) : badge.text;
}

SignBadgeItem::SignBadgeItem(const QString &elementId, QGraphicsItem *parent)
    : QGraphicsItem(parent), m_elementId(elementId) {
    setAcceptedMouseButtons(Qt::NoButton);
    setAcceptHoverEvents(false);
    setFlag(QGraphicsItem::ItemIsSelectable, false);
    setFlag(QGraphicsItem::ItemIsFocusable, false);
}

void SignBadgeItem::setBadges(const QList<SignBadge> &badges, const QRectF &body) {
    prepareGeometryChange();
    m_badges = badges;
    m_chips.clear();
    const QFontMetricsF metrics(badgeFont());
    // 一块一行往上摞：最要紧的（闭锁类）贴着本体右上角，横向只占最宽一块的宽度，不伸到右边相邻
    // 设备的图形上（间隔排得密时一排摆开会压住旁边的接地刀闸）。
    const qreal left = body.right() + kGap;
    qreal top = body.top() - kGap - kHeight;
    for (int i = 0; i < m_badges.size(); ++i) {
        const qreal width =
            qMax(kHeight, metrics.horizontalAdvance(signBadgeLabel(m_badges.at(i))) + kPadding * 2);
        m_chips.append(QRectF(left, top, width, kHeight));
        top -= kHeight + kGap;
    }
    m_bounds = QRectF();
    for (int i = 0; i < m_chips.size(); ++i) {
        m_bounds = m_bounds.united(m_chips.at(i));
    }
    m_bounds = m_bounds.adjusted(-1.0, -1.0, 1.0, 1.0);
    update();
}

QRectF SignBadgeItem::boundingRect() const { return m_bounds; }

void SignBadgeItem::paint(QPainter *painter, const QStyleOptionGraphicsItem *option,
                          QWidget *widget) {
    Q_UNUSED(option);
    Q_UNUSED(widget);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setRenderHint(QPainter::TextAntialiasing, true);
    painter->setFont(badgeFont());
    for (int i = 0; i < m_chips.size() && i < m_badges.size(); ++i) {
        const SignBadge &badge = m_badges.at(i);
        const QRectF chip = m_chips.at(i);
        // 颜色见 SymbolColors（sld-style 第 13 节）：闭锁类安全红底白字，
        // 提示类检修黄底黑字，白描边。
        painter->setPen(QPen(arp::ui::SymbolColors::signOutline(), 1.0));
        painter->setBrush(badge.blocking ? arp::ui::SymbolColors::signBan()
                                         : arp::ui::SymbolColors::maintenanceTag());
        painter->drawRoundedRect(chip, 2.0, 2.0);
        painter->setPen(badge.blocking ? arp::ui::SymbolColors::signBanText()
                                       : arp::ui::SymbolColors::signNoticeText());
        painter->drawText(chip, Qt::AlignCenter, signBadgeLabel(badge));
    }
    painter->restore();
}

}  // namespace canvas
}  // namespace arp
