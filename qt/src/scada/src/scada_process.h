#ifndef ARP_SCADA_SCADA_PROCESS_H
#define ARP_SCADA_SCADA_PROCESS_H

#include "scada_event_store.h"

#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/records.h"
#include "arp/scada/runtime.h"

#include "arp/db/database.h"

#include <QHash>
#include <QString>

namespace arp {
namespace scada {

struct ScadaOptions {
    QString instance;
    QString dbConfigPath;
    // 未写入库的缓冲落地到这个文件。进程被强制结束后，下次启动先从它补写。
    QString spoolPath;
    qint64 runForMs = 0;
};

// arp_scada 进程：附着实时库，消费遥测、遥信、SOE 队列，交给 ScadaRuntime 判断，
// 结果回写断面；事件入库；遥控命令经运行库的状态机后下发给前置，前置的结果回来后确认。
class ScadaProcess {
public:
    explicit ScadaProcess(const ScadaOptions &options);

    // 返回进程退出码。启动失败时退出码非 0，并在标准错误说明原因。
    int run();

    // 请求停止。信号处理函数调用它，主循环看到后收尾退出。
    static void requestStop();

private:
    bool attachRealtime(QString *error);
    bool connectDb(QString *error);
    bool seedSequences(QString *error);
    void tick();
    void pumpDigital();
    void pumpAnalog();
    void pumpPower();
    void pumpCommands();
    void pumpResults();
    void pumpAcks();
    bool loadSpool(QString *error);
    void writeSpool();
    void removeSpool();
    void recordEvents(const ScadaEvents &events);
    void recordOperation(const HtOperationLog &log);
    void flushEvents();
    void handleCommand(const arp::rtdb::CommandValue &command);
    void handleResult(const arp::rtdb::ControlResult &result);
    void trackSequence(qint64 localId, qint64 *current);

    ScadaOptions m_options;
    arp::db::Database m_db;
    ScadaRuntime m_runtime;
    ScadaEventStore m_store;
    // 事件序号的当前最大值，与 HTLOCALID 的四列一一对应。
    qint64 m_seqCos;
    qint64 m_seqSoe;
    qint64 m_seqLimit;
    qint64 m_seqOper;
    qint64 m_seqSavedCos;
    qint64 m_seqSavedSoe;
    qint64 m_seqSavedLimit;
    qint64 m_seqSavedOper;
    qint64 m_lastRetryMs;
    bool m_dbOk;
    // 未确认的变位：遥信点 YXSIGNALID 到它最近一条 HTCOSLOG 行的 LOCALID。
    QHash<qint64, qint64> m_unacked;
};

}  // namespace scada
}  // namespace arp

#endif
