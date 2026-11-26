/*
 * arp_client_wf_check：五防的客户端一侧（ctest client_wf，docs/ui/wf-client.md）。
 *
 * 用法：arp_client_wf_check <arp_db_sqlite 驱动> <01_schema.sql> <wf_fixture.sql> <arp_rtdbmng>
 *       [--snap <目录>]
 *       arp_client_wf_check --help | --version
 *
 * 在临时目录建 SQLite 库，装合成五防配置（tests/wf_fixture.sql）。实时断面用模拟断面，遥控通道是
 * 记录命令的内存出口，遥控结果来自内存结果源（实时库的只读游标到位前的适配层）。核对：
 *  - 五防闭锁投入（夹具 WFLOCK 1）与退出（违反规则照样下发，命令带不通过与规则号，提示照实、提醒色，
 *    票项预演照样通过）；五防不可用而 WFINVALIDYK 为 1 时按设置允许；
 *  - 遥控确认对话框：一体化允许（选择、返校、执行，命令里的五防结果与人名）、一体化禁止（规则提示、
 *    不让选择、不下发）、人员核对（口令不对、监护人是本人）、没有五防（照旧下发，五防结果为未经五防）、
 *    独立装置方式下模拟五防机不应答（超时按不通过）、没有装置校验器（不可用）、读不回结果时不能遥控；
 *  - 结论经真实实时库回来（起 arp_rtdbmng，自检代替 scada 取命令、写结论）：遥控对话框的返校与执行，
 *    操作票的遥控项被拒（票中止、写出原因）与成功（票完成），前置的回执不理会；
 *  - 操作票：开票 → 预演不通过（标出项与规则）不能执行 → 改票后预演通过 → 连续执行（遥控项选择、执行
 *    都带票号项号，内存结果源回结果并让位置到位；提示项确认）→ 完成并归档到历史票；从典型票复制；删票。
 * 用户口令每次运行随机生成，不写在代码里。返回 0 表示全部通过。
 */
#include "control_channel.h"
#include "control_dialog.h"
#include "duty_people.h"
#include "ticket_window.h"
#include "wf_service.h"

#include "arp/core/service_launch.h"
#include "arp/core/version.h"
#include "arp/db/database.h"
#include "arp/front/memory_byte_transport.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/ui/palette.h"
#include "arp/ui/session.h"
#include "arp/ui/user_directory.h"
#include "arp/ui/widgets.h"
#include "arp/wf/device_checker.h"
#include "arp/wf/simulated_device_driver.h"
#include "arp/wf/simulated_host.h"
#include "arp/wf/state_view.h"
#include "arp/wf/ticket_runner.h"
#include "arp/wf/ticket_store.h"
#include "arp/wf/wf_config.h"
#include "arp/wf/wf_config_loader.h"
#include "arp/wf/wf_convention.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QPair>
#include <QProcess>
#include <QRandomGenerator>
#include <QSet>
#include <QTemporaryDir>
#include <QTextStream>
#include <QThread>
#include <QTimer>
#include <QUuid>

#include <functional>
#include <memory>
#include <string>

namespace {

using namespace arp::client;
namespace wf = arp::wf;

const char kProgram[] = "arp_client_wf_check";

int g_failures = 0;
int g_passes = 0;

QTextStream &out() {
    static QTextStream stream(stdout);
    stream.setCodec("UTF-8");
    return stream;
}

QTextStream &err() {
    static QTextStream stream(stderr);
    stream.setCodec("UTF-8");
    return stream;
}

void expect(bool condition, const QString &what) {
    if (condition) {
        ++g_passes;
        return;
    }
    ++g_failures;
    err() << kProgram << QStringLiteral(": 失败：") << what << QStringLiteral("\n");
    err().flush();
}

bool waitUntil(const std::function<bool()> &done, int ms = 5000) {
    QElapsedTimer timer;
    timer.start();
    while (!done()) {
        if (timer.elapsed() > ms) {
            return false;
        }
        QApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(5);
    }
    return true;
}

/* 测试用的用户：口令每次运行随机生成。 */
class TestDirectory : public arp::ui::UserDirectory {
public:
    void add(const QString &name, arp::ui::Role role) {
        m_users.insert(name, qMakePair(QUuid::createUuid().toString(), role));
    }
    QString password(const QString &name) const { return m_users.value(name).first; }

    QList<arp::ui::UserRecord> users() const override {
        QList<arp::ui::UserRecord> list;
        for (QHash<QString, QPair<QString, arp::ui::Role> >::const_iterator it = m_users.begin();
             it != m_users.end(); ++it) {
            arp::ui::UserRecord record;
            record.name = it.key();
            record.role = it.value().second;
            record.passwordRequired = true;
            list.append(record);
        }
        return list;
    }

    bool authenticate(const QString &name, const QString &password, arp::ui::Role *role,
                      QString *error) const override {
        if (!m_users.contains(name) || m_users.value(name).first != password) {
            *error = QStringLiteral("用户名或口令不对");
            return false;
        }
        *role = m_users.value(name).second;
        return true;
    }

private:
    QHash<QString, QPair<QString, arp::ui::Role> > m_users;
};

/* 记录下发的命令；自动回结果时下一轮事件循环把成功的结果推进结果源，执行成功时把位置改到目标。 */
class RecordingWriter : public ControlCommandWriter {
public:
    RecordingWriter(MemoryControlResultSource *results, wf::SimulatedStateView *live,
                    const wf::WfConfig *config)
        : autoRespond(false), m_results(results), m_live(live), m_config(config) {}

