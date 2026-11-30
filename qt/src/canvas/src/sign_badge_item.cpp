#include "arp/canvas/sign_badge_item.h"

#include "arp/ui/metrics.h"
#include "arp/ui/symbol_colors.h"

#include <QCoreApplication>
#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QPen>

namespace arp {
namespace canvas {

namespace {

// 牌内左右留白（画面单位，未放缩时）。
const qreal kPadding = 4.0;
// 作用范围（CFGSIGNMODEL.BANOBJECT）：1 所属间隔、2 全站。同 wf_convention.h，画布不依赖五防库。
const qint64 kScopeBay = 1;
const qint64 kScopeSite = 2;

QFont badgeFont() {
    QFont font(arp::ui::Metrics::fontFamily());
    font.setPixelSize(SignBadgeItem::kFontPixels);
    font.setBold(true);
    return font;
}

/* 要紧程度：禁操（合分都拦）最要紧，其次禁合（多是「有人工作」）、禁分，提示类最后。 */
int rankOf(const ElementSignInfo &sign) {
    if (!sign.blocking) {
        return 3;
    }
    if (sign.BANTYPE == 1) {
        return 1;
    }
    if (sign.BANTYPE == 2) {
        return 2;
    }
    return 0;
}

QString scopedText(const ElementSignInfo &sign) {
    if (sign.BANOBJECT == kScopeSite) {
        return QCoreApplication::translate("arp::canvas::SignBadgeItem", "%1·站")
            .arg(sign.shortText);
    }
    if (sign.BANOBJECT == kScopeBay) {
        return QCoreApplication::translate("arp::canvas::SignBadgeItem", "%1·间")
            .arg(sign.shortText);
    }
    return sign.shortText;
}

}  // namespace

const qreal SignBadgeItem::kHeight = 18.0;
const int SignBadgeItem::kFontPixels = 12;
const qreal SignBadgeItem::kMinScreenPixels = 13.0;
const qreal SignBadgeItem::kMaxScreenPixels = 20.0;

QList<SignBadge> signBadgesOf(const QList<ElementSignInfo> &signs) {
    QList<SignBadge> out;
    for (int i = 0; i < signs.size(); ++i) {
        const ElementSignInfo &sign = signs.at(i);
        const QString text = scopedText(sign);
        bool merged = false;
        for (int j = 0; j < out.size() && !merged; ++j) {
            if (out.at(j).text == text && out.at(j).blocking == sign.blocking) {
                out[j].count += 1;
                merged = true;
            }
        }
        if (merged) {
            continue;
        }
        SignBadge badge;
        badge.text = text;
        badge.blocking = sign.blocking;
        badge.rank = rankOf(sign);
        // 按要紧程度插到同档的最后：同档内保持第一次出现的顺序。
        int at = out.size();
        while (at > 0 && out.at(at - 1).rank > badge.rank) {
            --at;
        }
        out.insert(at, badge);
    }
    return out;
}

QString signBadgeLabel(const SignBadge &badge) {
    return badge.count > 1 ? QStringLiteral("%1×%2").arg(badge.text).arg(badge.count) : badge.text;
}

QString signBadgeSummary(const QList<SignBadge> &badges) {
    if (badges.isEmpty()) {
        return QString();
    }
    int rest = 0;
    for (int i = 1; i < badges.size(); ++i) {
        rest += badges.at(i).count;
    }
    const QString first = signBadgeLabel(badges.first());
    return rest > 0 ? QStringLiteral("%1 +%2").arg(first).arg(rest) : first;
}

SignBadgeItem::SignBadgeItem(const QString &elementId, QGraphicsItem *parent)
    : QGraphicsItem(parent), m_elementId(elementId) {
    setAcceptedMouseButtons(Qt::NoButton);
    setAcceptHoverEvents(false);
    setFlag(QGraphicsItem::ItemIsSelectable, false);
    setFlag(QGraphicsItem::ItemIsFocusable, false);
}

void SignBadgeItem::setViewScale(qreal viewScale) {
    if (viewScale <= 0.0) {
        return;
    }
    // 屏幕上的字 = kFontPixels × 本项放缩 × 视图缩放：夹在下限、上限之间。放缩原点是本项原点
    // （本体右上角），牌的左下角一直贴着它。
    const qreal screen = kFontPixels * viewScale;
    const qreal wanted = qBound(kMinScreenPixels, screen, kMaxScreenPixels);
    // 放大最多 4 倍：视图缩放比异常小（视口还没展开）时牌不会在画面坐标里膨胀成一大块。
    setScale(qMin(wanted / screen, 4.0));
}

void SignBadgeItem::setBadges(const QList<SignBadge> &badges, const QRectF &body) {
    prepareGeometryChange();
    m_badges = badges;
    m_label = signBadgeSummary(badges);
    const QFontMetricsF metrics(badgeFont());
    // 锚点是本体右上角（场景坐标）；牌在锚点右上方，左下角贴住锚点。
    setPos(body.topRight());
    const qreal width = qMax(kHeight, metrics.horizontalAdvance(m_label) + kPadding * 2);
    m_chip = m_label.isEmpty() ? QRectF() : QRectF(0.0, -kHeight, width, kHeight);
    m_bounds = m_chip.isNull() ? QRectF() : m_chip.adjusted(-1.0, -1.0, 1.0, 1.0);
    update();
}

QRectF SignBadgeItem::boundingRect() const { return m_bounds; }

void SignBadgeItem::paint(QPainter *painter, const QStyleOptionGraphicsItem *option,
                          QWidget *widget) {
    Q_UNUSED(option);
    Q_UNUSED(widget);
    if (m_badges.isEmpty() || m_chip.isNull()) {
        return;
    }
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setRenderHint(QPainter::TextAntialiasing, true);
    painter->setFont(badgeFont());
    // 颜色见 SymbolColors（sld-style 第 13 节）：按最要紧的一块定底色，闭锁类安全红底白字，
    // 提示类检修黄底黑字，白描边。
    const bool blocking = m_badges.first().blocking;
    painter->setPen(QPen(arp::ui::SymbolColors::signOutline(), 1.0));
    painter->setBrush(blocking ? arp::ui::SymbolColors::signBan()
                               : arp::ui::SymbolColors::maintenanceTag());
    painter->drawRoundedRect(m_chip.adjusted(0.5, 0.5, -0.5, -0.5), 2.0, 2.0);
    painter->setPen(blocking ? arp::ui::SymbolColors::signBanText()
                             : arp::ui::SymbolColors::signNoticeText());
    painter->drawText(m_chip, Qt::AlignCenter, m_label);
    painter->restore();
}

}  // namespace canvas
}  // namespace arp
