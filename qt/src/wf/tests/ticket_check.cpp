/*
 * arp_wf_ticket_check：操作票自检（ctest wf_ticket）。
 *
 * 用法：arp_wf_ticket_check <arp_db_sqlite 驱动> <01_schema.sql> <wf_fixture.sql>
 *       arp_wf_ticket_check --help | --version
 *
 * 在临时目录建 SQLite 库，装合成五防配置（一体化，要求预演），实时断面用模拟断面代替，遥控出口是
 * 自检里的假出口（记下命令，按设定让遥控成功、失败、不回结果或下发失败）。核对：
 *  - 开票：术语（缺省、设备专用、没有术语时的写法）、链接定义的前后插入项、遥控项与人工项、截断；
 *    票的存取、从典型票复制、改票项后回到已开票；票号按编号参数递增；
 *  - 送电票：预演通过，连续执行，遥控项带五防结果与人员、票号、项号下发，人工项确认后记位置，
 *    检查项核对位置，完成并归档；
 *  - 预演失败（违反规则）的票不能执行，改过票项的票要重新预演；
 *  - 执行中失败即停下、后续项不下发、票中止并归档：遥控失败、执行时五防不通过、位置不到位、
 *    下发失败、等遥控结果超时、操作人中止；
 *  - 不要求预演时已开票的票可以执行；逐项方式等操作人发起每一项；
 *  - 执行中断（执行者退出）后接着执行，已执行的项不重发；
 *  - 五防闭锁退出时违反规则的票照样预演、执行，命令照实带不通过和规则号。
 * 返回 0 表示全部通过。
 */

#include "check_support.h"

#include "arp/wf/control_sink.h"
#include "arp/wf/gate.h"
#include "arp/wf/integrated_checker.h"
#include "arp/wf/rule_evaluator.h"
#include "arp/wf/state_view.h"
#include "arp/wf/ticket.h"
#include "arp/wf/ticket_builder.h"
#include "arp/wf/ticket_runner.h"
#include "arp/wf/ticket_store.h"
#include "arp/wf/wf_config.h"
#include "arp/wf/wf_convention.h"

#include "arp/db/database.h"

#include <QCoreApplication>
#include <QList>
#include <QPair>
#include <QSet>
#include <QStringList>
#include <QTemporaryDir>
#include <QTimer>

#include <cstdio>

namespace arp {
namespace wf {
namespace {

const char kProgram[] = "arp_wf_ticket_check";
const char kSummary[] =
    "在临时目录建 SQLite 库，核对操作票的开票、编号、预演、执行、失败停下与归档。";

const int kWaitMs = 10000;

typedef QPair<qint64, qint64> Operation;  // EQUIPID、OPERTYPE

// 自检的遥控出口：记下命令，下一轮事件循环交回结果。
// 成功时把实时断面上该设备的状态遥信改到目标位置。
class FakeSink : public ControlSink {
public:
    FakeSink(const WfConfig *config, SimulatedStateView *live)
        : runner(nullptr), cancelCalls(0), m_config(config), m_live(live) {}

    void cancelControl() override { ++cancelCalls; }

    bool sendControl(const ControlOrder &order, QString *error) override {
        orders.append(order);
        if (refused.contains(order.CTRLSIGNALID)) {
            *error = QStringLiteral("命令队列已满");
            return false;
        }
        if (silent.contains(order.CTRLSIGNALID)) {
            return true;
        }
        const bool ok = !failing.contains(order.CTRLSIGNALID);
        const bool move = ok && !stuck.contains(order.CTRLSIGNALID);
        TicketRunner *target = runner;
        const WfConfig *config = m_config;
        SimulatedStateView *live = m_live;
        QTimer::singleShot(0, target, [target, config, live, order, ok, move]() {
            double position = 0.0;
            const arp::RTCONTROL *control = config->findControl(order.CTRLSIGNALID);
            const arp::CFGEQUIP *equip =
                control == nullptr ? nullptr : config->findEquip(control->EQUIPID);
            if (move && equip != nullptr && targetPositionOf(order.OPERTYPE, &position)) {
                live->setDigital(equip->STATEYXID, position);
            }
            target->controlFinished(order.ticketId, order.ticketItem, ok,
                                    ok ? QString() : QStringLiteral("装置拒绝"));
        });
        return true;
    }

    TicketRunner *runner;
    int cancelCalls;
    QList<ControlOrder> orders;
    QSet<qint64> failing;  // 遥控结果为失败
    QSet<qint64> stuck;    // 遥控成功但位置不变
    QSet<qint64> refused;  // 下发失败
    QSet<qint64> silent;   // 不回结果

private:
    const WfConfig *m_config;
    SimulatedStateView *m_live;
};

// 执行器发出的信号。
struct Events {
    bool autoConfirm = true;
    bool autoProceed = true;
    bool rehearsalDone = false;
    bool rehearsalPassed = false;
    qint64 failedItem = 0;
    QString rehearsalMessage;
    int rehearsalChecks = 0;
    bool executionDone = false;
    bool completed = false;
    qint64 stoppedItem = 0;
    QString executionMessage;
    QList<qint64> awaiting;
    QList<qint64> ready;
    QList<qint64> succeeded;
    QList<qint64> failed;