    bool write(const wf::ControlOrder &order, qint64 controlStep, qint64 *requestId,
               QString *error) override {
        Q_UNUSED(error);
        orders.append(qMakePair(order, controlStep));
        *requestId = 1000 + orders.size();
        requestIds.append(*requestId);
        if (!autoRespond) {
            return true;
        }
        MemoryControlResultSource *results = m_results;
        wf::SimulatedStateView *live = m_live;
        const wf::WfConfig *config = m_config;
        const qint64 id = *requestId;
        QTimer::singleShot(0, [results, live, config, order, controlStep, id]() {
            ControlOutcome outcome;
            outcome.CTRLSIGNALID = order.CTRLSIGNALID;
            outcome.controlStep = controlStep;
            outcome.ticketId = order.ticketId;
            outcome.ticketItem = order.ticketItem;
            outcome.requestId = id;
            results->push(outcome);
            double position = 0.0;
            const arp::RTCONTROL *control = config->findControl(order.CTRLSIGNALID);
            const arp::CFGEQUIP *equip =
                control == nullptr ? nullptr : config->findEquip(control->EQUIPID);
            if (controlStep == controlStepExecute() && equip != nullptr &&
                wf::targetPositionOf(order.OPERTYPE, &position)) {
                live->setDigital(equip->STATEYXID, position);
            }
        });
        return true;
    }

    bool autoRespond;
    QList<QPair<wf::ControlOrder, qint64> > orders;
    QList<qint64> requestIds;  // 与 orders 一一对应

private:
    MemoryControlResultSource *m_results;
    wf::SimulatedStateView *m_live;
    const wf::WfConfig *m_config;
};

struct Rig {
    arp::db::Database db;
    wf::WfTables tables;
    WfService service;
    wf::SimulatedStateView live;
    MemoryControlResultSource results;
    std::unique_ptr<RecordingWriter> writer;
    arp::ui::Session session;
    TestDirectory directory;
};

bool buildDatabase(const QStringList &args, const QString &dir, arp::db::Database *db,
                   QString *error) {
    const QString ini = dir + QStringLiteral("/wf.ini");
    QFile file(ini);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *error = QStringLiteral("无法写入临时配置");
        return false;
    }
    file.write(QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                   .arg(args.at(1), dir + QStringLiteral("/wf.sqlite"))
                   .toUtf8());
    file.close();
    int statements = 0;
    return db->loadFromIni(ini, error) && db->open(error) &&
           db->execScript(args.at(2), &statements, error) &&
           db->execScript(args.at(3), &statements, error);
}

/* 现场状态：断路器合、母线刀闸合、接地刀闸分、手动刀闸合。 */
void resetLive(Rig *rig) {
    rig->live.clear();
    rig->live.setDigital(3001, 1.0);
    rig->live.setDigital(3002, 1.0);
    rig->live.setDigital(3003, 0.0);
    rig->live.setDigital(3004, 1.0);
}

ControlTarget breaker() {
    ControlTarget target;
    target.CTRLSIGNALID = 4001;
    return target;
}

arp::ui::StatusTone wfTone(const ControlDialog &dialog) {
    const arp::ui::StatusLabel *label =
        dialog.findChild<arp::ui::StatusLabel *>(QStringLiteral("control.wf"));
    return label != nullptr ? label->tone() : arp::ui::StatusTone::Normal;
}

void fillPeople(Rig *rig, DutyPeopleBox *people) {
    people->fill(rig->directory.password(QStringLiteral("值班甲")), QStringLiteral("值班乙"),
                 rig->directory.password(QStringLiteral("值班乙")), QStringLiteral("维护丙"));
}

void checkAllowed(Rig *rig) {
    rig->writer->orders.clear();
    ControlDialog dialog(&rig->service, breaker());
    expect(
        dialog.operType() == wf::kOperTypeOpen && dialog.stage() == ControlDialog::Stage::Ready &&
            dialog.lastCheck().permit == wf::Permit::Passed &&
            dialog.wfText() == dialog.lastCheck().message &&
            dialog.wfText().endsWith(QStringLiteral("五防校验通过")) &&
            wfTone(dialog) == arp::ui::StatusTone::Normal && dialog.canSelect(),
        QStringLiteral("一体化允许：断路器在合位，缺省分闸，五防通过可以选择：") + dialog.wfText());

    QString error;
    dialog.people()->fill(QStringLiteral("错的口令"), QStringLiteral("值班乙"),
                          rig->directory.password(QStringLiteral("值班乙")));
    expect(!dialog.select(&error) && error.contains(QStringLiteral("操作人口令不对")) &&
               rig->writer->orders.isEmpty(),
           QStringLiteral("操作人口令不对不下发：") + error);
    dialog.people()->fill(rig->directory.password(QStringLiteral("值班甲")),
                          QStringLiteral("值班甲"),
                          rig->directory.password(QStringLiteral("值班甲")));
    expect(!dialog.select(&error) && error.contains(QStringLiteral("监护人不能是操作人")),
           QStringLiteral("监护人是本人不下发：") + error);
    dialog.people()->fill(rig->directory.password(QStringLiteral("值班甲")),
                          QStringLiteral("监视丁"),
                          rig->directory.password(QStringLiteral("监视丁")));
    expect(!dialog.select(&error) && error.contains(QStringLiteral("没有监护权限")),
           QStringLiteral("监视用户不能当监护人：") + error);

    dialog.people()->fill(rig->directory.password(QStringLiteral("值班甲")),
                          QStringLiteral("值班乙"),
                          rig->directory.password(QStringLiteral("值班乙")));
    expect(dialog.select(&error) &&
               waitUntil([&dialog]() { return dialog.stage() == ControlDialog::Stage::Selecting; }),
           QStringLiteral("核对人员后下发选择，等返校：") + error);
    expect(rig->writer->orders.size() == 1 &&
               rig->writer->orders.at(0).second == controlStepSelect() &&
               rig->writer->orders.at(0).first.CTRLSIGNALID == 4001 &&
               rig->writer->orders.at(0).first.OPERTYPE == wf::kOperTypeOpen &&
               rig->writer->orders.at(0).first.wfResult == wf::WfResultPassed &&
               rig->writer->orders.at(0).first.operatorName == QStringLiteral("值班甲") &&
               rig->writer->orders.at(0).first.supervisorName == QStringLiteral("值班乙") &&
               rig->writer->orders.at(0).first.ticketId == 0,
           QStringLiteral("选择命令带五防通过、操作人、监护人，不带票号"));
    expect(!dialog.canExecute(), QStringLiteral("返校前不能执行"));
    // 别人的结论（同一遥控、同一阶段，请求编号不同）不算：还在等返校。
    ControlOutcome selected;
    selected.CTRLSIGNALID = 4001;
    selected.controlStep = controlStepSelect();
    selected.requestId = rig->writer->requestIds.at(0) + 500;
    selected.resultCode = 1;
    rig->results.push(selected);
    expect(!waitUntil([&dialog]() { return dialog.stage() != ControlDialog::Stage::Selecting; },
                      300),
           QStringLiteral("别的请求的结论不当成自己的，仍在等返校"));
    selected.requestId = rig->writer->requestIds.at(0);
    selected.resultCode = 0;
    rig->results.push(selected);
    expect(waitUntil([&dialog]() { return dialog.canExecute(); }) &&
               dialog.statusText().contains(QStringLiteral("返校成功")),
           QStringLiteral("返校成功后可以执行：") + dialog.statusText());
    expect(dialog.execute(&error) && rig->writer->orders.size() == 2 &&
               rig->writer->orders.at(1).second == controlStepExecute() &&
               rig->writer->orders.at(1).first.wfResult == wf::WfResultPassed,
           QStringLiteral("执行命令带同样的五防结果"));
    ControlOutcome executed = selected;
    executed.controlStep = controlStepExecute();
    executed.requestId = rig->writer->requestIds.at(1);
    rig->results.push(executed);
    expect(waitUntil([&dialog]() { return dialog.stage() == ControlDialog::Stage::Done; }) &&
               dialog.statusText() == QStringLiteral("遥控成功"),
           QStringLiteral("执行结果：") + dialog.statusText());
}

