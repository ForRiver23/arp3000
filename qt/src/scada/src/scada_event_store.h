#ifndef ARP_SCADA_SCADA_EVENT_STORE_H
#define ARP_SCADA_SCADA_EVENT_STORE_H

#include "arp/scada/records.h"

#include <QString>
#include <QStringList>

namespace arp {
class ArpDb;

namespace scada {

// 事件入库的缓冲。运行库产生的事件先排成 SQL 放进内存，按加入的顺序执行。
// 遇到第一条失败就停下：失败的那条和后面的都留在缓冲里，等库恢复后从它继续，不丢也不乱序。
class ScadaEventStore {
public:
    ScadaEventStore();

    void addCos(const HtCosLog &row);
    void addSoe(const HtSoeLog &row);
    void addLimit(const HtBreakLimitLog &row);
    void addOperation(const HtOperationLog &row);
    // 把四个序号推进到 HTLOCALID 的对应列（COSID、SOEID、OVERLIMITID、OPERATIONID）。
    void addSequences(qint64 cos, qint64 soe, qint64 limit, qint64 oper);

    // 按顺序执行缓冲。全部成功返回 true；否则返回 false，error 是失败的那条的原因。
    bool flush(ArpDb *db, QString *error);
    int pending() const;

    // 字符串字面量。单引号加倍，控制字符换成空格，两端加单引号。
    static QString literal(const QString &text);

private:
    QStringList m_statements;
};

} // namespace scada
} // namespace arp

#endif