    void clear() {
        const bool confirm = autoConfirm;
        const bool proceed = autoProceed;
        *this = Events();
        autoConfirm = confirm;
        autoProceed = proceed;
    }
};

void wire(TicketRunner *runner, Events *events) {
    QObject::connect(runner, &TicketRunner::rehearsalItemChecked, runner,
                     [events](qint64, qint64, const CheckResult &) { ++events->rehearsalChecks; });
    QObject::connect(runner, &TicketRunner::rehearsalFinished, runner,
                     [events](qint64, bool passed, qint64 failedItem, const QString &message) {
                         events->rehearsalDone = true;
                         events->rehearsalPassed = passed;
                         events->failedItem = failedItem;
                         events->rehearsalMessage = message;
                     });
    QObject::connect(runner, &TicketRunner::itemAwaitingConfirmation, runner,
                     [runner, events](qint64, qint64 item) {
                         events->awaiting.append(item);
                         if (events->autoConfirm) {
                             QTimer::singleShot(0, runner, [runner]() { runner->confirmItem(); });
                         }
                     });
    QObject::connect(runner, &TicketRunner::itemReady, runner,
                     [runner, events](qint64, qint64 item) {
                         events->ready.append(item);
                         if (events->autoProceed) {
                             QTimer::singleShot(0, runner, [runner]() { runner->proceed(); });
                         }
                     });
    QObject::connect(runner, &TicketRunner::itemFinished, runner,
                     [events](qint64, qint64 item, bool ok, const QString &) {
                         (ok ? events->succeeded : events->failed).append(item);
                     });
    QObject::connect(runner, &TicketRunner::executionFinished, runner,
                     [events](qint64, bool completed, qint64 stopped, const QString &message) {
                         events->executionDone = true;
                         events->completed = completed;
                         events->stoppedItem = stopped;
                         events->executionMessage = message;
                     });
}

arp::WFEXECUTETICKET who(qint64 mode) {
    arp::WFEXECUTETICKET row;
    row.OPERATOR = QStringLiteral("测试操作人");
    row.SUPERVISOR = QStringLiteral("测试监护人");
    row.WATCH = QStringLiteral("测试值班长");
    row.EXECUTEMODE = mode;
    row.CREATETICKETMODE = kCreateModeDiagram;
    row.SITEID = 1;
    row.BAYID = 1;
    return row;
}

// 送电前的实时断面：断路器、隔离刀闸在分位，接地刀闸在合位；手动刀闸没有位置上送。
void setMaintenanceState(SimulatedStateView *live) {
    live->clear();
    live->setDigital(1001, 0);
    live->setDigital(1002, 0);
    live->setDigital(1003, 0);
    live->setDigital(1004, 1);
    live->setDigital(1005, 0);
}

// 大家都在分位，接地刀闸也在分位。
void setOpenState(SimulatedStateView *live) {
    setMaintenanceState(live);
    live->setDigital(1004, 0);
}

// 测试台：配置、库、校验器、执行器、假出口、实时断面。
class Bench {
public:
    Bench(const WfTables &tables, db::Database *db)
        : config(tables),
          checker(&config, &evaluator),
          gate(&config, &checker),
          store(db),
          builder(&config),
          sink(&config, &live),
          runner(&config, &store, &gate) {
        sink.runner = &runner;
        runner.setLiveView(&live);
        runner.setControlSink(&sink);
        runner.setPositionPollMs(20);
        wire(&runner, &events);
    }

    // 按操作开一张票。
    qint64 open(const QString &name, const QList<Operation> &operations, test::Checks *checks) {
        Ticket ticket;
        ticket.head.TICKETTYPE = kTicketTypeOperation;
        ticket.head.NAME = name;
        QString error;
        for (const Operation &op : operations) {
            if (!builder.appendOperation(op.first, op.second, &ticket.items, &error)) {
                checks->fail(QStringLiteral("开票 %1：%2").arg(name, error));
                return 0;
            }
        }
        if (!store.create(&ticket, &error)) {
            checks->fail(QStringLiteral("存票 %1：%2").arg(name, error));
            return 0;
        }
        return ticket.head.ID;
    }

    qint64 save(Ticket *ticket, test::Checks *checks) {
        QString error;
        if (!store.create(ticket, &error)) {
            checks->fail(QStringLiteral("存票：%1").arg(error));
            return 0;
        }
        return ticket->head.ID;
    }

    bool rehearse(qint64 ticketId, test::Checks *checks) {
        events.clear();
        QString error;
        if (!runner.rehearse(ticketId, &error)) {
            checks->fail(QStringLiteral("开始预演：%1").arg(error));
            return false;
        }
        if (!test::waitUntil([this]() { return events.rehearsalDone; }, kWaitMs)) {
            checks->fail(QStringLiteral("预演没有结束"));
            return false;
        }
        return events.rehearsalPassed;
    }

    // 开始执行并等结束。返回假表示没能开始，error 是原因。
    bool execute(qint64 ticketId, qint64 mode, QString *error) {
        events.clear();
        if (!runner.execute(ticketId, who(mode), error)) {
            return false;
        }
        if (!test::waitUntil([this]() { return events.executionDone; }, kWaitMs)) {
            *error = QStringLiteral("执行没有结束");
            return false;
        }
        return true;
    }

    Ticket load(qint64 ticketId) {
        Ticket ticket;
        QString error;
        store.load(ticketId, &ticket, &error);
        return ticket;
    }

    bool archived(qint64 ticketId, qint64 EXECUTERESULT, arp::WFHISTORYTICKET *history) {
        bool found = false;
        bool executing = true;
        QString error;
        arp::WFEXECUTETICKET execution;
        if (!store.loadHistory(ticketId, history, &found, &error) ||
            !store.loadExecution(ticketId, &execution, &executing, &error)) {
            return false;
        }
        return found && !executing && history->EXECUTERESULT == EXECUTERESULT;
    }