void checkDenied(Rig *rig) {
    rig->writer->orders.clear();
    rig->live.setDigital(3003, 1.0);  // 接地刀闸合上了
    rig->live.setDigital(3001, 0.0);
    ControlDialog dialog(&rig->service, breaker());
    expect(dialog.operType() == wf::kOperTypeClose &&
               dialog.stage() == ControlDialog::Stage::Blocked && !dialog.canSelect() &&
               dialog.wfText() == QStringLiteral("五防不通过：接地刀闸在合位，不能合断路器") &&
               dialog.lastCheck().RULEID == 31 &&
               dialog.lastCheck().permit == wf::Permit::Refused &&
               wfTone(dialog) == arp::ui::StatusTone::Alarm,
           QStringLiteral("闭锁投入、违反规则：照实提示、告警色，不能选择：") + dialog.wfText());
    QString error;
    dialog.people()->fill(rig->directory.password(QStringLiteral("值班甲")),
                          QStringLiteral("值班乙"),
                          rig->directory.password(QStringLiteral("值班乙")));
    expect(!dialog.select(&error) && rig->writer->orders.isEmpty(),
           QStringLiteral("五防不通过不下发：") + error);
    resetLive(rig);
}

void checkWithoutWf(Rig *rig) {
    rig->writer->orders.clear();
    wf::WfTables none = rig->tables;
    none.sysInfo[0].ISWFEXIST = 0;
    rig->service.setTables(none);
    ControlDialog dialog(&rig->service, breaker());
    expect(dialog.stage() == ControlDialog::Stage::Ready &&
               dialog.lastCheck().permit == wf::Permit::NotChecked &&
               dialog.wfText() == QStringLiteral("本站不经五防"),
           QStringLiteral("没有五防：照旧可以遥控：") + dialog.wfText());
    QString error;
    dialog.people()->fill(rig->directory.password(QStringLiteral("值班甲")),
                          QStringLiteral("值班乙"),
                          rig->directory.password(QStringLiteral("值班乙")));
    expect(dialog.select(&error) && rig->writer->orders.size() == 1 &&
               rig->writer->orders.at(0).first.wfResult == wf::WfResultNotChecked,
           QStringLiteral("没有五防：命令里五防结果为未经五防"));
    rig->service.setTables(rig->tables);
}

void checkDevice(Rig *rig) {
    rig->writer->orders.clear();
    wf::WfTables device = rig->tables;
    device.sysInfo[0].WFTYPE = wf::kWfTypeDevice;
    rig->service.setTables(device);
    {
        ControlDialog dialog(&rig->service, breaker());
        expect(dialog.stage() == ControlDialog::Stage::Blocked &&
                   dialog.lastCheck().wfResult == wf::WfResultUnavailable &&
                   dialog.wfText().contains(QStringLiteral("五防不可用")),
               QStringLiteral("独立装置方式没有校验器：五防不可用：") + dialog.wfText());
    }

    arp::front::MemoryByteTransport *hostSide = new arp::front::MemoryByteTransport();
    arp::front::MemoryByteTransport *driverSide = new arp::front::MemoryByteTransport();
    arp::front::MemoryByteTransport::pair(hostSide, driverSide);
    wf::SimulatedHost host(hostSide);
    wf::SimulatedDeviceDriver driver(driverSide);
    host.start();
    driver.start();
    wf::DeviceChecker checker(&rig->service.config(), &driver);
    checker.setAnswerTimeoutMs(300);
    rig->service.setDeviceChecker(&checker);

    host.setBehavior(wf::SimulatedHost::Behavior::Silent);
    {
        ControlDialog dialog(&rig->service, breaker());
        expect(dialog.stage() == ControlDialog::Stage::Checking && !dialog.canSelect(),
               QStringLiteral("模拟五防机：等应答时不能选择"));
        expect(waitUntil([&dialog]() { return dialog.stage() == ControlDialog::Stage::Blocked; }) &&
                   dialog.lastCheck().wfResult == wf::WfResultUnavailable && !dialog.canSelect() &&
                   dialog.wfText().contains(QStringLiteral("五防不可用")),
               QStringLiteral("模拟五防机不应答：超时按不通过：") + dialog.wfText());
    }
    host.setBehavior(wf::SimulatedHost::Behavior::Allow);
    {
        ControlDialog dialog(&rig->service, breaker());
        expect(waitUntil([&dialog]() { return dialog.stage() == ControlDialog::Stage::Ready; }) &&
                   dialog.lastCheck().wfResult == wf::WfResultPassed,
               QStringLiteral("模拟五防机允许：可以选择"));
    }
    host.setBehavior(wf::SimulatedHost::Behavior::Deny, 31);
    {
        ControlDialog dialog(&rig->service, breaker());
        expect(waitUntil([&dialog]() { return dialog.stage() == ControlDialog::Stage::Blocked; }) &&
                   dialog.wfText().contains(QStringLiteral("接地刀闸在合位，不能合断路器")),
               QStringLiteral("模拟五防机禁止：提示按编码找：") + dialog.wfText());
    }
    expect(rig->writer->orders.isEmpty(), QStringLiteral("独立装置方式下没有下发任何命令"));
    rig->service.setDeviceChecker(nullptr);
    rig->service.setTables(rig->tables);
}

