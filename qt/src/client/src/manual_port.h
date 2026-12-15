#ifndef ARP_CLIENT_MANUAL_PORT_H
#define ARP_CLIENT_MANUAL_PORT_H

#include "arp/realtime/debug_control_port.h"
#include "arp/realtime/manual_port.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QHash>
#include <QString>

#include <memory>

namespace arp {

namespace db {
class Database;
}

namespace realtime {
class RtdbLiveDataSource;
}

namespace ui {
class Session;
}

namespace client {

/*
 * 实时数据窗口的人工操作出口（客户端）。命令经实时库 writeManual 下发，人工状态读自实时库的断面槽，
 * 结果读自操作记录 HTOPERATIONLOG（按 CTRLSIGID、CTRLTYPE、OPERTYPE 和序号取本次之后的那一条）。
 * 权限：已登录且角色为值班员及以上；实时库没有附着时不能操作。
 * session、live 由任务栏持有，这里只读它们的当前状态。
 */
class RtdbManualPort : public realtime::ManualPort {
public:
    RtdbManualPort(const ui::Session *session, const realtime::RtdbLiveDataSource *live);

    // 配置库连接，用来读操作记录；为空时操作结果读不到，页面会提示到操作记录里查看。
    void setDatabase(db::Database *db);

    bool canOperate(QString *why) const override;
    QString operatorName() const override;
    bool send(int action, int pointType, qint64 pointId, double value, QString *error) override;
    qint64 operationMark() const override;
    bool resultSince(qint64 mark, int action, int pointType, qint64 pointId,
                     QString *result) const override;
    void manualStates(int pointType, QHash<qint64, int> *states) const override;

private:
    void refreshCacheIfNeeded() const;

    const ui::Session *m_session;
    const realtime::RtdbLiveDataSource *m_live;
    db::Database *m_db;
    mutable bool m_cacheReady;
    mutable bool m_dirty;
    mutable qint64 m_lastScanMs;
    mutable qint64 m_reconcileUntilMs;
    mutable rtdb::QueueCursor m_manualCursor;
    // 游标已放到人工命令队列的末尾：附着后第一次读断面时放（之前的旧命令不用对账，整表读一次就是
    // 现状），断开后重来。
    mutable bool m_cursorReady;
    mutable QHash<qint64, int> m_cachedStates[4];
};

class WfService;

// 调试对点窗口专属的遥控与遥调试发令出口（仅维护角色可用，命令走实时库 writeCommand 与 scada 闭环）。
class RtdbDebugControlPort : public realtime::DebugControlPort {
public:
    RtdbDebugControlPort(const ui::Session *session, const realtime::RtdbLiveDataSource *live,
                         WfService *wf);
    ~RtdbDebugControlPort() override;

    // 异步五防校验等待超时（毫秒，<=0 时取 wf::kDeviceAnswerTimeoutMs；自检可调短）。
    void setWfTimeoutMs(int ms);

    bool canControl(QString *why) const override;
    bool send(const realtime::DebugControlRequest &request, qint64 *requestId,
              QString *error) override;
    quint64 mark() const override;
    QList<realtime::DebugControlOutcome> resultsSince(quint64 *mark, bool *lost) override;

private:
    const ui::Session *m_session;
    const realtime::RtdbLiveDataSource *m_live;
    WfService *m_wf;
    int m_wfTimeoutMs;
    std::shared_ptr<bool> m_alive;
};

} // namespace client
} // namespace arp

#endif // ARP_CLIENT_MANUAL_PORT_H
