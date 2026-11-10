#ifndef ARP_STUDIO_FIELD_RULES_H
#define ARP_STUDIO_FIELD_RULES_H

#include "arp/studio/schema.h"

#include <QString>

namespace arp {
namespace studio {

/* CFGSYSUSER.PASSWORD：组态页只显示「已设置 / 未设置」，不回显、不写回。 */
bool isPasswordColumn(const QString &table, const QString &column);
QString passwordDisplay(const QString &stored);

/*
 * 按列定义校验一个值：数字列要是数字（主键要是整数），日期列是 yyyy-MM-dd 或 yyyy-MM-dd HH:mm:ss，
 * 文本列不超长，非空列不为空。通过时把规范化后的值写到 normalized。
 */
bool checkField(const QString &table, const ColumnDef &column, bool primaryKey,
                const QString &value, QString *normalized, QString *error);

/* 表格里显示的文字：口令显示状态，BLOB 显示「二进制」，其余原样。 */
QString presentationText(const ColumnDef &column, const QString &table, const QString &stored);

}  // namespace studio
}  // namespace arp

#endif