/* 五防闭锁退出（WFLOCK 为 0）：违反规则的遥控照样允许下发，提示照实写、用提醒色，命令带不通过和
 * 规则号；违反规则的票项预演照样通过，提示写在该项上。 */
void checkLockReleased(Rig *rig) {
    rig->writer->orders.clear();
    wf::WfTables released = rig->tables;
    released.sysInfo[0].WFLOCK = 0;
    rig->service.setTables(released);
    rig->live.setDigital(3003, 1.0);
    rig->live.setDigital(3001, 0.0);
    {
        ControlDialog dialog(&rig->service, breaker());
        expect(
            dialog.stage() == ControlDialog::Stage::Ready && dialog.canSelect() &&
                dialog.lastCheck().permit == wf::Permit::LockReleased &&
                dialog.wfText() == QStringLiteral("五防不通过（接地刀闸在合位，不能合断路器），"
                                                  "五防闭锁已退出，仍允许下发") &&
                wfTone(dialog) == arp::ui::StatusTone::LowAlarm,
            QStringLiteral("闭锁退出：违反规则也能选择，提示照实、用提醒色：") + dialog.wfText());
        QString error;
        fillPeople(rig, dialog.people());
        expect(dialog.select(&error) && rig->writer->orders.size() == 1 &&
                   rig->writer->orders.at(0).first.wfResult == wf::WfResultRejected &&
                   rig->writer->orders.at(0).first.wfRuleId == 31,
               QStringLiteral("闭锁退出：下发的命令带五防不通过和规则号 31"));
    }
    resetLive(rig);
    TicketWindow window(&rig->service);
    QString error;
    expect(window.newTicket(QStringLiteral("闭锁退出的票"), &error) > 0 &&
               window.addOperation(203, wf::kOperTypeClose, &error) && window.rehearse(&error) &&
               waitUntil(
                   [&window]() { return window.summary().startsWith(QStringLiteral("预演通过")); }),
           QStringLiteral("闭锁退出：违反规则的票项预演照样通过：") + window.summary() + error);
    expect(window.itemResult(0).startsWith(QStringLiteral("预演通过：五防不通过（")) &&
               window.itemResult(0).contains(QStringLiteral("隔离刀闸没有拉开，不能合接地刀闸")) &&
               window.itemResult(0).contains(QStringLiteral("五防闭锁已退出")) &&
               window.canExecute(),
           QStringLiteral("闭锁退出：提示照实写在该项上，票可以执行：") + window.itemResult(0));
    window.deleteTicket(&error);
    rig->service.setTables(rig->tables);
}

/* 五防不可用、该遥控 WFINVALIDYK 非 0、闭锁投入：按设置允许，提醒色，命令带五防不可用；
 * WFINVALIDYK 为 0 的遥控不允许，用通讯中断色。 */
void checkBySetting(Rig *rig) {
    rig->writer->orders.clear();
    resetLive(rig);
    wf::WfTables device = rig->tables;
    device.sysInfo[0].WFTYPE = wf::kWfTypeDevice;
    rig->service.setTables(device);
    ControlTarget earth;
    earth.CTRLSIGNALID = 4003;
    {
        ControlDialog dialog(&rig->service, earth);
        expect(dialog.stage() == ControlDialog::Stage::Ready &&
                   dialog.lastCheck().permit == wf::Permit::BySetting &&
                   dialog.wfText() ==
                       QStringLiteral("五防不可用（没有接入五防装置），按设置允许遥控") &&
                   wfTone(dialog) == arp::ui::StatusTone::LowAlarm,
               QStringLiteral("不可用、WFINVALIDYK=1：按设置允许：") + dialog.wfText());
        QString error;
        fillPeople(rig, dialog.people());
        expect(dialog.select(&error) && rig->writer->orders.size() == 1 &&
                   rig->writer->orders.at(0).first.wfResult == wf::WfResultUnavailable,
               QStringLiteral("按设置允许：命令带五防不可用"));
    }
    {
        ControlDialog dialog(&rig->service, breaker());
        expect(dialog.stage() == ControlDialog::Stage::Blocked &&
                   dialog.wfText() == QStringLiteral("五防不可用：没有接入五防装置") &&
                   wfTone(dialog) == arp::ui::StatusTone::CommBreak,
               QStringLiteral("不可用、WFINVALIDYK=0：不允许：") + dialog.wfText());
    }
    rig->service.setTables(rig->tables);
}

void checkNoResults(Rig *rig) {
    rig->writer->orders.clear();
    rig->service.setResults(nullptr);
    ControlDialog dialog(&rig->service, breaker());
    QString error;
    dialog.people()->fill(rig->directory.password(QStringLiteral("值班甲")),
                          QStringLiteral("值班乙"),
                          rig->directory.password(QStringLiteral("值班乙")));
    waitUntil([&dialog]() { return dialog.stage() != ControlDialog::Stage::Checking; });
    expect(!dialog.canSelect() && dialog.statusText().contains(QStringLiteral("读不到遥控结论")),
           QStringLiteral("读不回结果时「选择」不能点并说明原因：") + dialog.statusText());
    expect(!dialog.select(&error) && error.contains(QStringLiteral("读不到遥控结论")) &&
               rig->writer->orders.isEmpty() && dialog.stage() != ControlDialog::Stage::Selected,
           QStringLiteral("读不回结果时不下发选择（与操作票一致）：") + error);
    QString executeError;
    expect(!dialog.execute(&executeError) && rig->writer->orders.isEmpty(),
           QStringLiteral("读不回结果时也不能执行"));
    rig->service.setResults(&rig->results);
}

