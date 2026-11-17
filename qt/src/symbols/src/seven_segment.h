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
 * 七段数码管：时间图元和遥测读数用。字形自己画，不靠字库，各机器一样。
 * 认得 0～9、「-」「:」「.」和空格，其他字符按空格。每位先用 off 画全部七段（暗段），再用 on 画亮段，
 * 看起来像真的数码管。文字按高度排开，放不下时按宽度缩小，在 rect 里居中。
 */
void drawSevenSegment(QPainter *painter, const QRectF &rect, const QString &text, const QColor &on,
                      const QColor &off);

}  // namespace detail
}  // namespace symbols
}  // namespace arp

#endif
