#ifndef ARP_STUDIO_COLUMN_LABELS_H
#define ARP_STUDIO_COLUMN_LABELS_H

#include <QString>

/* 界面上的表名和列名。存储、过滤和读写仍使用结构里的原列名。 */
namespace arp {
namespace studio {

QString columnLabel(const QString& column);
QString tableLabel(const QString& table);


}  // namespace studio
}  // namespace arp

#endif
