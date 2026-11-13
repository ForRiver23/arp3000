#ifndef ARP_REPORT_DB_VALUES_H
#define ARP_REPORT_DB_VALUES_H

/*
 * 报表模块内部的数据库小工具：DbValue 与数值、QVariant 互转，绑定参数，取下一个编号。
 * 只在 src/ 里用，不是对外接口。
 */

#include "arp/db/database.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QtGlobal>

namespace arp {
namespace report {

/* 空值为 0。整数写法直接取，带小数的四舍五入。 */
qint64 dbInteger(const DbValue &value);
/* 空值或不是数字时 ok 为假（ok 可为空指针）。 */
double dbReal(const DbValue &value, bool *ok = nullptr);
/* 空值为无效 QVariant，文本为 QString，二进制为 QByteArray。 */
QVariant dbVariant(const DbValue &value);
/* dbVariant 的反向：无效为 NULL，QByteArray 为二进制，数字文本按整数或实数绑定，其余为文本。 */
DbParam dbParam(const QVariant &value);

/* 加双引号的列名或表名，与 hisstore 的写法一致。 */
QString dbName(const QString &name);
/* 用逗号连起来的带引号列名。 */
QString dbNameList(const QStringList &names);
/* n 个用逗号隔开的占位符。 */
QString dbPlaceholders(int count);

/*
 * 日期列（DATE）的占位符与参数，与 hisstore 的写法一致：oracle、dameng 用 TO_DATE(?, ...)，
 * 其他驱动直接接受 'yyyy-MM-dd HH:mm:ss' 文本。精度到秒，按本地时间。
 */
QString dbDateSlot(arp::db::Database *db);
DbParam dbDateParam(qint64 ms);
/* 读回的日期：ISO 或 yyyy-MM-dd HH:mm:ss，解析不了或为空时返回 0。 */
qint64 dbDateMs(const DbValue &value);

/* 没有连接或没打开时返回假并写 error。 */
bool dbReady(arp::db::Database *db, QString *error);

/* 几张表里某列的最大值加一；表都空时为 1。 */
bool dbNextId(arp::db::Database *db, const QStringList &tables, const QString &column, qint64 *next,
              QString *error);

} // namespace report
} // namespace arp

#endif
