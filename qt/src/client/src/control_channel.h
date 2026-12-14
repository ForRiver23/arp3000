#ifndef ARP_CLIENT_CONTROL_CHANNEL_H
#define ARP_CLIENT_CONTROL_CHANNEL_H

#include "arp/wf/control_sink.h"

#include <QList>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QtGlobal>

namespace arp {
namespace wf {
class TicketRunner;
class WfConfig;
}  // namespace wf

namespace client {

/*
 * 客户端的遥控通道：遥控确认对话框和操作票的遥控项都经这里下发和读回结果。
 * 下发经命令队列（实时库 writeCommand），命令里带五防结果、操作人、监护人、票号与项号（rtdb 布局 10）。
 * 遥控结果读 scada 写给人机的结论（实时库结果队列的只读游标 readControlResultSince，rtdb 布局 11）：
 * 选择的结论 0 表示可以执行；执行的那一条就是这次遥控的结局；scada 拒绝的（含五防不通过）也立即有结论。
 * 每条命令写的时候取一个请求编号（rtdb 布局 12 的 requestId），scada 的结论带回它，按它对结论：
 * 同一遥控同时有别的请求（另一个客户端、调度）时也不会把别人的结论当成自己的。
 * 连着备机的实时库时，主备节点把主机的结论转回备机的结果队列，读法相同。没有实时库时没有结果来源：
 * 遥控对话框不等返校，操作票的遥控项不能执行。自检另有内存实现。
 */

/* 一个遥控阶段的结论（scada 写的）。 */
struct ControlOutcome {
    qint64 CTRLSIGNALID = 0;
    qint64 controlStep = 0;  // 阶段，取值同 scada 的 control_phase（1 选择、2 执行、3 撤销）
    qint64 resultCode = 0;  // 取值同 scada 的 control_result（0 成功、1 拒绝、2 超时、3 未选择）
    qint64 ticketId = 0;    // 票内遥控时带回的票号、项号；单项遥控为 0
    qint64 ticketItem = 0;
    qint64 requestId = 0;  // 这条结论所属命令的请求编号（写命令时取的）
    QString reason;  // 结论文字（即操作记录里的结果），可为空
};

/* 遥控阶段：选择、执行、撤销（scada 的 control_phase）。 */
qint64 controlStepSelect();
qint64 controlStepExecute();
qint64 controlStepCancel();
bool controlSucceeded(const ControlOutcome &outcome);
/* 给运行人员看的结果，如「选择成功」「执行失败：超时」。 */
QString controlOutcomeText(const ControlOutcome &outcome);

/* 写遥控命令。 */
class ControlCommandWriter {
public:
    ControlCommandWriter() = default;
    virtual ~ControlCommandWriter();
    ControlCommandWriter(const ControlCommandWriter &) = delete;
    ControlCommandWriter &operator=(const ControlCommandWriter &) = delete;

    /* 写一条遥控命令（选择、执行或撤销），带五防结果、人名和票号。requestId 带回这条命令的请求编号，
     * 读结论时按它对。写不进时返回假，error 是原因。 */
    virtual bool write(const wf::ControlOrder &order, qint64 controlStep, qint64 *requestId,
                       QString *error) = 0;
};

/* 经实时库命令队列下发。控制类型取 RTCONTROL.CONTROLTYPE（config 不归本类所有，可为空）。 */
class RtdbControlWriter : public ControlCommandWriter {
public:
    explicit RtdbControlWriter(const wf::WfConfig *config);
    bool write(const wf::ControlOrder &order, qint64 controlStep, qint64 *requestId,
               QString *error) override;

private:
    const wf::WfConfig *m_config;
};

/* 遥控结果的来源。 */
class ControlResultSource {
public:
    ControlResultSource() = default;
    virtual ~ControlResultSource();
    ControlResultSource(const ControlResultSource &) = delete;
    ControlResultSource &operator=(const ControlResultSource &) = delete;

    /* 现在的位置：之后到的结论才读得到。下发前取，每个读者各自保存，互不影响。 */
    virtual quint64 mark() const = 0;
    /* mark 之后到的结论，按到达顺序，mark 移到读过的地方。读得太慢、有结论被覆盖时 lost 为真
     * （等着的遥控按超时处理）。 */
    virtual QList<ControlOutcome> since(quint64 *mark, bool *lost) = 0;
};

/* 内存里的结论（自检、演示）：push 进来的结论按到达顺序留着。 */
class MemoryResultSource : public ControlResultSource {
public:
    void push(const ControlOutcome &outcome);
    quint64 mark() const override;
    QList<ControlOutcome> since(quint64 *mark, bool *lost) override;

private:
    QList<ControlOutcome> m_all;
};

/* 实时库的结论：结果队列的只读游标，只取 scada 写的（source 为 scada）。实时库要已附着。 */
class RtdbResultSource : public ControlResultSource {
public:
    quint64 mark() const override;
    QList<ControlOutcome> since(quint64 *mark, bool *lost) override;
};

/*
 * 操作票遥控项的出口（TicketRunner 的 ControlSink）：写选择 → 等选择成功 → 写执行 → 等执行结果 →
 * 交回 TicketRunner::controlFinished。等结果的总时限由 TicketRunner 管（它超时后本类的回执不再被理会）。
 * 没有结果来源时不能执行遥控项：sendControl 返回假，票在这一项停下。
 */
class TicketControlSink : public QObject, public wf::ControlSink {
    Q_OBJECT

public:
    explicit TicketControlSink(QObject *parent = nullptr);

    void setRunner(wf::TicketRunner *runner);
    void setWriter(ControlCommandWriter *writer);
    void setResults(ControlResultSource *results);
    void setPollMs(int ms);

    bool sendControl(const wf::ControlOrder &order, QString *error) override;
    void cancelControl() override;
    /* 有一个遥控项正在等结果。 */
    bool busy() const;

private:
    void poll();
    void sendBestEffortCancel();
    void finish(bool succeeded, const QString &message);
    bool matches(const ControlOutcome &outcome) const;

    wf::TicketRunner *m_runner;
    ControlCommandWriter *m_writer;
    ControlResultSource *m_results;
    wf::ControlOrder m_order;
    qint64 m_step;
    qint64 m_requestId;
    quint64 m_mark;
    bool m_waiting;
    QTimer m_poll;
};

}  // namespace client
}  // namespace arp

#endif
