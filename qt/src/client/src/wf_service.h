#ifndef ARP_CLIENT_WF_SERVICE_H
#define ARP_CLIENT_WF_SERVICE_H

#include "arp/wf/checker.h"
#include "arp/wf/wf_config.h"

#include <QHash>
#include <QObject>
#include <QString>
#include <QtGlobal>

#include <functional>
#include <memory>

namespace arp {
namespace db {
class Database;
}
namespace ui {
class Session;
class UserDirectory;
}  // namespace ui
namespace wf {
class Gate;
class IntegratedChecker;
class LuaRuleEvaluator;
class SignStore;
class SimulatedStateView;
class StateView;
class TicketRunner;
class TicketStore;
}  // namespace wf

namespace client {

class ControlCommandWriter;
class ControlResultSource;
class TicketControlSink;

/*
 * 客户端的五防装配（qt/src/wf/README.md 第五节）：五防配置、校验入口（Gate，按 SYSINFOTABLE.WFTYPE
 * 交一体化或独立装置校验器）、实时断面、操作票的存取与执行器、遥控通道、当班人员。
 * 遥控确认对话框、操作票窗口都从这里取。
 * 独立五防装置的厂家规约驱动还没有：产品里独立装置方式没有校验器，入口一律按「五防不可用」不通过；
 * 自检用模拟五防机的校验器（setDeviceChecker）。
 */
class WfService : public QObject {
    Q_OBJECT

public:
    explicit WfService(QObject *parent = nullptr);
    ~WfService() override;

    /* 从配置库装五防配置，并用这个库存取操作票。库不归本类所有，要已打开并比本对象活得久。 */
    bool load(db::Database *db, QString *error);
    /* 在不打断当前执行器信号连接的前提下从已打开库热重载全套五防配置（设备、遥控、规则、术语与挂牌）；
     * 执行器忙（正在预演或执行）时跳过全量重装、仅刷新在挂牌。 */
    bool reloadTables(QString *error = nullptr);
    /* 直接给配置（自检）。 */
    void setTables(const wf::WfTables &tables);
    /* 操作票的库；为空时没有操作票。 */
    void setDatabase(db::Database *db);
    /* 独立五防装置方式的校验器（DeviceChecker），不归本类所有；为空时该方式按五防不可用。 */
    void setDeviceChecker(wf::Checker *checker);
    /* 票内自动挂牌时的当前画面与图元坐标定位器（同步写 SIGNDATA 用）。 */
    void setPictureSignResolver(
        const std::function<bool(qint64, QString *, qint64 *, qint64 *)> &resolver);
    /* 实时断面（RtdbStateView），不归本类所有；为空时用空断面（状态一律不明）。 */
    void setLiveView(const wf::StateView *view);
    void setWriter(ControlCommandWriter *writer);
    void setResults(ControlResultSource *results);
    void setPeople(const ui::Session *session, const ui::UserDirectory *directory);

    const wf::WfConfig &config() const;
    wf::Checker *gate() const;
    const wf::StateView &liveView() const;
    /* 没有操作票的库时为空。 */
    wf::TicketStore *store() const;
    wf::SignStore *signStore() const;
    wf::TicketRunner *runner() const;
    /* 从已打开的库热刷新标志牌模板与在线挂牌快照；无库或失败时保留现有缓存。 */
    bool refreshActiveSigns(QString *error = nullptr);
    /* 挂牌、摘牌落库之后：热刷新挂牌快照并发 signsChanged（主接线图角标、信息卡、对话框跟着变）。
     */
    bool reloadSigns(QString *error = nullptr);
    TicketControlSink *sink() const;
    ControlCommandWriter *writer() const;
    ControlResultSource *results() const;
    const ui::Session *session() const;
    const ui::UserDirectory *directory() const;

    /* 记下进程内提交审核的操作人（关闭再开操作票窗口也不丢，避免同站本人自审）。 */
    void setReviewSubmitter(qint64 ticketId, const QString &userName);
    QString reviewSubmitter(qint64 ticketId) const;
    void clearReviewSubmitter(qint64 ticketId);

    /* 本站有五防（SYSINFOTABLE.ISWFEXIST 非 0）。 */
    bool hasWf() const;
    /* 遥信对应的遥控（RTDIGITAL.LINKCTRLID，没有时取该设备的遥控）；没有时为 0。 */
    qint64 controlOfDigital(qint64 YXSIGNALID) const;
    /* 设备名、遥控名、遥信名；找不到时为空。 */
    QString equipName(qint64 EQUIPID) const;
    QString controlName(qint64 CTRLSIGNALID) const;

signals:
    /* 配置换了（重新装载）。 */
    void configChanged();
    /* 操作票的执行器换了（换了库）：界面要重新连它的信号。 */
    void runnerChanged();
    /* 在挂的安全标示牌变了（本机挂牌、摘牌，票内挂摘牌项执行，或配置重装后重读）。 */
    void signsChanged();

private:
    /* 按当前配置的五防方式交给一体化或独立装置校验器（Gate 的内层）。 */
    class ModeChecker : public wf::Checker {
    public:
        explicit ModeChecker(WfService *owner);
        void check(const wf::OperationRequest &request, const wf::StateView &view,
                   Callback done) override;

    private:
        WfService *m_owner;
    };

    /* 入口包装：调用 Gate::check 前若连着库先同步刷新在线挂牌，消除配置轮询窗口。 */
    class LiveGate : public wf::Checker {
    public:
        explicit LiveGate(WfService *owner);
        void check(const wf::OperationRequest &request, const wf::StateView &view,
                   Callback done) override;

    private:
        WfService *m_owner;
    };

    void rebuildRunner();
    void drainPendingReload();

    db::Database *m_db;
    wf::WfConfig m_config;
    std::unique_ptr<wf::LuaRuleEvaluator> m_evaluator;
    std::unique_ptr<wf::IntegratedChecker> m_integrated;
    wf::Checker *m_device;
    ModeChecker m_mode;
    std::unique_ptr<wf::Gate> m_gate;
    LiveGate m_liveGate;
    std::unique_ptr<wf::SimulatedStateView> m_empty;
    const wf::StateView *m_live;
    std::unique_ptr<wf::TicketStore> m_store;
    std::unique_ptr<wf::SignStore> m_signStore;
    TicketControlSink *m_sink;
    wf::TicketRunner *m_runner;
    ControlCommandWriter *m_writer;
    ControlResultSource *m_results;
    const ui::Session *m_session;
    const ui::UserDirectory *m_directory;
    std::function<bool(qint64, QString *, qint64 *, qint64 *)> m_pictureSignResolver;
    QHash<qint64, QString> m_reviewSubmitters;
    bool m_pendingReload;
};

}  // namespace client
}  // namespace arp

#endif
