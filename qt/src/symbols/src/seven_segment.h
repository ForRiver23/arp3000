#ifndef ARP_SYMBOLS_SEVEN_SEGMENT_H
#define ARP_SYMBOLS_SEVEN_SEGMENT_H

#include <QColor>
#include <QRectF>
#include <QString>

class QPainter;

namespace arp {
namespace symbols {
namespace detail {

/*
 * 七段数码管：时间、遥测读数、主变档位用。字形自己画，不靠字库，各机器一样。
 * 认得 0～9、「-」「:」「.」和空格，其他字符按空格。只画亮段，不画灭的段：灭段压得再暗也和
 * 亮段同一色相，跳动的数字底下透出一个个「8」，9 看着像 8，越限的红字压在绿底纹上（用户
 * 2026-12-04「背景存在与数字跳动颜色一致的数值导致显示不清晰」）。
 * 文字按高度排开，放不下时按宽度缩小，在 rect 里居中。
 */
void drawSevenSegment(QPainter *painter, const QRectF &rect, const QString &text, const QColor &on);

}  // namespace detail
}  // namespace symbols
}  // namespace arp

#endif
