#ifndef ARP_UI_CSV_TEXT_H
#define ARP_UI_CSV_TEXT_H

#include "arp/ui/export.h"

#include <QString>
#include <QStringList>

namespace arp {
namespace ui {

/*
 * 导出表格用的 CSV 文本（逗号分隔、UTF-8）。历史查询、报表、实时库点核对、通讯监视记录、组态的
 * 装置模板导出共用这一份，原先各模块各写一个 csvField。
 */

/* CSV 字段：含逗号、引号、回车或换行时加引号，引号写两遍。 */
ARP_UI_EXPORT QString csvField(const QString &text);
/* 一行：各字段按 csvField 处理后用逗号连起来（不带行尾）。 */
ARP_UI_EXPORT QString csvLine(const QStringList &fields);
/* 拆一行 CSV（字段里不含换行），字段原样不去空白。引号不成对时返回 false。 */
ARP_UI_EXPORT bool splitCsvLine(const QString &line, QStringList *fields);

} // namespace ui
} // namespace arp

#endif