QString itemTerms(const wf::Ticket &ticket) {
    QStringList terms;
    for (int i = 0; i < ticket.items.size(); ++i) {
        terms << ticket.items.at(i).OPERTERM;
    }
    return terms.join(QStringLiteral(" / "));
}

void checkTickets(Rig *rig) {
    resetLive(rig);
    rig->writer->orders.clear();
    TicketWindow window(&rig->service);
    rig->service.runner()->setPositionPollMs(20);
    QString error;

    // 开票：合上接地刀闸，但母线刀闸还合着，预演不通过。
    const qint64 id = window.newTicket(QStringLiteral("甲间隔转检修"), &error);
    expect(id > 0 && window.addOperation(203, wf::kOperTypeClose, &error) &&
               window.ticket().items.size() == 1,
           QStringLiteral("点图开票：合上接地刀闸：") + error);
    expect(window.rehearse(&error) && waitUntil([&window]() {
               return window.summary().startsWith(QStringLiteral("预演不通过"));
           }),
           QStringLiteral("预演结束：") + window.summary());
    expect(window.itemResult(0).contains(QStringLiteral("隔离刀闸没有拉开，不能合接地刀闸")) &&
               window.summary().contains(QStringLiteral("第 1 项")),
           QStringLiteral("预演不通过标出项和规则：") + window.itemResult(0));
    window.people()->fill(
        rig->directory.password(QStringLiteral("值班甲")), QStringLiteral("值班乙"),
        rig->directory.password(QStringLiteral("值班乙")), QStringLiteral("维护丙"));
    expect(!window.canExecute() && !window.execute(wf::kExecuteModeContinuous, &error) &&
               rig->writer->orders.isEmpty(),
           QStringLiteral("预演不通过的票不能执行：") + error);

    // 改票：先拉开断路器、再拉开母线刀闸、再合接地刀闸，最后一项提示。
    expect(window.removeItem(0, &error) && window.addOperation(201, wf::kOperTypeOpen, &error) &&
               window.addOperation(202, wf::kOperTypeOpen, &error) &&
               window.addOperation(203, wf::kOperTypeClose, &error) &&
               window.addItem(wf::kExecuteTypePrompt, QStringLiteral("核对现场设备位置"), 0, 0,
                              &error) &&
               window.ticket().items.size() == 4 && window.currentTicket() == id,
           QStringLiteral("改票：") + itemTerms(window.ticket()) + error);
    expect(window.ticket().items.at(0).OPERTERM == QStringLiteral("拉开甲断路器"),
           QStringLiteral("操作项按术语写：") + window.ticket().items.at(0).OPERTERM);
    expect(window.rehearse(&error) && waitUntil([&window]() {
               return window.summary().startsWith(QStringLiteral("预演通过"));
           }) &&
               window.ticket().state() == wf::TicketState::Rehearsed && window.canExecute(),
           QStringLiteral("改过的票预演通过：") + window.summary());
    expect(window.itemResult(2) == QStringLiteral("预演通过"),
           QStringLiteral("逐项给出预演结果：") + window.itemResult(2));

    // 连续执行：遥控项经内存通道下发、内存结果源回结果；提示项确认。
    rig->writer->autoRespond = true;
    window.people()->fill(
        rig->directory.password(QStringLiteral("值班甲")), QStringLiteral("值班乙"),
        rig->directory.password(QStringLiteral("值班乙")), QStringLiteral("维护丙"));
    expect(window.execute(wf::kExecuteModeContinuous, &error) && window.executing(),
           QStringLiteral("核对人员后开始执行：") + error);
    const bool finished = waitUntil(
        [&window]() {
            window.confirmItem();
            return !window.summary().isEmpty() &&
                   window.summary().startsWith(QStringLiteral("执行完成"));
        },
        10000);
    expect(finished, QStringLiteral("执行完成：") + window.summary());
    int selects = 0;
    int executes = 0;
    bool fields = true;
    for (int i = 0; i < rig->writer->orders.size(); ++i) {
        const wf::ControlOrder &order = rig->writer->orders.at(i).first;
        selects += rig->writer->orders.at(i).second == controlStepSelect() ? 1 : 0;
        executes += rig->writer->orders.at(i).second == controlStepExecute() ? 1 : 0;
        fields = fields && order.ticketId == id && order.ticketItem >= 1 && order.ticketItem <= 3 &&
                 order.wfResult == wf::WfResultPassed &&
                 order.operatorName == QStringLiteral("值班甲") &&
                 order.supervisorName == QStringLiteral("值班乙");
    }
    expect(selects == 3 && executes == 3 && fields,
           QStringLiteral("三个遥控项各选择、执行一次，命令带票号项号、五防结果、人名：%1 / %2")
               .arg(selects)
               .arg(executes));
    expect(window.itemResult(0) == QStringLiteral("已执行") &&
               window.itemResult(3) == QStringLiteral("已执行"),
           QStringLiteral("各项结果：") + window.itemResult(0) + QStringLiteral(" ") +
               window.itemResult(3));
    bool archived = false;
    const QList<arp::WFHISTORYTICKET> history = window.history();
    for (int i = 0; i < history.size(); ++i) {
        archived = archived || (history.at(i).ID == id &&
                                history.at(i).EXECUTERESULT == wf::kExecuteResultCompleted &&
                                history.at(i).OPERATOR == QStringLiteral("值班甲") &&
                                history.at(i).WATCH == QStringLiteral("维护丙"));
    }
    expect(archived && window.ticket().state() == wf::TicketState::Completed,
           QStringLiteral("完成的票归档到历史票，带人员"));
    rig->writer->autoRespond = false;

    // 从典型票复制一张操作票；删票。
    wf::Ticket typical;
    typical.head.TICKETTYPE = wf::kTicketTypeTypical;
    typical.head.NAME = QStringLiteral("甲间隔典型票");
    arp::WFTICKETITEM item;
    item.ITEMINDEX = 1;
    item.EXECUTETYPE = wf::kExecuteTypePrompt;
    item.OPERTERM = QStringLiteral("核对调度指令");
    typical.items << item;
    expect(rig->service.store()->create(&typical, &error), QStringLiteral("建典型票：") + error);
    window.refreshLists();
    expect(window.copyAsOperation(typical.head.ID, QStringLiteral("从典型票开的票"), &error) &&
               window.ticket().head.TICKETTYPE == wf::kTicketTypeOperation &&
               window.ticket().items.size() == 1 &&
               window.ticket().items.at(0).OPERTERM == QStringLiteral("核对调度指令"),
           QStringLiteral("从典型票复制为操作票：") + error);
    const qint64 copied = window.currentTicket();
    expect(window.deleteTicket(&error) && window.currentTicket() == 0,
           QStringLiteral("删票：") + error);
    wf::Ticket gone;
    expect(!rig->service.store()->load(copied, &gone, &error), QStringLiteral("删掉的票读不到了"));

    // 没登录不能开票。
    rig->session.end();
    expect(window.newTicket(QStringLiteral("没登录"), &error) == 0 &&
               error.contains(QStringLiteral("登录")),
           QStringLiteral("没登录不能开票：") + error);
    rig->session.begin(QStringLiteral("值班甲"), arp::ui::Role::Operator);
}

