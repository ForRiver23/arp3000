#ifndef ARP_CONFIG_CONFIG_VALUES_H
#define ARP_CONFIG_CONFIG_VALUES_H

#include "arp/config/config_row.h"
#include "arp/config/export.h"

#include "arp/model/signal_calc.h"

#include <QString>
#include <QVariant>

namespace arp {
namespace config {

/*
 * 按原列名（大写）取装载出来的一列，供按列名逐列展示整张点表的地方用（实时数据窗口）。
 * 整数列给 qlonglong，实数列给 double，文本列给 QString，时间列给 QDateTime，二进制列给 QByteArray。
 * 库里是 NULL 的列、表里没有的列名都给无效的 QVariant：调用方按自己的缺省值处理。
 * 列名与类型来自装载规格，与 load* 读的列一致。
 */
ARP_CONFIG_EXPORT QVariant columnValue(const ConfigRow<arp::RTANALOG> &row, const QString &column);
ARP_CONFIG_EXPORT QVariant columnValue(const ConfigRow<arp::RTDIGITAL> &row, const QString &column);
ARP_CONFIG_EXPORT QVariant columnValue(const ConfigRow<arp::RTCONTROL> &row, const QString &column);
ARP_CONFIG_EXPORT QVariant columnValue(const ConfigRow<arp::RTPOWER> &row, const QString &column);
ARP_CONFIG_EXPORT QVariant columnValue(const ConfigRow<arp::RTCALCULATION> &row,
                                       const QString &column);

} // namespace config
} // namespace arp

#endif
