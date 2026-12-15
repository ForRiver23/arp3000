#ifndef ARP_WF_TICKET_STORE_H
#define ARP_WF_TICKET_STORE_H

#include "arp/wf/export.h"

#include "arp/wf/ticket.h"
#include "arp/operate/wf_types.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QList>
#include <QString>
#include <QtGlobal>

#include <functional>

namespace arp {
namespace db {
class Database;
}

namespace wf {

// 操作票的库存取。
//  - 票头 WFTICKET、票项 WFTICKETITEM（按 TICKETID）；典型票、预存票也是 WFTICKET 的行（TICKETTYPE
//    区分）。
//  - 开始执行时写执行票 WFEXECUTETICKET（ID 与 WFTICKET.ID 同值），逐项回填 WFTICKETITEM 的
//    OPERRESULT、OPERTIME 和执行票的 CURRENTEXEITEMNO。
//  - 完成或中止时在一个事务里：改票头状态，写历史票 WFHISTORYTICKET，删执行票。
// 新行的 ID 取该表 MAX(ID) + 1（表没有序列）。多个写方同时开票时可能撞号，
// 现在只有一个写方（操作员站）。
// 库支持事务时多条语句放在一个事务里；不支持时逐条提交。
class ARP_WF_EXPORT TicketStore {
    Q_DECLARE_TR_FUNCTIONS(arp::wf::TicketStore)

public:
    // db 不归本类所有，要已打开。
    explicit TicketStore(db::Database *db);
    db::Database *database() const { return m_db; }

    // 新票：分配 WFTICKET.ID 和各票项的 ID，写票头和票项。ticket->head 的 TICKETTYPE、NAME
    // 由调用方给，
    // DIRID、NODETYPE、CREATETIME、OPERRESULT 没给时用缺省（根目录、票、当前时刻、已开票）。
    bool create(Ticket *ticket, QString *error);
    // 从典型票、预存票等复制一张新票（票项照抄，执行结果清空）。
    bool copyTicket(qint64 sourceId, qint64 TICKETTYPE, const QString &NAME, Ticket *out,
                    QString *error);
    bool load(qint64 ticketId, Ticket *out, QString *error);
    // 某种票的票头，按 ID 升序。
    bool list(qint64 TICKETTYPE, QList<arp::WFTICKET> *out, QString *error);
    // 改票项：整体替换，票回到已开票（要重新预演）。执行中、已结束的票不能改。
    bool replaceItems(qint64 ticketId, const QList<arp::WFTICKETITEM> &items, QString *error);
    bool setState(qint64 ticketId, TicketState state, QString *error);
    // 带前置预期状态的原子条件更新（CAS），防止并发编辑或预演回写覆盖新状态。
    bool compareAndSetState(qint64 ticketId, TicketState expectedState, TicketState newState,
                            QString *error);
    // 预演收尾专用 CAS：同事务核对前置状态与票项内容均未在预演期间被篡改后再写回目标状态。
    bool finishRehearsalState(qint64 ticketId, TicketState expectedState,
                              const QList<arp::WFTICKETITEM> &expectedItems, TicketState newState,
                              QString *error);
    // 审核流转：提交审核（Draft/Rehearsed -> PendingReview）、批准（PendingReview -> Approved）、
    // 退回修改（PendingReview/Approved/ReadyToExecute -> Draft）。
    bool submitForReview(qint64 ticketId, QString *error);
    bool approve(qint64 ticketId, QString *error);
    bool rejectReview(qint64 ticketId, QString *error);
    // 删票（票头和票项）。执行中的票不能删。
    bool remove(qint64 ticketId, QString *error);

    // 取下一个票号（CFGWFTICKETTEMPLATEPARA.TICKETNO 递增或按 TICKETNOGROWMODE 跨月/跨年清零后写回），
    // display 是带前缀（支持 {YYYY}/{MM}/{YYYYMM}）、补零的票号文字。
    // 没有编号参数行时从 1 起，不写回。
    bool nextTicketNo(qint64 *TICKETNO, QString *display, QString *error);
    bool nextTicketNoAt(const QDateTime &when, qint64 *TICKETNO, QString *display, QString *error);
    static QString formatTicketNo(const arp::CFGWFTICKETTEMPLATEPARA *para, qint64 TICKETNO,
                                  const QDateTime &when);

    // 读打印模板参数（WFTICKETTEMPLATEPARA，取 ID 最小的一行）；无行时 found 为假。
    bool loadPrintTemplate(arp::WFTICKETTEMPLATEPARA *out, bool *found, QString *error);
    // 读票号与页眉页脚参数（CFGWFTICKETTEMPLATEPARA，取 ID 最小的一行）；无行时 found 为假。
    bool loadTicketTemplatePara(arp::CFGWFTICKETTEMPLATEPARA *out, bool *found, QString *error);

    // 开始执行：写执行票，票头改为执行中。row.ID 必须是票号（WFTICKET.ID）。
    bool beginExecution(const arp::WFEXECUTETICKET &row, QString *error);
    // 在同一事务内分配下一个票号并写入执行票，防止启动执行失败时产生空跳票号。
    bool allocateAndBeginExecution(arp::WFEXECUTETICKET *row, QString *display, QString *error);
    // 电脑钥匙传票失败且尚未执行任何步骤时，回滚新建的执行票并恢复票头原状态。
    bool cancelUnstartedExecution(qint64 ticketId, TicketState restoreState, QString *error);
    // 交接班续执行中断票时同步更新当班操作人、监护人、值班负责人与执行方式。
    bool updateExecutionContext(const arp::WFEXECUTETICKET &row, QString *error);
    // 执行票；没有时 found 为假。
    bool loadExecution(qint64 ticketId, arp::WFEXECUTETICKET *out, bool *found, QString *error);
    bool listExecutions(QList<arp::WFEXECUTETICKET> *out, QString *error);
    // 回填一项的 OPERRESULT、OPERTIME，执行票的 CURRENTEXEITEMNO 改为 currentItem。
    bool recordItem(qint64 ticketId, const arp::WFTICKETITEM &item, qint64 currentItem,
                    QString *error);
    // 完成或中止：票头状态和 OPERTIME，写历史票（EXECUTERESULT、ENDTIME），删执行票。
    bool finishExecution(qint64 ticketId, TicketState finalState, const QDateTime &ENDTIME,
                         QString *error);
    // 电脑钥匙回传对账：在同一事务内批量回填票项结果并完成/中止归档。
    bool reconcileAndFinishExecution(qint64 ticketId,
                                     const QList<arp::WFTICKETITEM> &updatedItems,
                                     qint64 lastItemIndex, TicketState finalState,
                                     const QDateTime &ENDTIME, QString *error);
    bool reconcileAndFinishExecution(qint64 ticketId,
                                     const QList<arp::WFTICKETITEM> &updatedItems,
                                     qint64 lastItemIndex, TicketState finalState,
                                     const QDateTime &ENDTIME,
                                     const std::function<bool(QString *)> &beforeCommit,
                                     QString *error);
    bool loadHistory(qint64 ticketId, arp::WFHISTORYTICKET *out, bool *found, QString *error);
    bool listHistory(QList<arp::WFHISTORYTICKET> *out, QString *error);

private:
    db::Database *m_db;
};

}  // namespace wf
}  // namespace arp

#endif