/* 实时库宿主进程：实例名带进程号和随机后缀，多个工作树同时跑也不撞；收尾先 SIGTERM 让它正常分离
 * （Qt 删掉共享段和键文件），等不到再杀。 */
class RtdbHost {
public:
    RtdbHost()
        : m_instance(QStringLiteral("arpcw%1x%2")
                         .arg(QCoreApplication::applicationPid())
                         .arg(QRandomGenerator::global()->bounded(1000000))) {}

    ~RtdbHost() {
        arp::rtdb::RtdbMng::instance().close();
        if (m_process.state() == QProcess::NotRunning) {
            return;
        }
#ifndef Q_OS_WIN
        m_process.terminate();
        if (m_process.waitForFinished(3000)) {
            return;
        }
#endif
        m_process.kill();
        m_process.waitForFinished(2000);
    }

    /* 起宿主并附着它的共享段。 */
    bool start(const QString &program) {
        QString exe;
        QStringList launchArgs;
        arp::core::resolveServiceLaunch(program,
                                        QStringList()
                                            << QStringLiteral("--instance") << m_instance
                                            << QStringLiteral("--run-for-ms")
                                            << QStringLiteral("60000"),
                                        &exe, &launchArgs);
        m_process.start(exe, launchArgs);
        if (!m_process.waitForStarted(5000)) {
            return false;
        }
        const std::string name = m_instance.toStdString();
        return waitUntil(
            [&name]() {
                return arp::rtdb::RtdbMng::instance().attachShared(name) == arp::rtdb::kOk;
            },
            8000);
    }

private:
    QProcess m_process;
    QString m_instance;
};

/* 代替 scada：从命令队列取客户端的遥控命令，往结果队列写结论（source 为 scada，带票号、项号）；
 * 每条结论前先写一条前置的回执（拒绝），客户端应当不理会它。执行成功时把位置改到目标。 */
class ScadaStandIn {
public:
    ScadaStandIn(wf::SimulatedStateView *live, const wf::WfConfig *config)
        : m_live(live), m_config(config) {
        m_timer.setInterval(20);
        QObject::connect(&m_timer, &QTimer::timeout, [this]() { serve(); });
        m_timer.start();
    }

    QString rejectReason;  // 非空时拒绝选择，结论文字用它
    QList<arp::rtdb::CommandValue> commands;
    // 和 scada 一样：一个遥控已经选择（还没执行或撤销）时，再来的选择拒绝「已在选择或执行」。
    QSet<qint64> selected;

private:
    void serve() {
        arp::rtdb::RtdbMng &db = arp::rtdb::RtdbMng::instance();
        arp::rtdb::CommandValue command;
        while (db.popCommand(&command)) {
            commands.append(command);
            arp::rtdb::ControlResult front = arp::rtdb::ControlResult();
            front.CTRLSIGNALID = command.CTRLSIGNALID;
            front.controlStep = command.controlStep;
            front.resultCode = 1;
            front.source = arp::rtdb::ControlResultSourceFront;
            db.writeControlResult(front);
            const bool isSelect = command.controlStep == controlStepSelect();
            const bool busy = isSelect && selected.contains(command.CTRLSIGNALID);
            const bool reject = isSelect && (!rejectReason.isEmpty() || busy);
            if (isSelect && !reject) {
                selected.insert(command.CTRLSIGNALID);
            } else if (!isSelect) {
                selected.remove(command.CTRLSIGNALID);
            }
            const QString reason = busy ? QStringLiteral("已在选择或执行") : rejectReason;
            arp::rtdb::ControlResult result = arp::rtdb::ControlResult();
            result.CTRLSIGNALID = command.CTRLSIGNALID;
            result.controlStep = command.controlStep;
            result.resultCode = reject ? 1 : 0;
            result.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
            result.source = arp::rtdb::ControlResultSourceScada;
            result.ticketId = command.ticketId;
            result.ticketItem = command.ticketItem;
            result.requestId = command.requestId;
            arp::rtdb::copyUtf8Field(
                (reject ? reason : QStringLiteral("成功")).toUtf8().toStdString(),
                result.reason, sizeof(result.reason));
            db.writeControlResult(result);
            double position = 0.0;
            const arp::RTCONTROL *control = m_config->findControl(command.CTRLSIGNALID);
            const arp::CFGEQUIP *equip =
                control == nullptr ? nullptr : m_config->findEquip(control->EQUIPID);
            if (!reject && command.controlStep == controlStepExecute() && equip != nullptr &&
                wf::targetPositionOf(command.OPERTYPE, &position)) {
                m_live->setDigital(equip->STATEYXID, position);
            }
        }
    }

