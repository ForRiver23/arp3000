#ifndef ARP_STUDIO_FIELD_RULES_H
#define ARP_STUDIO_FIELD_RULES_H

#include "arp/studio/export.h"

#include "arp/studio/schema.h"

#include <QString>
#include <QStringList>
#include <QVector>

namespace arp {
namespace studio {

/* CFGSYSUSER.PASSWORD：组态页只显示「已设置 / 未设置」，不回显、不写回。 */
ARP_STUDIO_CORE_EXPORT bool isPasswordColumn(const QString &table, const QString &column);
ARP_STUDIO_CORE_EXPORT QString passwordDisplay(const QString &stored);

/*
 * 按列定义校验一个值：数字列要是数字（主键要是整数），日期列是 yyyy-MM-dd 或 yyyy-MM-dd HH:mm:ss，
 * 文本列不超长，非空列不为空。通过时把规范化后的值写到 normalized。
 */
ARP_STUDIO_CORE_EXPORT bool checkField(const QString &table, const ColumnDef &column, bool primaryKey,
                const QString &value, QString *normalized, QString *error);

/*
 * 按 NS3000-S 信号行级规则校验位掩码、互斥与限值顺序（用于 RTANALOG / RTDIGITAL / RTPOWER）：
 * - RTANALOG：ALARMAVAILBLE 5 位（0..31），已投入限值严格满足 上上限 > 上限 > 下限 > 下下限
 * 且上下限死区不重叠， 差值告警（0x10）要求 ALARMCHANGEVALUE > 0，PROPERTY 计算量(0x08)
 * 与通道采集(0x01) 互斥；
 * - RTDIGITAL：ALARMFLAGOPEN / ALARMFLAGCLOSE 4 位（0..15），PROPERTY 计算量(0x08)/特殊合成(0x80)
 * 与 0x01 互斥， 延时告警（DELAYALARMONFLAG）与计次过滤（FILTERALARMONFLAG）严格互斥；
 * - RTPOWER：PROPERTY 计算量(0x08) 与 0x01 互斥。
 * 返回空列表表示全部合法。
 */
ARP_STUDIO_CORE_EXPORT QStringList checkSignalRowRules(const QString &table, const QVector<QString> &row);

/* 信号位掩码可读文案（供详情属性栏与校验提示使用）。 */
ARP_STUDIO_CORE_EXPORT QString formatAlarmAvailableMask(int mask);
ARP_STUDIO_CORE_EXPORT QString formatDigitalAlarmFlagMask(int mask);
ARP_STUDIO_CORE_EXPORT QString formatSignalPropertyMask(int mask, bool isDigital);

/* 一列的空白值：新行的缺省、选项列「（无）」与解除关联时写的值。有缺省值的列取缺省值；NOT NULL
 * 的数值列取 0 （库里「不关联」的写法，例如 RTDIGITAL.EQUIPID）；其余为空。 */
ARP_STUDIO_CORE_EXPORT QString blankValue(const ColumnDef &column);

/* 表格里显示的文字：口令显示状态，BLOB 显示「二进制」，其余原样。 */
ARP_STUDIO_CORE_EXPORT QString presentationText(const ColumnDef &column, const QString &table, const QString &stored);

}  // namespace studio
}  // namespace arp

#endif
