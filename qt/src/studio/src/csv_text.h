#ifndef ARP_STUDIO_CSV_TEXT_H
#define ARP_STUDIO_CSV_TEXT_H

#include <QString>
#include <QStringList>

namespace arp {
namespace studio {

/* CSV 字段：含逗号、引号、换行时加引号，引号写两遍。 */
QString csvField(const QString &text);
QString csvLine(const QStringList &fields);
/* 拆一行 CSV（字段里不含换行）。引号不成对时返回 false。 */
bool splitCsvLine(const QString &line, QStringList *fields);

}  // namespace studio
}  // namespace arp

#endif
