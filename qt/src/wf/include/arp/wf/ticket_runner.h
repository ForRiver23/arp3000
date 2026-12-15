#ifndef ARP_WF_TICKET_RUNNER_H
#define ARP_WF_TICKET_RUNNER_H

#include "arp/wf/export.h"

#include "arp/wf/operation.h"
#include "arp/wf/state_view.h"
#include "arp/wf/ticket.h"
#include "arp/operate/sign_types.h"
#include "arp/operate/wf_types.h"

#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QtGlobal>

#include <functional>
#include <memory>

namespace arp {
namespace wf {

class Checker;
class ControlSink;
class SignStore;
class TicketStore;
class WfConfig;

// 操作票的预演和执行。一次只处理一张票。
//
// 预演（rehearse）：复制实时断面为模拟断面，逐项用校验器在模拟断面上校验，通过的项把目标位置写进
// 模拟断面再校下一项；提示项跳过，检查项核对模拟断面上的位置。
// 任一项不通过即预演失败（票仍是已开票），
// 全部通过时票改为预演通过。
//
// 执行（execute）：系统参数要求预演（ISNEEDREHEARSEBEFOREEXE）时未预演通过的票拒绝执行。
// 从执行票的 CURRENTEXEITEMNO（第一项未执行的）起逐项：
//  - 遥控项：在实时断面（叠加已确认的人工项）上再校验一次，通过后经 ControlSink 下发，
//    等调用方交回遥控结果（controlFinished），成功后等状态遥信变到目标位置；
//  - 人工项：有状态遥信时先校验，再等操作人确认（confirmItem），确认后按目标位置记入执行断面；
//  - 提示项：等操作人确认；检查项：核对执行断面上的位置。
// 任一项失败（五防不通过、下发失败、遥控失败或超时、位置不到位、检查不符、操作人中止）即停下：
// 该项记失败，后续项不再下发，票中止并归档。全部完成时票完成并归档。
// 逐项方式（EXECUTEMODE 逐项）下每一项开始前发 itemReady，等 proceed。
class ARP_WF_EXPORT TicketRunner : public QObject {
    Q_OBJECT
public:
    // config、store、checker 不归本类所有。checker 一般是 Gate。
    TicketRunner(const WfConfig *config, TicketStore *store, Checker *checker,
                 QObject *parent = nullptr);
    ~TicketRunner() override;

    // 票内自动挂牌项的可选画面定位回调：若目标设备在当前画面上有对应图元，返回其画面文件名与图元坐标以便同步写入 SIGNDATA。
    typedef std::function<bool(qint64, QString *, qint64 *, qint64 *)> PictureSignResolver;

    // 实时断面、遥控出口与挂牌存取，执行前要设好。不归本类所有。
    void setLiveView(const StateView *view);
    void setControlSink(ControlSink *sink);
    void setSignStore(SignStore *store);
    void setPictureSignResolver(const PictureSignResolver &resolver);
    void setControlResultTimeoutMs(int ms);
    void setPositionTimeoutMs(int ms);
    void setPositionPollMs(int ms);

    bool busy() const;
    qint64 currentTicket() const;
    qint64 currentItem() const;

    // 开始预演。忙、票不存在或已结束时返回假。结果经 rehearsalFinished 交回。
    bool rehearse(qint64 ticketId, QString *error);
    // 开始执行。who 里由调用方给 OPERATOR、SUPERVISOR、WATCH、EXECUTEMODE、CREATETICKETMODE 及
    // 厂站、间隔等票头信息；ID、名称、STARTTIME、TICKETNO、CURRENTEXEITEMNO、EXECUTERESULT
    // 由本类填。
    // 票已在执行中（上次中断）时接着 CURRENTEXEITEMNO 执行，who 不用。
    bool execute(qint64 ticketId, const arp::WFEXECUTETICKET &who, QString *error);

    // 逐项方式：开始下一项。
    void proceed();
    // 人工项、提示项：操作人确认已完成。
    void confirmItem();
    // 操作人中止（预演或执行）。
    void abort(const QString &reason);
    // 遥控结果：调用方取到 scada 的遥控结果后交回。不是当前票、当前项的结果不理会。
    void controlFinished(qint64 ticketId, qint64 itemIndex, bool succeeded, const QString &message);

signals:
    void rehearsalItemChecked(qint64 ticketId, qint64 itemIndex,
                              const arp::wf::CheckResult &result);
    void rehearsalFinished(qint64 ticketId, bool passed, qint64 failedItem, const QString &message);
    void itemReady(qint64 ticketId, qint64 itemIndex);
    void itemStarted(qint64 ticketId, qint64 itemIndex);
    void itemAwaitingConfirmation(qint64 ticketId, qint64 itemIndex);
    void itemFinished(qint64 ticketId, qint64 itemIndex, bool succeeded, const QString &message);
    void executionFinished(qint64 ticketId, bool completed, qint64 stoppedItem,
                           const QString &message);
    // 票内挂牌/摘牌项已落库提交，提示调用方刷新配置缓存与界面标示牌。
    void signsChanged();

private:
    enum class Phase {
        Idle,
        Rehearsing,
        WaitProceed,
        Checking,
        WaitControl,
        WaitPosition,
        WaitConfirm,
        Finishing,  // 正在收尾（写库、归档），不再接受操作
    };

    // 预演
    void scheduleRehearsal(int index);
    void rehearseItem(int index);
    void onRehearsalChecked(quint64 token, int index, const CheckResult &result);
    void finishRehearsal(bool passed, qint64 failedItem, const QString &message);
    // 执行
    void scheduleItem(int index);
    void startItem(int index);
    void onExecutionChecked(quint64 token, int index, const CheckResult &result);
    void onControlTimeout();
    void onPositionPoll();
    void completeItem(const QString &message);
    void failItem(const QString &message);
    void finishExecution(bool completed, const QString &message);
    // 工具
    void checkItem(int index, bool rehearsal);
    OperationRequest requestOf(const arp::WFTICKETITEM &item, bool rehearsal) const;
    bool positionReached(const StateView &view, const arp::WFTICKETITEM &item, bool *known) const;
    void resetRun();

    const WfConfig *m_config;
    TicketStore *m_store;
    Checker *m_checker;
    const StateView *m_live;
    ControlSink *m_sink;
    SignStore *m_signStore;
    PictureSignResolver m_pictureSignResolver;
    int m_controlTimeoutMs;
    int m_positionTimeoutMs;
    int m_positionPollMs;

    Phase m_phase;
    quint64 m_token;  // 每次开始、中止都换一个，作废还没回来的校验回调
    Ticket m_ticket;
    TicketState m_rehearsalInitialState;
    arp::WFEXECUTETICKET m_execution;
    int m_index;                                 // 当前项在 m_ticket.items 里的下标
    std::shared_ptr<SimulatedStateView> m_view;  // 预演的模拟断面或执行断面（异步校验引用计数保活）
    QList<arp::HISSIGNDATA> m_simSigns;          // 预演中随挂/摘牌项推演的虚拟在挂牌集合
    qint64 m_nextSimSignId;
    QTimer m_controlTimer;
    QTimer m_positionTimer;
    QElapsedTimer m_positionClock;
};

}  // namespace wf
}  // namespace arp

#endif