    wf::SimulatedStateView *m_live;
    const wf::WfConfig *m_config;
    QTimer m_timer;
};

/* 结论经真实的实时库回来：遥控对话框的返校与执行结局，操作票的遥控项（被拒时票中止并写出原因，
 * 成功时完成归档）。 */
void checkRtdb(Rig *rig, const QString &rtdbmng) {
    resetLive(rig);
    RtdbHost host;
    if (!host.start(rtdbmng)) {
        expect(false, QStringLiteral("实时库宿主没有起来"));
        return;
    }
    RtdbControlWriter writer(&rig->service.config());
    RtdbControlResultSource results;
    rig->service.setWriter(&writer);
    rig->service.setResults(&results);
    ScadaStandIn scada(&rig->live, &rig->service.config());
    QString error;

    {
        ControlDialog dialog(&rig->service, breaker());
        dialog.people()->fill(rig->directory.password(QStringLiteral("值班甲")),
                              QStringLiteral("值班乙"),
                              rig->directory.password(QStringLiteral("值班乙")));
        expect(dialog.select(&error) && waitUntil([&dialog]() { return dialog.canExecute(); }) &&
                   dialog.execute(&error) && waitUntil([&dialog]() {
                       return dialog.stage() == ControlDialog::Stage::Done;
                   }) &&
                   dialog.statusText() == QStringLiteral("遥控成功"),
               QStringLiteral("实时库：遥控对话框读到返校和执行结论：") + dialog.statusText());
    }
    expect(scada.commands.size() == 2 && scada.commands.at(0).wfResult == wf::WfResultPassed &&
               QString::fromStdString(arp::rtdb::utf8Field(
                   scada.commands.at(0).supervisorName,
                   sizeof(scada.commands.at(0).supervisorName))) == QStringLiteral("值班乙"),
           QStringLiteral("实时库：命令队列里的命令带五防结果和监护人"));
    expect(scada.commands.size() == 2 &&
               scada.commands.at(0).source == arp::rtdb::CommandSourceLocalHmi &&
               scada.commands.at(1).source == arp::rtdb::CommandSourceLocalHmi &&
               scada.commands.at(0).sourcePort == 0 && scada.commands.at(0).sourceChannel == 0,
           QStringLiteral("实时库：单项遥控的命令来源是本站人机"));

    // 同一遥控两个对话框先后选择：先到的被接受（返校成功），后到的被拒「已在选择或执行」，
    // 各自按请求编号拿到自己的结论，不会把对方的当成自己的。
    {
        ControlDialog first(&rig->service, breaker());
        ControlDialog second(&rig->service, breaker());
        first.people()->fill(rig->directory.password(QStringLiteral("值班甲")),
                             QStringLiteral("值班乙"),
                             rig->directory.password(QStringLiteral("值班乙")));
        second.people()->fill(rig->directory.password(QStringLiteral("值班甲")),
                              QStringLiteral("值班乙"),
                              rig->directory.password(QStringLiteral("值班乙")));
        QString firstError;
        QString secondError;
        const bool firstSent = first.select(&firstError) && waitUntil([&first]() {
            return first.stage() == ControlDialog::Stage::Selecting ||
                   first.stage() == ControlDialog::Stage::Selected;
        });
        const bool secondSent = second.select(&secondError);
        expect(firstSent && secondSent &&
                   waitUntil([&first, &second]() {
                       return first.canExecute() &&
                              second.stage() == ControlDialog::Stage::Ready &&
                              second.statusText().contains(QStringLiteral("已在选择或执行"));
                   }),
               QStringLiteral("实时库：同一遥控两路请求各拿各的结论：先到的「%1」，后到的「%2」")
                   .arg(first.statusText(), second.statusText()));
        expect(first.cancelControl(&firstError), QStringLiteral("实时库：先到的撤销选择"));
        waitUntil([&scada]() { return scada.selected.isEmpty(); });
    }
    scada.commands.clear();

    resetLive(rig);
    TicketWindow window(&rig->service);
    rig->service.runner()->setPositionPollMs(20);
    const auto runTicket = [&window, rig](const QString &name, QString *error) -> qint64 {
        const qint64 id = window.newTicket(name, error);
        if (id == 0 || !window.addOperation(201, wf::kOperTypeOpen, error) ||
            !window.rehearse(error) || !waitUntil([&window]() {
                return window.summary().startsWith(QStringLiteral("预演通过"));
            })) {
            return 0;
        }
        window.people()->fill(rig->directory.password(QStringLiteral("值班甲")),
                              QStringLiteral("值班乙"),
                              rig->directory.password(QStringLiteral("值班乙")));
        if (!window.execute(wf::kExecuteModeContinuous, error) ||
            !waitUntil([&window]() { return window.summary().startsWith(QStringLiteral("执行")); },
                       10000)) {
            return 0;
        }
        return id;
    };
    scada.rejectReason = QStringLiteral("合成拒绝：遥控闭锁");
    const qint64 rejected = runTicket(QStringLiteral("实时库被拒的票"), &error);
    expect(
        rejected > 0 && window.summary().startsWith(QStringLiteral("执行中止")) &&
            window.summary().contains(QStringLiteral("合成拒绝：遥控闭锁")) &&
            window.itemResult(0).contains(QStringLiteral("合成拒绝")),
        QStringLiteral("实时库：scada 拒绝的结论回到操作票，票中止：") + window.summary() + error);
    scada.rejectReason.clear();
    resetLive(rig);
    const qint64 done = runTicket(QStringLiteral("实时库完成的票"), &error);
    expect(done > 0 && window.summary().startsWith(QStringLiteral("执行完成")) &&
               window.itemResult(0) == QStringLiteral("已执行"),
           QStringLiteral("实时库：执行结论回到操作票，票完成：") + window.summary() + error);
    bool ticketFields = false;
    for (int i = 0; i < scada.commands.size(); ++i) {
        ticketFields =
            ticketFields ||
            (scada.commands.at(i).ticketId == done && scada.commands.at(i).ticketItem == 1 &&
             scada.commands.at(i).controlStep == controlStepExecute() &&
             scada.commands.at(i).source == arp::rtdb::CommandSourceTicket);
    }
    int archived = 0;
    const QList<arp::WFHISTORYTICKET> history = window.history();
    for (int i = 0; i < history.size(); ++i) {
        archived += (history.at(i).ID == rejected &&
                     history.at(i).EXECUTERESULT == wf::kExecuteResultAborted) ||
                            (history.at(i).ID == done &&
                             history.at(i).EXECUTERESULT == wf::kExecuteResultCompleted)
                        ? 1
                        : 0;
    }
    expect(ticketFields && archived == 2,
           QStringLiteral("实时库：执行命令带票号项号、来源是操作票，两张票都归档（%1）")
               .arg(archived));
    rig->service.setWriter(rig->writer.get());
    rig->service.setResults(&rig->results);
}

