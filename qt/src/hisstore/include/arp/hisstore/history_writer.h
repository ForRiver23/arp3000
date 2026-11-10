#ifndef ARP_HISSTORE_HISTORY_WRITER_H
#define ARP_HISSTORE_HISTORY_WRITER_H

#include "arp/hisstore/day_record.h"

#include <QList>
#include <QString>

namespace arp {

class ArpDb;

namespace hisstore {

/*
 * 把一天的统计写进 HTDAYSTORE_DATA，主键是 LINKID 加 YMD。
 * 已有这一天的行就更新，没有就插入。ID 与 LINKID 相同。
 * 通过 arp::ArpDb 的参数化执行（ABI 版本 2）：占位符 ? 绑定所有值，二进制直接绑定字节，
 * 不拼字面量，所以没有转义问题。日期占位符在 oracle、dameng 下写成 TO_DATE(?, ...)，
 * 其他驱动直接绑定文本。读回曲线用同一套方式读二进制列。
 */
class HistoryWriter {
public:
    explicit HistoryWriter(arp::ArpDb *db);

    bool writeDay(qint64 linkId, const DayRecord &day, QString *error);

    /* 读当天已有的曲线。found 为假表示没有这一行。 */
    bool readCurve(qint64 linkId, qint64 dayStartMs, QList<double> *values, bool *found,
                   QString *error);

    /* 断开后关闭并重新打开连接。 */
    bool reconnect(QString *error);

private:
    arp::ArpDb *m_db;
};

} // namespace hisstore
} // namespace arp

#endif