    WfConfig config;
    LuaRuleEvaluator evaluator;
    IntegratedChecker checker;
    Gate gate;
    TicketStore store;
    TicketBuilder builder;
    SimulatedStateView live;
    FakeSink sink;
    Events events;
    TicketRunner runner;
};

QList<qint64> itemResults(const Ticket &ticket) {
    QList<qint64> out;
    for (const arp::WFTICKETITEM &item : ticket.items) {
        out.append(item.OPERRESULT);
    }
    return out;
}

void checkBuild(test::Checks &checks, Bench &bench) {
    checks.section(QStringLiteral("开票：术语、链接、编号、存取"));
    QList<arp::WFTICKETITEM> items;
    QString error;
    checks.expect(bench.builder.appendOperation(101, kOperTypeClose, &items, &error),
                  QStringLiteral("合断路器开票"));
    if (checks.expectInt(items.size(), 4, QStringLiteral("合断路器展开成 4 项"))) {
        checks.expectText(items.at(0).OPERTERM, QStringLiteral("检查测试母线刀闸确在合位"),
                          QStringLiteral("前插第 1 项（全角分号分隔）"));
        checks.expectText(items.at(1).OPERTERM, QStringLiteral("检查测试线路刀闸确在合位"),
                          QStringLiteral("前插第 2 项"));
        checks.expect(items.at(0).EXECUTETYPE == kExecuteTypeManual && items.at(0).YXID == 0,
                      QStringLiteral("插入项是人工项"));
        checks.expectText(items.at(2).OPERTERM, QStringLiteral("合上测试断路器"),
                          QStringLiteral("缺省术语换上设备名"));
        checks.expect(items.at(2).EXECUTETYPE == kExecuteTypeControl && items.at(2).YXID == 1001 &&
                          items.at(2).OPERTYPE == kOperTypeClose,
                      QStringLiteral("有遥控的设备是遥控项，带状态遥信与操作"));
        checks.expectText(items.at(3).OPERTERM, QStringLiteral("检查测试断路器确在合位"),
                          QStringLiteral("后插项（去掉末尾分号）"));
        checks.expect(items.at(0).ITEMINDEX == 1 && items.at(3).ITEMINDEX == 4,
                      QStringLiteral("项号从 1 起"));
    }
    items.clear();
    bench.builder.appendOperation(103, kOperTypeClose, &items, &error);
    bench.builder.appendOperation(106, kOperTypeClose, &items, &error);
    if (checks.expectInt(items.size(), 2, QStringLiteral("线路刀闸、手动刀闸各一项"))) {
        checks.expectText(items.at(0).OPERTERM, QStringLiteral("合上测试线路刀闸（线路侧）"),
                          QStringLiteral("设备专用术语优先"));
        checks.expect(items.at(1).EXECUTETYPE == kExecuteTypeManual && items.at(1).YXID == 1006,
                      QStringLiteral("没有遥控的设备是人工项，仍带状态遥信"));
        checks.expectInt(items.at(1).ITEMINDEX, 2, QStringLiteral("项号接着编"));
    }
    checks.expect(!bench.builder.appendOperation(999, kOperTypeClose, &items, &error),
                  QStringLiteral("设备不存在时开票失败"));

    WfTables bare = bench.config.tables();
    bare.defaultTerms.clear();
    const WfConfig bareConfig(bare);
    const TicketBuilder bareBuilder(&bareConfig);
    checks.expectText(bareBuilder.termOf(102, kOperTypeOpen), QStringLiteral("拉开测试母线刀闸"),
                      QStringLiteral("没有术语时按操作写"));
    checks.expect(
        fitUtf8(QString(40, QChar(0x6D4B)), kOperTermBytes).toUtf8().size() <= kOperTermBytes,
        QStringLiteral("票项文字按列宽截断，不截断半个字"));

    Ticket typical;
    typical.head.TICKETTYPE = kTicketTypeTypical;
    typical.head.NAME = QStringLiteral("测试典型票");
    bench.builder.appendOperation(102, kOperTypeClose, &typical.items, &error);
    bench.builder.appendItem(kExecuteTypePrompt, QStringLiteral("通知测试调度"), 0, kOperTypeOpen,
                             &typical.items);
    const qint64 typicalId = bench.save(&typical, &checks);
    Ticket copy;
    checks.expect(bench.store.copyTicket(typicalId, kTicketTypeOperation,
                                         QStringLiteral("测试复制票"), &copy, &error),
                  QStringLiteral("从典型票复制：") + error);
    const Ticket loaded = bench.load(copy.head.ID);
    checks.expect(loaded.head.ID != typicalId && loaded.head.TICKETTYPE == kTicketTypeOperation &&
                      loaded.head.NODETYPE == kNodeTypeTicket &&
                      loaded.head.NAME == QStringLiteral("测试复制票") &&
                      loaded.state() == TicketState::Draft && loaded.head.CREATETIME.isValid(),
                  QStringLiteral("复制出的票头"));
    checks.expect(loaded.items.size() == 2 &&
                      loaded.items.at(0).OPERTERM == QStringLiteral("合上测试母线刀闸") &&
                      loaded.items.at(1).EXECUTETYPE == kExecuteTypePrompt &&
                      loaded.items.at(1).OPERTERM == QStringLiteral("通知测试调度"),
                  QStringLiteral("复制出的票项"));
    QList<arp::WFTICKET> typicals;
    checks.expect(bench.store.list(kTicketTypeTypical, &typicals, &error) && typicals.size() == 1,
                  QStringLiteral("典型票列表"));
    checks.expect(
        bench.store.remove(copy.head.ID, &error) && !bench.store.load(copy.head.ID, &copy, &error),
        QStringLiteral("删票"));

    qint64 number = 0;
    QString display;
    checks.expect(bench.store.nextTicketNo(&number, &display, &error) && number == 42 &&
                      display == QStringLiteral("CS-000042"),
                  QStringLiteral("票号接着编号参数加 1：") + display);
    checks.expect(bench.store.nextTicketNo(&number, &display, &error) && number == 43,
                  QStringLiteral("票号写回后再取加 1"));
}

void checkComplete(test::Checks &checks, Bench &bench) {
    checks.section(QStringLiteral("送电票：预演、执行、完成、归档"));
    setMaintenanceState(&bench.live);
    const qint64 id = bench.open(
        QStringLiteral("测试间隔送电"),
        QList<Operation>() << Operation(104, kOperTypeOpen) << Operation(102, kOperTypeClose)
                           << Operation(103, kOperTypeClose) << Operation(106, kOperTypeClose)
                           << Operation(101, kOperTypeClose),
        &checks);
    Ticket ticket = bench.load(id);
    bench.builder.appendItem(kExecuteTypeCheck, QStringLiteral("检查测试断路器确在合位"), 1001,
                             kOperTypeClose, &ticket.items);
    QString error;
    checks.expect(bench.store.replaceItems(id, ticket.items, &error),
                  QStringLiteral("追加检查项：") + error);
    checks.expectInt(bench.load(id).items.size(), 9, QStringLiteral("送电票 9 项"));

    checks.expect(bench.rehearse(id, &checks),
                  QStringLiteral("送电票预演通过：") + bench.events.rehearsalMessage);
    checks.expectInt(bench.events.rehearsalChecks, 9, QStringLiteral("预演逐项都有结果"));
    checks.expect(bench.load(id).state() == TicketState::Rehearsed,
                  QStringLiteral("预演通过后票的状态"));
    PointState earth;
    bench.live.readDigital(1004, &earth);
    checks.expect(earth.value == 1.0, QStringLiteral("预演不改实时断面"));

    const int before = bench.sink.orders.size();
    checks.expect(bench.execute(id, kExecuteModeContinuous, &error),
                  QStringLiteral("开始执行：") + error);
    checks.expect(bench.events.completed,
                  QStringLiteral("送电票执行完成：") + bench.events.executionMessage);
    const QList<ControlOrder> orders = bench.sink.orders.mid(before);
    if (checks.expectInt(orders.size(), 4, QStringLiteral("下发 4 个遥控"))) {
        checks.expect(orders.at(0).CTRLSIGNALID == 2004 && orders.at(0).OPERTYPE == kOperTypeOpen &&
                          orders.at(1).CTRLSIGNALID == 2002 && orders.at(2).CTRLSIGNALID == 2003 &&
                          orders.at(3).CTRLSIGNALID == 2001 &&
                          orders.at(3).OPERTYPE == kOperTypeClose,
                      QStringLiteral("遥控按票项顺序下发"));
        const ControlOrder &last = orders.at(3);
        checks.expect(last.wfResult == WfResultPassed && last.wfRuleId == 0 &&
                          last.operatorName == QStringLiteral("测试操作人") &&
                          last.supervisorName == QStringLiteral("测试监护人") &&
                          last.ticketId == id && last.ticketItem == 7,
                      QStringLiteral("命令带五防结果、人员、票号、项号"));
    }
    checks.expect(bench.events.awaiting == (QList<qint64>() << 4 << 5 << 6 << 8),
                  QStringLiteral("人工项等操作人确认"));
    const Ticket done = bench.load(id);
    checks.expect(done.state() == TicketState::Completed, QStringLiteral("票的状态为已完成"));
    bool allDone = true;
    for (const arp::WFTICKETITEM &item : done.items) {
        allDone = allDone && item.OPERRESULT == kItemResultDone && item.OPERTIME.isValid();
    }
    checks.expect(allDone, QStringLiteral("每项回填已执行与时间"));
    arp::WFHISTORYTICKET history;
    checks.expect(bench.archived(id, kExecuteResultCompleted, &history),
                  QStringLiteral("完成的票归档到历史票，执行票删掉"));
    checks.expect(history.OPERATOR == QStringLiteral("测试操作人") &&
                      history.SUPERVISOR == QStringLiteral("测试监护人") &&
                      history.WATCH == QStringLiteral("测试值班长") &&
                      history.WFHISTORYTICKETNAME == QStringLiteral("测试间隔送电") &&
                      history.TICKETNO == 44 && history.STARTTIME.isValid() &&
                      history.ENDTIME.isValid() && history.EXECUTEMODE == kExecuteModeContinuous,
                  QStringLiteral("历史票的人员、票名、票号、起止时间"));
    QString again;
    checks.expect(!bench.runner.execute(id, who(kExecuteModeContinuous), &again) &&
                      again == QStringLiteral("该票已经执行结束"),
                  QStringLiteral("已完成的票不能再执行"));
}

void checkRehearsalFailure(test::Checks &checks, Bench &bench) {
    checks.section(QStringLiteral("预演失败的票不能执行"));
    setMaintenanceState(&bench.live);
    const qint64 id = bench.open(QStringLiteral("测试带地刀合刀闸"),
                                 QList<Operation>() << Operation(102, kOperTypeClose), &checks);
    checks.expect(!bench.rehearse(id, &checks), QStringLiteral("接地刀闸合位时预演不通过"));
    checks.expectInt(bench.events.failedItem, 1, QStringLiteral("预演失败的项号"));
    checks.expect(
        bench.events.rehearsalMessage.contains(QStringLiteral("接地刀闸在合位，不能合隔离刀闸")),
        QStringLiteral("预演失败带违反的规则提示：") + bench.events.rehearsalMessage);
    checks.expect(bench.load(id).state() == TicketState::Draft,
                  QStringLiteral("预演失败后票仍是已开票"));
    const int before = bench.sink.orders.size();
    QString error;
    checks.expect(!bench.execute(id, kExecuteModeContinuous, &error) &&
                      error == QStringLiteral("该票未通过模拟预演，不能执行"),
                  QStringLiteral("预演失败的票不能执行：") + error);
    checks.expectInt(bench.sink.orders.size(), before, QStringLiteral("没有下发任何遥控"));
    bool executing = true;
    arp::WFEXECUTETICKET execution;
    bench.store.loadExecution(id, &execution, &executing, &error);
    checks.expect(!executing, QStringLiteral("没有写执行票"));

    setOpenState(&bench.live);
    checks.expect(bench.rehearse(id, &checks), QStringLiteral("接地刀闸拉开后预演通过"));
    Ticket ticket = bench.load(id);
    checks.expect(bench.store.replaceItems(id, ticket.items, &error) &&
                      bench.load(id).state() == TicketState::Draft,
                  QStringLiteral("改票项后回到已开票"));
    checks.expect(!bench.execute(id, kExecuteModeContinuous, &error),
                  QStringLiteral("改过票项要重新预演才能执行"));
}

// 开一张预演通过的票。
qint64 rehearsedTicket(Bench &bench, const QString &name, const QList<Operation> &operations,
                       test::Checks &checks) {
    const qint64 id = bench.open(name, operations, &checks);
    if (!bench.rehearse(id, &checks)) {
        checks.fail(QStringLiteral("%1 预演没通过：%2").arg(name, bench.events.rehearsalMessage));
    }
    return id;
}

void expectAborted(test::Checks &checks, Bench &bench, qint64 id, qint64 stoppedItem,
                   const QList<qint64> &results, const QString &reason, const QString &label) {
    checks.expect(bench.events.executionDone && !bench.events.completed,
                  label + QStringLiteral("：票中止"));
    checks.expectInt(bench.events.stoppedItem, stoppedItem, label + QStringLiteral("：停下的项"));
    checks.expect(bench.events.executionMessage.contains(reason),
                  label + QStringLiteral("：原因「") + bench.events.executionMessage +
                      QStringLiteral("」应含「") + reason + QStringLiteral("」"));
    const Ticket ticket = bench.load(id);
    checks.expect(ticket.state() == TicketState::Aborted, label + QStringLiteral("：票的状态"));
    checks.expect(itemResults(ticket) == results, label + QStringLiteral("：各项的执行结果"));
    arp::WFHISTORYTICKET history;
    checks.expect(bench.archived(id, kExecuteResultAborted, &history),
                  label + QStringLiteral("：中止的票归档到历史票"));
}

void checkFailures(test::Checks &checks, Bench &bench) {
    checks.section(QStringLiteral("执行中失败：停下、后续不下发、中止、归档"));
    QString error;
    const QList<qint64> doneFailedNone = QList<qint64>()
                                         << kItemResultDone << kItemResultFailed << kItemResultNone;

    setOpenState(&bench.live);
    qint64 id = rehearsedTicket(bench, QStringLiteral("测试遥控失败"),
                                QList<Operation>() << Operation(102, kOperTypeClose)
                                                   << Operation(103, kOperTypeClose)
                                                   << Operation(105, kOperTypeClose),
                                checks);
    bench.sink.failing.insert(2003);
    int before = bench.sink.orders.size();
    checks.expect(bench.execute(id, kExecuteModeContinuous, &error), error);
    bench.sink.failing.clear();
    const QList<ControlOrder> sent = bench.sink.orders.mid(before);
    checks.expect(
        sent.size() == 2 && sent.at(0).CTRLSIGNALID == 2002 && sent.at(1).CTRLSIGNALID == 2003,
        QStringLiteral("遥控失败：后续项不下发"));
    expectAborted(checks, bench, id, 2, doneFailedNone, QStringLiteral("遥控失败"),
                  QStringLiteral("遥控失败"));

    setOpenState(&bench.live);
    id = rehearsedTicket(bench, QStringLiteral("测试执行时五防不通过"),
                         QList<Operation>()
                             << Operation(102, kOperTypeClose) << Operation(103, kOperTypeClose),
                         checks);
    bench.live.setDigital(1004, 1);
    before = bench.sink.orders.size();
    checks.expect(bench.execute(id, kExecuteModeContinuous, &error), error);
    checks.expectInt(bench.sink.orders.size(), before, QStringLiteral("执行时五防不通过：不下发"));
    expectAborted(checks, bench, id, 1, QList<qint64>() << kItemResultFailed << kItemResultNone,
                  QStringLiteral("接地刀闸在合位，不能合隔离刀闸"),
                  QStringLiteral("执行时五防不通过"));

    setOpenState(&bench.live);
    id = rehearsedTicket(bench, QStringLiteral("测试位置不到位"),
                         QList<Operation>()
                             << Operation(102, kOperTypeClose) << Operation(103, kOperTypeClose),
                         checks);
    bench.sink.stuck.insert(2002);
    bench.runner.setPositionTimeoutMs(300);
    checks.expect(bench.execute(id, kExecuteModeContinuous, &error), error);
    bench.sink.stuck.clear();
    bench.runner.setPositionTimeoutMs(kPositionTimeoutMs);
    expectAborted(checks, bench, id, 1, QList<qint64>() << kItemResultFailed << kItemResultNone,
                  QStringLiteral("位置没有变到位"), QStringLiteral("遥控后位置不到位"));

    setOpenState(&bench.live);
    id = rehearsedTicket(bench, QStringLiteral("测试无遥信数据不能伪造到位"),
                         QList<Operation>()
                             << Operation(102, kOperTypeClose) << Operation(103, kOperTypeClose),
                         checks);
    bench.sink.stuck.insert(2002);
    bench.live.removeDigital(1002);
    bench.runner.setPositionTimeoutMs(300);
    checks.expect(bench.execute(id, kExecuteModeContinuous, &error), error);
    bench.sink.stuck.clear();
    bench.runner.setPositionTimeoutMs(kPositionTimeoutMs);
    expectAborted(checks, bench, id, 1, QList<qint64>() << kItemResultFailed << kItemResultNone,
                  QStringLiteral("无法核对设备位置"), QStringLiteral("遥控后实时库无遥信数据时安全中止"));

    setOpenState(&bench.live);
    id = rehearsedTicket(bench, QStringLiteral("测试下发失败"),
                         QList<Operation>()
                             << Operation(102, kOperTypeClose) << Operation(103, kOperTypeClose)
                             << Operation(105, kOperTypeClose),
                         checks);
    bench.sink.refused.insert(2003);
    checks.expect(bench.execute(id, kExecuteModeContinuous, &error), error);
    bench.sink.refused.clear();
    expectAborted(checks, bench, id, 2, doneFailedNone, QStringLiteral("命令队列已满"),
                  QStringLiteral("下发失败"));

    setOpenState(&bench.live);
    id = rehearsedTicket(bench, QStringLiteral("测试遥控无结果"),
                         QList<Operation>()
                             << Operation(102, kOperTypeClose) << Operation(103, kOperTypeClose),
                         checks);
    const int cancelsBeforeTimeout = bench.sink.cancelCalls;
    bench.sink.silent.insert(2002);
    bench.runner.setControlResultTimeoutMs(300);
    checks.expect(bench.execute(id, kExecuteModeContinuous, &error), error);
    bench.sink.silent.clear();
    bench.runner.setControlResultTimeoutMs(kControlResultTimeoutMs);
    expectAborted(checks, bench, id, 1, QList<qint64>() << kItemResultFailed << kItemResultNone,
                  QStringLiteral("等遥控结果超时"), QStringLiteral("等遥控结果超时"));
    checks.expect(bench.sink.cancelCalls > cancelsBeforeTimeout,
                  QStringLiteral("遥控超时中止时通知 ControlSink::cancelControl 撤销悬空选择"));

    setOpenState(&bench.live);
    Ticket prompt;
    prompt.head.TICKETTYPE = kTicketTypeOperation;
    prompt.head.NAME = QStringLiteral("测试操作人中止");
    bench.builder.appendItem(kExecuteTypePrompt, QStringLiteral("通知测试调度"), 0, kOperTypeOpen,
                             &prompt.items);
    bench.builder.appendOperation(102, kOperTypeClose, &prompt.items, &error);
    id = bench.save(&prompt, &checks);
    bench.rehearse(id, &checks);
    bench.events.autoConfirm = false;
    bench.events.clear();
    before = bench.sink.orders.size();
    checks.expect(bench.runner.execute(id, who(kExecuteModeContinuous), &error), error);
    checks.expect(test::waitUntil([&bench]() { return !bench.events.awaiting.isEmpty(); }, kWaitMs),
                  QStringLiteral("提示项等确认"));
    bench.runner.abort(QStringLiteral("调度要求暂停"));
    bench.events.autoConfirm = true;
    checks.expect(test::waitUntil([&bench]() { return bench.events.executionDone; }, kWaitMs),
                  QStringLiteral("中止后执行结束"));
    checks.expectInt(bench.sink.orders.size(), before, QStringLiteral("操作人中止：不下发"));
    expectAborted(checks, bench, id, 1, QList<qint64>() << kItemResultFailed << kItemResultNone,
                  QStringLiteral("调度要求暂停"), QStringLiteral("操作人中止"));
}

void checkModes(test::Checks &checks, const WfTables &tables, db::Database *db) {
    checks.section(QStringLiteral("不要求预演、逐项方式"));
    WfTables relaxed = tables;
    relaxed.sysParams[0].ISNEEDREHEARSEBEFOREEXE = 0;
    Bench bench(relaxed, db);
    setOpenState(&bench.live);
    const qint64 id = bench.open(
        QStringLiteral("测试逐项执行"),
        QList<Operation>() << Operation(105, kOperTypeClose) << Operation(102, kOperTypeClose),
        &checks);
    bench.events.autoProceed = false;
    bench.events.clear();
    QString error;
    checks.expect(bench.runner.execute(id, who(kExecuteModeStep), &error),
                  QStringLiteral("不要求预演时已开票的票可以执行：") + error);
    checks.expect(test::waitUntil([&bench]() { return !bench.events.ready.isEmpty(); }, kWaitMs) &&
                      bench.events.ready.first() == 1,
                  QStringLiteral("逐项方式：第 1 项等操作人发起"));
    test::waitUntil([]() { return false; }, 100);
    checks.expect(bench.sink.orders.isEmpty(), QStringLiteral("发起之前不下发"));
    bench.runner.proceed();
    checks.expect(test::waitUntil([&bench]() { return bench.events.ready.size() == 2; }, kWaitMs),
                  QStringLiteral("第 1 项完成后第 2 项等操作人发起"));
    checks.expect(
        bench.sink.orders.size() == 1 && bench.sink.orders.first().wfResult == WfResultNotChecked,
        QStringLiteral("不经五防的遥控带「未经五防」"));
    bench.runner.proceed();
    checks.expect(test::waitUntil([&bench]() { return bench.events.executionDone; }, kWaitMs) &&
                      bench.events.completed,
                  QStringLiteral("逐项执行完成：") + bench.events.executionMessage);
    checks.expect(
        bench.sink.orders.size() == 2 && bench.sink.orders.at(1).wfResult == WfResultPassed,
        QStringLiteral("第 2 项五防通过后下发"));
}

// 五防闭锁退出：违反规则的票项照样预演通过、下发，命令照实带不通过和规则号。
void checkLockReleased(test::Checks &checks, const WfTables &tables, db::Database *db) {
    checks.section(QStringLiteral("五防闭锁退出"));
    WfTables released = tables;
    released.sysInfo[0].WFLOCK = 0;
    Bench bench(released, db);
    setMaintenanceState(&bench.live);
    const qint64 id = bench.open(QStringLiteral("测试闭锁退出"),
                                 QList<Operation>() << Operation(102, kOperTypeClose), &checks);
    checks.expect(
        bench.rehearse(id, &checks),
        QStringLiteral("闭锁退出：违反规则的票项预演照样通过：") + bench.events.rehearsalMessage);
    QString error;
    checks.expect(
        bench.execute(id, kExecuteModeContinuous, &error) && bench.events.completed,
        QStringLiteral("闭锁退出：照样执行完成：") + error + bench.events.executionMessage);
    checks.expect(bench.sink.orders.size() == 1 &&
                      bench.sink.orders.first().wfResult == WfResultRejected &&
                      bench.sink.orders.first().wfRuleId == 1,
                  QStringLiteral("闭锁退出：命令照实带五防不通过和违反的规则"));
}

void checkResume(test::Checks &checks, const WfTables &tables, db::Database *db) {
    checks.section(QStringLiteral("执行中断后接着执行"));
    qint64 id = 0;
    QString error;
    {
        Bench first(tables, db);
        setOpenState(&first.live);
        Ticket ticket;
        ticket.head.TICKETTYPE = kTicketTypeOperation;
        ticket.head.NAME = QStringLiteral("测试中断续执行");
        first.builder.appendOperation(102, kOperTypeClose, &ticket.items, &error);
        first.builder.appendItem(kExecuteTypePrompt, QStringLiteral("通知测试现场"), 0,
                                 kOperTypeOpen, &ticket.items);
        first.builder.appendOperation(103, kOperTypeClose, &ticket.items, &error);
        id = first.save(&ticket, &checks);
        first.rehearse(id, &checks);
        first.events.autoConfirm = false;
        first.events.clear();
        checks.expect(first.runner.execute(id, who(kExecuteModeContinuous), &error), error);
        checks.expect(
            test::waitUntil([&first]() { return !first.events.awaiting.isEmpty(); }, kWaitMs) &&
                first.sink.orders.size() == 1,
            QStringLiteral("第 1 项遥控完成，停在第 2 项等确认"));
        // 执行者在这里退出（first 析构），票留在执行中。
    }
    Bench second(tables, db);
    setOpenState(&second.live);
    second.live.setDigital(1002, 1);
    arp::WFEXECUTETICKET execution;
    bool found = false;
    second.store.loadExecution(id, &execution, &found, &error);
    checks.expect(found && execution.CURRENTEXEITEMNO == 2 &&
                      second.load(id).state() == TicketState::Executing,
                  QStringLiteral("中断后执行票还在，进度停在第 2 项"));
    checks.expect(second.execute(id, kExecuteModeContinuous, &error) && second.events.completed,
                  QStringLiteral("接着执行完成：") + error + second.events.executionMessage);
    checks.expect(second.sink.orders.size() == 1 && second.sink.orders.first().CTRLSIGNALID == 2003,
                  QStringLiteral("已执行的项不重发，只下发第 3 项"));
    arp::WFHISTORYTICKET history;
    checks.expect(second.archived(id, kExecuteResultCompleted, &history) &&
                      history.OPERATOR == QStringLiteral("测试操作人"),
                  QStringLiteral("接着执行完成后归档，人员沿用开始执行时的"));
}

void checkAuditRegressions(test::Checks &checks, const WfTables &baseTables, db::Database *db) {
    checks.section(QStringLiteral("审计回归：NS3000公式/缺测防误、无遥信手工设备五防、Approved预演保留、超长挂牌术语与交接班续执"));
    QString error;

    // 1. P0-4：缺省 LuaRuleEvaluator 直接支持 NS3000 原生表达式，且缺测点遇到 != 1 绝不误判通过
    {
        LuaRuleEvaluator evaluator;
        arp::CFGWFRULE nsRule;
        nsRule.RULEID = 901;
        nsRule.WFEXP = QStringLiteral("YX[1004] == 0 && YX[1001] != 1");
        SimulatedStateView view;
        view.setDigital(1004, 0.0);
        view.setDigital(1001, 0.0);
        RuleOutcome okOut = evaluator.evaluate(nsRule.WFEXP, view);
        checks.expect(okOut.verdict == RuleOutcome::Verdict::Satisfied,
                      QStringLiteral("缺省求值器透明翻译并执行 NS3000 原生公式"));

        // 移除 1001 模拟缺测/通信中断：Lua 中 MISSING ~= 1 原本为真，防误保护必须判 StateUnknown！
        view.removeDigital(1001);
        RuleOutcome missingOut = evaluator.evaluate(nsRule.WFEXP, view);
        checks.expect(missingOut.verdict == RuleOutcome::Verdict::StateUnknown,
                      QStringLiteral("NS3000 公式含 != 1 且测点缺测时防误判为 StateUnknown"));
    }

    // 2. P0-3：已审核（Approved）操作票预演失败后保留 Approved 状态，不退回 Draft 丢失审核结果
    {
        WfTables revTables = baseTables;
        revTables.sysParams[0].ISNEEDCHECKAFTERTICKET = 1;
        revTables.sysParams[0].ISNEEDREHEARSEBEFOREEXE = 1;
        Bench bench(revTables, db);
        setMaintenanceState(&bench.live);  // 1004 接地合着，合 102 刀闸会违反五防规则 1
        const qint64 id = bench.open(QStringLiteral("已审核预演失败保留审核态"),
                                     QList<Operation>() << Operation(102, kOperTypeClose), &checks);
        checks.expect(bench.store.submitForReview(id, &error) && bench.store.approve(id, &error),
                      QStringLiteral("提交并批准操作票：") + error);
        checks.expect(!bench.rehearse(id, &checks),
                      QStringLiteral("接地刀闸合位时预演合母线刀闸被拦截"));
        checks.expect(bench.load(id).state() == TicketState::Approved,
                      QStringLiteral("已批准操作票预演不通过时保留 Approved，不打回未审核"));
    }

    // 3. P1-2 & P1-5：无 STATEYXID 手工设备（如临时接地线/机械锁）受挂牌硬闭锁与 WFEQUIPSN 规则保护，
    //    且超长设备名挂摘牌术语保留完整禁令后缀与闭合引号（<= 50 UTF-8 字节）
    {
        WfTables manualTables = baseTables;
        arp::CFGEQUIP noYxEquip;
        noYxEquip.EQUIPID = 199;
        noYxEquip.BAYID = 1;
        noYxEquip.EQUIPTYPE = 3;
        noYxEquip.STATEYXID = 0;  // 无位置遥信的手工设备
        noYxEquip.EQUIPNAME =
            QStringLiteral("220kV超长名称测试变电站甲乙丙丁间隔1号主变中性点临时接地刀闸");
        manualTables.equips.append(noYxEquip);

        arp::CFGSIGNMODEL signModel;
        signModel.SIGNID = 81;
        signModel.SIGNNAME = QStringLiteral("禁止合闸，有人工作！");
        signModel.BANTYPE = kSignBanClose;
        signModel.BANOBJECT = kSignBanObjectEquip;
        manualTables.signModels.append(signModel);

        arp::HISSIGNDATA activeSign;
        activeSign.ID = 801;
        activeSign.MODELID = 81;
        activeSign.EQUIPID = 199;
        activeSign.SIGNONLINE = 1;
        manualTables.activeSigns.append(activeSign);

        Bench bench(manualTables, db);
        setOpenState(&bench.live);

        QList<arp::WFTICKETITEM> signItems;
        checks.expect(bench.builder.appendPlaceSign(199, 81, &signItems, &error) &&
                          bench.builder.appendRemoveSign(199, 81, &signItems, &error) &&
                          signItems.size() == 2,
                      QStringLiteral("超长设备名生成挂摘牌项：") + error);
        for (int i = 0; i < signItems.size(); ++i) {
            const QString &term = signItems.at(i).OPERTERM;
            checks.expect(term.toUtf8().size() <= kOperTermBytes &&
                              term.contains(QStringLiteral("禁止合闸")) &&
                              term.endsWith(QStringLiteral("」")),
                          QStringLiteral("超长设备名挂摘牌项在 50 字节内完整保留禁令与闭合引号：") +
                              term);
        }

        const qint64 id =
            bench.open(QStringLiteral("无遥信手工设备挂牌拦截"),
                       QList<Operation>() << Operation(199, kOperTypeClose), &checks);
        const Ticket saved = bench.load(id);
        checks.expect(saved.items.size() == 1 && saved.items.first().YXID == -199 &&
                          bench.config.equipOfDigital(saved.items.first().YXID) == 199,
                      QStringLiteral("无遥信手工设备票项编码负设备号并可反查 EQUIPID=199"));
        checks.expect(!bench.rehearse(id, &checks) &&
                          bench.events.rehearsalMessage.contains(QStringLiteral("挂牌硬闭锁")),
                      QStringLiteral("无遥信手工设备预演同样经 Gate 挂牌硬闭锁拦截：") +
                          bench.events.rehearsalMessage);
    }

    // 4. P1-1：交接班续执时更新接班操作人/监护人到 WFEXECUTETICKET 并写入归档历史票
    {
        qint64 handoverId = 0;
        {
            Bench shiftA(baseTables, db);
            setOpenState(&shiftA.live);
            Ticket t;
            t.head.TICKETTYPE = kTicketTypeOperation;
            t.head.NAME = QStringLiteral("跨班次续执交接核对");
            shiftA.builder.appendItem(kExecuteTypePrompt, QStringLiteral("交接前步骤"), 0, 0,
                                      &t.items);
            shiftA.builder.appendOperation(102, kOperTypeClose, &t.items, &error);
            handoverId = shiftA.save(&t, &checks);
            shiftA.rehearse(handoverId, &checks);
            shiftA.events.autoConfirm = false;
            shiftA.events.clear();
            checks.expect(shiftA.runner.execute(handoverId, who(kExecuteModeContinuous), &error),
                          error);
            checks.expect(
                test::waitUntil([&shiftA]() { return !shiftA.events.awaiting.isEmpty(); }, kWaitMs),
                QStringLiteral("甲班停在第 1 项待确认"));
        }
        Bench shiftB(baseTables, db);
        setOpenState(&shiftB.live);
        arp::WFEXECUTETICKET shiftBWho = who(kExecuteModeContinuous);
        shiftBWho.OPERATOR = QStringLiteral("接班操作人戊");
        shiftBWho.SUPERVISOR = QStringLiteral("接班监护人己");
        shiftBWho.WATCH = QStringLiteral("接班值长庚");
        shiftB.events.clear();
        checks.expect(shiftB.runner.execute(handoverId, shiftBWho, &error) &&
                          test::waitUntil([&shiftB]() { return shiftB.events.executionDone; },
                                          kWaitMs) &&
                          shiftB.events.completed,
                      QStringLiteral("乙班接班续执完成：") + error);
        arp::WFHISTORYTICKET history;
        checks.expect(shiftB.archived(handoverId, kExecuteResultCompleted, &history) &&
                          history.OPERATOR == QStringLiteral("接班操作人戊") &&
                          history.SUPERVISOR == QStringLiteral("接班监护人己") &&
                          history.WATCH == QStringLiteral("接班值长庚"),
                      QStringLiteral("跨班次续执归档记录最新接班人员"));
    }

    // 5. WF-08：预演期间并发修改草稿不被 finishRehearsal 覆写、execute 拦截非操作票与钥匙模式、
    //    票号跨期连续取号不重复清零/防时钟回拨重号/超长位数钳位
    {
        Bench bench(baseTables, db);
        setOpenState(&bench.live);

        // (a) 异步预演进行中调用 replaceItems 修改草稿 -> 预演收尾 CAS 拒绝覆写回 Rehearsed！
        const qint64 raceId = bench.open(
            QStringLiteral("WF08异步预演并发改票防覆写"),
            QList<Operation>() << Operation(102, kOperTypeClose), &checks);
        bench.events.clear();
        checks.expect(bench.runner.rehearse(raceId, &error),
                      QStringLiteral("WF-08: 启动异步预演：") + error);
        // 在事件循环跑完预演前立刻替换票项（加入带地刀违规项或新步骤）
        QList<arp::WFTICKETITEM> editedItems;
        checks.expect(bench.builder.appendOperation(102, kOperTypeClose, &editedItems, &error) &&
                          bench.builder.appendOperation(103, kOperTypeClose, &editedItems, &error) &&
                          bench.store.replaceItems(raceId, editedItems, &error),
                      QStringLiteral("WF-08: 预演途中并发修改票项回到 Draft：") + error);
        checks.expect(test::waitUntil([&bench]() { return bench.events.rehearsalDone; }, kWaitMs) &&
                          !bench.events.rehearsalPassed &&
                          bench.load(raceId).state() == TicketState::Draft,
                      QStringLiteral("WF-08: 预演收尾 CAS 识别票项已改，拒绝将新草稿误标为预演通过"));

        // (b) execute 严禁执行典型票/预存票，且严禁 kExecuteModeKey 钥匙模式走软遥控！
        Ticket typicalExec;
        typicalExec.head.TICKETTYPE = kTicketTypeTypical;
        typicalExec.head.NAME = QStringLiteral("WF08禁止直接执行典型票");
        typicalExec.head.OPERRESULT = kTicketResultRehearsed;
        bench.builder.appendOperation(105, kOperTypeClose, &typicalExec.items, &error);
        const qint64 typId = bench.save(&typicalExec, &checks);
        checks.expect(!bench.runner.execute(typId, who(kExecuteModeContinuous), &error) &&
                          error.contains(QStringLiteral("正式操作票")),
                      QStringLiteral("WF-08: TicketRunner::execute 拒绝直接执行典型票：") + error);

        const qint64 keyModeId = rehearsedTicket(
            bench, QStringLiteral("WF08禁止钥匙模式走软遥控"),
            QList<Operation>() << Operation(102, kOperTypeClose), checks);
        const int ordersBeforeKey = bench.sink.orders.size();
        checks.expect(!bench.runner.execute(keyModeId, who(kExecuteModeKey), &error) &&
                          error.contains(QStringLiteral("电脑钥匙")) &&
                          bench.sink.orders.size() == ordersBeforeKey,
                      QStringLiteral("WF-08: TicketRunner::execute 拒绝 kExecuteModeKey 走软遥控：") +
                          error);

        // (c) 票号按月滚动：跨月连续两次 nextTicketNoAt 不重复出 1，时钟回拨不重置为 1，超大 TICKETNOLENGTH 安全钳位
        checks.expect(
            db->exec(QStringLiteral("DELETE FROM WFHISTORYTICKET"), &error) &&
                db->exec(QStringLiteral("DELETE FROM WFEXECUTETICKET"), &error) &&
                db->exec(QStringLiteral(
                             "INSERT INTO WFHISTORYTICKET (ID, WFHISTORYTICKETNAME, STARTTIME, "
                             "TICKETNO, EXECUTERESULT) "
                             "VALUES (9951, '十月锚点票', '2026-10-20 10:00:00', 9, 1)"),
                         &error) &&
                db->exec(QStringLiteral(
                             "UPDATE CFGWFTICKETTEMPLATEPARA SET TICKETNO = 9, "
                             "TICKETNOLENGTH = 999999999, PREFIXOFTICKETNO = 'M-', "
                             "TICKETNOGROWMODE = 1"),
                         &error),
            QStringLiteral("WF-08: 准备跨月滚动与超大位数测试参数"));
        qint64 n1 = 0;
        qint64 n2 = 0;
        qint64 nBackSep = 0;
        qint64 nBackOct = 0;
        qint64 nRecoverNov = 0;
        QString d1;
        QString d2;
        QString dBackSep;
        QString dBackOct;
        QString dRecoverNov;
        const QDateTime nov1 = QDateTime::fromString(QStringLiteral("2026-11-01 08:00:00"),
                                                     QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        const QDateTime nov2 = QDateTime::fromString(QStringLiteral("2026-11-01 08:05:00"),
                                                     QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        const QDateTime rollbackSep = QDateTime::fromString(QStringLiteral("2026-09-30 23:55:00"),
                                                            QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        const QDateTime rollbackOct = QDateTime::fromString(QStringLiteral("2026-10-31 23:55:00"),
                                                            QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        const QDateTime recoverNov = QDateTime::fromString(QStringLiteral("2026-11-01 08:10:00"),
                                                           QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        checks.expect(bench.store.nextTicketNoAt(nov1, &n1, &d1, &error) && n1 == 1 &&
                          d1.size() == 2 + 18,
                      QStringLiteral("WF-08: 跨月首次取号重置为 1 且超大补零长度安全钳位至 18 位：") +
                          d1);
        checks.expect(bench.store.nextTicketNoAt(nov2, &n2, &d2, &error) && n2 == 2,
                      QStringLiteral("WF-08: 同月连续取号单调递增为 2（不因未归档重复重置为 1）"));
        checks.expect(
            bench.store.nextTicketNoAt(rollbackSep, &nBackSep, &dBackSep, &error) && nBackSep == 3,
            QStringLiteral("WF-08: 时钟回拨至无历史票旧月时不重置为 1，继续单调递增为 3"));
        checks.expect(
            bench.store.nextTicketNoAt(rollbackOct, &nBackOct, &dBackOct, &error) &&
                nBackOct == 10,
            QStringLiteral("WF-08: 时钟回拨至已有历史票 9 的十月时跳至 10 防与该月旧票撞号"));
        checks.expect(
            bench.store.nextTicketNoAt(recoverNov, &nRecoverNov, &dRecoverNov, &error) &&
                nRecoverNov == 11,
            QStringLiteral("WF-08: 时钟回拨再恢复至十一月时保持高水位期次锚点，不误清零重置为 1"));
    }
}

int run(const QStringList &args) {
    test::Checks checks(kProgram);
    QTemporaryDir dir;
    db::Database db;
    QString error;
    WfTables tables;
    if (!test::openFixture(args, dir, &db, &error) || !test::loadTables(&db, &tables, &error)) {
        std::fprintf(stderr, "%s: %s\n", kProgram, error.toUtf8().constData());
        return 1;
    }
    {
        Bench bench(tables, &db);
        checkBuild(checks, bench);
        checkComplete(checks, bench);
        checkRehearsalFailure(checks, bench);
        checkFailures(checks, bench);
    }
    checkModes(checks, tables, &db);
    checkLockReleased(checks, tables, &db);
    checkResume(checks, tables, &db);
    checkAuditRegressions(checks, tables, &db);
    return checks.finish();
}

}  // namespace
}  // namespace wf
}  // namespace arp

int main(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    const int early = arp::wf::test::standardOptions(args, arp::wf::kProgram, arp::wf::kSummary);
    if (early >= 0) {
        return early;
    }
    return arp::wf::run(args);
}