/* 截图：允许、禁止两种遥控对话框，和执行完一张票后的操作票窗口。 */
bool snap(Rig *rig, const QString &dir) {
    resetLive(rig);
    ControlDialog allowed(&rig->service, breaker());
    allowed.setAttribute(Qt::WA_DontShowOnScreen, true);
    allowed.show();
    QApplication::processEvents();
    bool ok = allowed.grab().save(QDir(dir).filePath(QStringLiteral("control-allowed.png")));
    allowed.hide();
    rig->live.setDigital(3003, 1.0);
    rig->live.setDigital(3001, 0.0);
    ControlDialog denied(&rig->service, breaker());
    denied.setAttribute(Qt::WA_DontShowOnScreen, true);
    denied.show();
    QApplication::processEvents();
    ok = denied.grab().save(QDir(dir).filePath(QStringLiteral("control-denied.png"))) && ok;
    denied.hide();
    resetLive(rig);
    TicketWindow window(&rig->service);
    window.setAttribute(Qt::WA_DontShowOnScreen, true);
    const QFontMetrics metrics(window.font());
    window.resize(metrics.averageCharWidth() * 150, metrics.height() * 40);
    const QList<arp::WFHISTORYTICKET> history = window.history();
    if (!history.isEmpty()) {
        window.openTicket(history.first().ID);
    }
    window.show();
    QApplication::processEvents();
    ok = window.grab().save(QDir(dir).filePath(QStringLiteral("ticket-window.png"))) && ok;
    return ok;
}

}  // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    arp::ui::Palette::applyPaper(&app);
    const QStringList args = app.arguments();
    if (args.size() == 2 && args.at(1) == QLatin1String("--help")) {
        out() << QStringLiteral(
            "用法：arp_client_wf_check <arp_db_sqlite 驱动> <01_schema.sql> <wf_fixture.sql> "
            "<arp_rtdbmng> [--snap <目录>]\n"
            "核对遥控确认对话框（一体化允许与禁止、人员核对、没有五防、独立装置超时、读不回结果）\n"
            "和操作票（预演不通过不能执行、预演通过后执行、归档、复制、删票）。\n"
            "  --snap <目录>  另存遥控对话框（允许、禁止）和操作票窗口的截图\n");
        return 0;
    }
    if (args.size() == 2 && args.at(1) == QLatin1String("--version")) {
        out() << kProgram << QStringLiteral(" ") << QString::fromLatin1(ARP_CORE_VERSION_STRING)
              << QStringLiteral("\n");
        return 0;
    }
    QStringList positional = args;
    QString snapDir;
    const int snapAt = positional.indexOf(QStringLiteral("--snap"));
    if (snapAt > 0 && snapAt + 1 < positional.size()) {
        snapDir = positional.at(snapAt + 1);
        positional.removeAt(snapAt + 1);
        positional.removeAt(snapAt);
    }
    if (positional.size() != 5) {
        err() << kProgram
              << QStringLiteral(
                     ": 要三个参数：SQLite 驱动库、建库脚本、五防夹具（用 --help 查看用法）\n");
        return 2;
    }
    QTemporaryDir dir;
    Rig rig;
    QString error;
    if (!dir.isValid() || !buildDatabase(positional, dir.path(), &rig.db, &error) ||
        !wf::WfConfigLoader().load(rig.db, &rig.tables, &error)) {
        err() << kProgram << QStringLiteral(": 建临时库失败：") << error << QStringLiteral("\n");
        return 1;
    }
    rig.directory.add(QStringLiteral("值班甲"), arp::ui::Role::Operator);
    rig.directory.add(QStringLiteral("值班乙"), arp::ui::Role::Operator);
    rig.directory.add(QStringLiteral("维护丙"), arp::ui::Role::Maintenance);
    rig.directory.add(QStringLiteral("监视丁"), arp::ui::Role::Monitor);
    rig.session.begin(QStringLiteral("值班甲"), arp::ui::Role::Operator);
    rig.writer.reset(new RecordingWriter(&rig.results, &rig.live, &rig.service.config()));
    expect(rig.service.load(&rig.db, &error) && rig.service.hasWf(),
           QStringLiteral("装五防配置：") + error);
    rig.service.setLiveView(&rig.live);
    rig.service.setWriter(rig.writer.get());
    rig.service.setResults(&rig.results);
    rig.service.setPeople(&rig.session, &rig.directory);
    resetLive(&rig);

    checkAllowed(&rig);
    checkDenied(&rig);
    checkWithoutWf(&rig);
    checkDevice(&rig);
    checkNoResults(&rig);
    checkTickets(&rig);
    checkLockReleased(&rig);
    checkBySetting(&rig);
    checkRtdb(&rig, positional.at(4));
    if (!snapDir.isEmpty()) {
        QDir().mkpath(snapDir);
        expect(snap(&rig, snapDir), QStringLiteral("存截图到 ") + snapDir);
    }

    out() << kProgram << QStringLiteral(": %1 项通过，%2 项失败\n").arg(g_passes).arg(g_failures);
    return g_failures == 0 ? 0 : 1;
}
