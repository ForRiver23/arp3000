#ifndef ARP_SCADA_SCADA_EVENT_STORE_H
#define ARP_SCADA_SCADA_EVENT_STORE_H

#include "arp/scada/records.h"

#include "arp/db/database.h"

#include <QJsonArray>
#include <QList>
#include <QString>

namespace arp {
namespace scada {

// 事件入库的缓冲。运行库产生的事件先排成带绑定参数的语句放进内存，按加入的顺序执行。
// 遇到第一条失败就停下：失败的那条和后面的都留在缓冲里，等库恢复后从它继续，不丢也不乱序。
class ScadaEventStore {
public:
    // 事件缓冲只允许这 6 类固定语句模板，反序列化落地文件时不执行任意 SQL。
    enum class StatementKind {
        Cos = 0,
        Soe = 1,
        Limit = 2,
        Operation = 3,
        Ack = 4,
        Sequences = 5
    };

    struct Statement {
        StatementKind kind;
        QList<arp::DbParam> params;

        Statement() : kind(StatementKind::Cos) {}
    };

    ScadaEventStore();

    void addCos(const HtCosLog &row);
    void addSoe(const HtSoeLog &row);
    void addLimit(const HtBreakLimitLog &row);
    void addOperation(const HtOperationLog &row);
    // 变位确认：把 HTCOSLOG 中 LOCALID 为指定值的行标记为已确认，确认人写入 ACKPERSON。
    // 确认一个遥信点：该点所有未确认的 HTCOSLOG 行写成 FLAGACK = 1、ACKPERSON。
    // 按点而不是按某一行：主备切换后新主机不知道是哪一行，两台机器按同一规则确认，结果一致。
    void addAck(qint64 yxSignalId, const QString &person);
    // 把四个序号推进到 HTLOCALID 的对应列（COSID、SOEID、OVERLIMITID、OPERATIONID）。
    void addSequences(qint64 cos, qint64 soe, qint64 limit, qint64 oper);

    // 按顺序执行缓冲。maxBatches <= 0 表示写空全部缓冲，> 0 表示单次调用最多提交这么多批事务（防止单 tick 阻塞）。
    // 全部执行的批次均成功返回 true（有预算限制时缓冲可能仍有剩余，用 pending() 检查）；失败返回 false。
    bool flush(arp::db::Database *db, QString *error, int maxBatches = 0);
    int pending() const;
    // 启动时把落地文件里的语句放回缓冲最前面，它们比之后产生的事件更早。
    void prepend(const QList<Statement> &statements);
    const QList<Statement> &statements() const;

    // 缓冲与 JSON 互转，供落地到本机文件。参数的种类与取值都保留，恢复后语义不变。
    QJsonArray toJson() const;
    static bool fromJson(const QJsonArray &array, QList<Statement> *out);
    // 崩溃恢复去重：删掉落地文件里已经写入库的事件 INSERT（LOCALID 不大于该表当前最大序号），
    // 防止进程在提交成功与删除落地文件之间被强杀后，重启补写撞主键永久卡死。返回跳过的条数。
    static int filterCommitted(QList<Statement> *statements, qint64 maxCos, qint64 maxSoe,
                               qint64 maxLimit, qint64 maxOper);

    // DATETIME 列的绑定值：本地时间，文本格式 yyyy-MM-dd HH:mm:ss（与 SqlDialect::dateParam 一致；
    // 毫秒另写 MSEC / STARTMS 列，避免 MySQL DATETIME(0) 对半秒以上小数进位）。
    static arp::DbParam dateTime(qint64 epochMs);

private:
    QList<Statement> m_statements;
};

}  // namespace scada
}  // namespace arp

#endif
