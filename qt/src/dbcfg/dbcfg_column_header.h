#ifndef ARP_DBCFG_COLUMN_HEADER_H
#define ARP_DBCFG_COLUMN_HEADER_H

#include <QObject>
#include <QString>

namespace arp {
namespace dbcfg {

/* 表头中文。查找键是原列名，界面不显示列名。 */
class DbcfgColumnHeader : public QObject {
    Q_OBJECT

public:
    static QString text(const QString &columnName, bool *found = 0);
};

} // namespace dbcfg
} // namespace arp

#endif
