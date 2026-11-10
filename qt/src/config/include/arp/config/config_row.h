#ifndef ARP_CONFIG_CONFIG_ROW_H
#define ARP_CONFIG_CONFIG_ROW_H

#include <QString>
#include <QStringList>

namespace arp {
namespace config {

/*
 * 装载出来的一行：模型结构加上这一行里为 SQL NULL 的列名。
 * 模型结构没有空值标志，所以 NULL 的列保持模型默认值（数值 0、文本空串、时间无效）。
 * 要区分「库里是 NULL」和「库里是 0 或空串」，用 isNull(列名)。列名是原列名大写。
 */
template <typename Row>
struct ConfigRow {
    Row row;
    QStringList nullColumns;

    bool isNull(const QString &column) const
    {
        return nullColumns.contains(column);
    }
};

} // namespace config
} // namespace arp

#endif
