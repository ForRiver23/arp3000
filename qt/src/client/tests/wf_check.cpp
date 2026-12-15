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
 *  - 挂牌、摘牌（docs/ui/wf-client.md 第 4 节）：挂牌对话框写 HISSIGNDATA 与 SIGNDATA，同设备多牌叠加时
 *    主接线图角标「禁合×2」加「警示」、信息卡列出各块；非本人摘牌没有监护人确认被拒、本人不能监护、
 *    带监护人代摘通过，每摘一块写明剩几块；监视用户不能挂牌。
 *  - 操作票的挂牌项、摘牌项（加项、预演、执行后设备上的牌跟着变）；审核流（要求审核时提交、批准、
 *    退回，审核人不能是提交人、口令不对、监视用户不能审核，没批准不能执行）；票面 HTML、文本导出与
 *    PDF 打印；模拟预演时主接线图叠加模拟位置和「模拟预演态」提示条、不下发遥控，结束、关窗后恢复。
 * 用户口令每次运行随机生成，不写在代码里。返回 0 表示全部通过。
 */
#include "control_channel.h"
#include "control_dialog.h"
#include "duty_people.h"
#include "manual_port.h"
#include "place_sign_dialog.h"
#include "remove_sign_dialog.h"
#include "sld_signs.h"
#include "sld_view.h"
#include "ticket_print_dialog.h"
#include "ticket_window.h"
#include "wf_service.h"

#include "arp/canvas/document.h"
#include "arp/canvas/mock_data.h"
#include "arp/canvas/sign_badge_item.h"
#include "arp/canvas/wiring_scene.h"
#include "arp/realtime/live_data_source.h"
#include "arp/symbols/symbol_kind.h"
#include "arp/wf/sign_store.h"

#include "arp/core/service_launch.h"
#include "arp/core/version.h"
#include "arp/db/database.h"
#include "arp/front/memory_byte_transport.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/ui/login_dialog.h"
#include "arp/ui/palette.h"
#include "arp/ui/session.h"
#include "arp/ui/user_directory.h"
#include "arp/ui/widgets.h"
#include "arp/wf/device_checker.h"
#include "arp/wf/key_transfer.h"
#include "arp/wf/simulated_device_driver.h"
#include "arp/wf/simulated_host.h"
#include "arp/wf/state_view.h"
#include "arp/wf/ticket_runner.h"
#include "arp/wf/ticket_store.h"
#include "arp/wf/wf_config.h"
#include "arp/wf/wf_config_loader.h"
#include "arp/wf/wf_convention.h"

#include <QApplication>
#include <QAction>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QPair>
#include <QProcess>
#include <QPushButton>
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
    RecordingWriter(MemoryResultSource *results, wf::SimulatedStateView *live,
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
        MemoryResultSource *results = m_results;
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
    MemoryResultSource *m_results;
    wf::SimulatedStateView *m_live;
    const wf::WfConfig *m_config;
};

struct Rig {
    arp::db::Database db;
    wf::WfTables tables;
    WfService service;
    wf::SimulatedStateView live;
    MemoryResultSource results;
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
    qint64 failedYx = 0;
    QObject::connect(&window, &TicketWindow::rehearsalFailedAt, &window,
                     [&failedYx](qint64 YXID) { failedYx = YXID; });
    expect(window.rehearse(&error) && waitUntil([&window]() {
               return window.summary().startsWith(QStringLiteral("预演不通过"));
           }),
           QStringLiteral("预演结束：") + window.summary());
    expect(failedYx > 0 && failedYx == window.ticket().items.at(0).YXID,
           QStringLiteral("预演不通过时报出出错那一项的遥信，主接线图框出它：%1").arg(failedYx));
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

    const QString &instance() const { return m_instance; }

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

/* 供 UI-11 调试发令回归测试使用的异步五防校验器（模拟独立五防装置的延迟/超时回调）。 */
class AsyncTestChecker : public wf::Checker {
public:
    AsyncTestChecker() : delayMs(20), firedCount(0) {}

    int delayMs;
    wf::CheckResult nextResult;
    int firedCount;

    void check(const wf::OperationRequest &, const wf::StateView &, Callback done) override {
        const wf::CheckResult result = nextResult;
        int *counter = &firedCount;
        QTimer::singleShot(delayMs, [done, result, counter]() {
            ++(*counter);
            done(result);
        });
    }
};

/* UI-11：核对 RtdbDebugControlPort::send() 的五防与挂牌安全防线：
 * (a) wfResult 绝不默认 Passed(1)；
 * (b) 异步 WfMode::Device 走堆共享状态、超时拒发且晚到回调不写栈；
 * (c) 校验拒绝立即拒发，NEEDWFCHECK==0 / ISWFEXIST==0 均不跳过挂牌硬闭锁；
 * (d) 遥调/遥设经挂牌硬闭锁且 wfResult=NotChecked(0)；取消步允许下发且 wfResult=NotChecked(0)。 */
void checkDebugControlPortSecurity(Rig *rig, const QString &instance) {
    resetLive(rig);
    arp::rtdb::CommandValue drained = arp::rtdb::CommandValue::empty();
    while (arp::rtdb::RtdbMng::instance().popCommand(&drained)) {
    }

    rig->session.begin(QStringLiteral("维护丙"), arp::ui::Role::Maintenance);
    arp::realtime::RtdbLiveDataSource liveSrc;
    QString error;
    expect(liveSrc.attach(instance, &error),
           QStringLiteral("UI-11 实时库数据面附着用于调试发令回归：") + error);

    RtdbDebugControlPort port(&rig->session, &liveSrc, &rig->service);
    port.setWfTimeoutMs(100);

    auto makeSwitchReq = [](qint64 operType, int step) {
        arp::realtime::DebugControlRequest req;
        req.targetKind = 0;
        req.signalId = 4001;
        req.controlType = 1;
        req.operType = operType;
        req.controlStep = step;
        return req;
    };

    // 1. 一体化五防允许：下发成功且命令携带真实的 WfResultPassed(1)
    qint64 reqId = 0;
    arp::rtdb::CommandValue cmd = arp::rtdb::CommandValue::empty();
    expect(port.send(makeSwitchReq(wf::kOperTypeOpen, 1), &reqId, &error) && reqId > 0 &&
               arp::rtdb::RtdbMng::instance().popCommand(&cmd) && cmd.CTRLSIGNALID == 4001 &&
               cmd.wfResult == wf::WfResultPassed && cmd.wfRuleId == 0,
           QStringLiteral("UI-11 一体化允许发令带 WfResultPassed：") + error);

    // 2. 一体化五防拒绝：立即返回 false 且队列无命令
    rig->live.setDigital(3003, 1.0);
    rig->live.setDigital(3001, 0.0);
    reqId = 999;
    expect(!port.send(makeSwitchReq(wf::kOperTypeClose, 1), &reqId, &error) && reqId == 0 &&
               !arp::rtdb::RtdbMng::instance().popCommand(&cmd),
           QStringLiteral("UI-11 一体化五防拒绝时立即拦截不下发：") + error);
    resetLive(rig);

    // 3. NEEDWFCHECK==0 且设备挂禁合牌：严禁绕过挂牌硬闭锁
    wf::PlaceSignRequest placeReq;
    placeReq.MODELID = 1;
    placeReq.EQUIPID = 201;
    placeReq.CREATEPERSON = QStringLiteral("维护丙");
    wf::PlaceSignResult placeRes;
    expect(rig->service.signStore()->placeSign(placeReq, &placeRes, &error) &&
               rig->service.reloadSigns(&error),
           QStringLiteral("UI-11 挂禁合牌：") + error);

    wf::WfTables noNeedWf = rig->tables;
    for (int i = 0; i < noNeedWf.controls.size(); ++i) {
        if (noNeedWf.controls.at(i).CTRLSIGNALID == 4001) {
            noNeedWf.controls[i].NEEDWFCHECK = 0;
        }
    }
    rig->service.setTables(noNeedWf);
    rig->live.setDigital(3001, 0.0);
    expect(!port.send(makeSwitchReq(wf::kOperTypeClose, 1), &reqId, &error) &&
               error.contains(QStringLiteral("挂牌硬闭锁")) &&
               !arp::rtdb::RtdbMng::instance().popCommand(&cmd),
           QStringLiteral("UI-11 NEEDWFCHECK==0 仍强制执行挂牌硬闭锁：") + error);

    // 4. ISWFEXIST==0（无五防站）且设备挂禁合牌：严禁跳过挂牌硬闭锁
    wf::WfTables noWfStation = rig->tables;
    noWfStation.sysInfo[0].ISWFEXIST = 0;
    rig->service.setTables(noWfStation);
    expect(!port.send(makeSwitchReq(wf::kOperTypeClose, 1), &reqId, &error) &&
               error.contains(QStringLiteral("挂牌硬闭锁")) &&
               !arp::rtdb::RtdbMng::instance().popCommand(&cmd),
           QStringLiteral("UI-11 ISWFEXIST==0 仍强制执行挂牌硬闭锁：") + error);

    // 5. 摘牌后 NEEDWFCHECK==0：允许下发，但 wfResult 必须为 WfResultNotChecked(0) 而非 1
    int removed = 0;
    int remaining = 0;
    expect(rig->service.signStore()->removeSignsForEquip(201, 0, QStringLiteral("维护丙"),
                                                         QString(), &removed, &remaining, &error) &&
               rig->service.reloadSigns(&error),
           QStringLiteral("UI-11 摘除禁合牌：") + error);
    rig->service.setTables(noNeedWf);
    resetLive(rig);
    expect(port.send(makeSwitchReq(wf::kOperTypeOpen, 1), &reqId, &error) &&
               arp::rtdb::RtdbMng::instance().popCommand(&cmd) &&
               cmd.wfResult == wf::WfResultNotChecked,
           QStringLiteral("UI-11 NEEDWFCHECK==0 下发带 WfResultNotChecked(0) 而非默认 1：") +
               error);

    // 6. 遥调/遥设：全站闭锁牌强制拦截；无牌放行时 wfResult 保持 WfResultNotChecked(0)
    rig->service.setTables(rig->tables);
    wf::PlaceSignRequest siteSign;
    siteSign.MODELID = 5;
    siteSign.EQUIPID = 201;
    siteSign.CREATEPERSON = QStringLiteral("维护丙");
    expect(rig->service.signStore()->placeSign(siteSign, &placeRes, &error) &&
               rig->service.reloadSigns(&error),
           QStringLiteral("UI-11 挂全站闭锁牌：") + error);

    arp::realtime::DebugControlRequest regReq;
    regReq.targetKind = 0;
    regReq.signalId = 4001;
    regReq.controlType = 6;
    regReq.operType = 1;
    regReq.controlStep = 0;
    regReq.settingValue = 12.5;
    expect(!port.send(regReq, &reqId, &error) && error.contains(QStringLiteral("挂牌硬闭锁")) &&
               !arp::rtdb::RtdbMng::instance().popCommand(&cmd),
           QStringLiteral("UI-11 全站闭锁牌拦截调试遥调：") + error);

    arp::realtime::DebugControlRequest setReq;
    setReq.targetKind = 1;
    setReq.signalId = 9001;
    setReq.controlType = 6;
    setReq.operType = 1;
    setReq.controlStep = 0;
    setReq.settingValue = 55.0;
    expect(!port.send(setReq, &reqId, &error) && error.contains(QStringLiteral("挂牌硬闭锁")) &&
               !arp::rtdb::RtdbMng::instance().popCommand(&cmd),
           QStringLiteral("UI-11 全站闭锁牌拦截调试遥设：") + error);

    expect(rig->service.signStore()->removeSignsForEquip(201, 0, QStringLiteral("维护丙"),
                                                         QString(), &removed, &remaining, &error) &&
               rig->service.reloadSigns(&error),
           QStringLiteral("UI-11 摘除全站闭锁牌：") + error);
    // 6a. 配置 NEEDWFCHECK==1 的 RTCONTROL 遥调走 Gate，五防通过带 Passed(1)（与 arp_scada 口径一致）
    expect(port.send(regReq, &reqId, &error) && arp::rtdb::RtdbMng::instance().popCommand(&cmd) &&
               cmd.wfResult == wf::WfResultPassed,
           QStringLiteral("UI-11 NEEDWFCHECK==1 调试遥调经 Gate 通过并带 Passed(1)：") + error);
    // 6b. 配置 NEEDWFCHECK==0 的 RTCONTROL 遥调与 ARPSET 遥设无牌放行且 wfResult 为 WfResultNotChecked(0)
    rig->service.setTables(noNeedWf);
    expect(port.send(regReq, &reqId, &error) && arp::rtdb::RtdbMng::instance().popCommand(&cmd) &&
               cmd.wfResult == wf::WfResultNotChecked,
           QStringLiteral("UI-11 NEEDWFCHECK==0 调试遥调放行且 wfResult 为 WfResultNotChecked(0)：") +
               error);
    rig->service.setTables(rig->tables);
    expect(port.send(setReq, &reqId, &error) && arp::rtdb::RtdbMng::instance().popCommand(&cmd) &&
               cmd.wfResult == wf::WfResultNotChecked,
           QStringLiteral("UI-11 无牌调试遥设放行且 wfResult 为 WfResultNotChecked(0)：") + error);

    // 7. 独立五防装置模式（WfMode::Device）异步回调安全：无校验器拒发、异步通过/拒绝、超时拒发且晚到回调无 UAF
    wf::WfTables deviceTables = rig->tables;
    deviceTables.sysInfo[0].WFTYPE = wf::kWfTypeDevice;
    rig->service.setTables(deviceTables);
    rig->service.setDeviceChecker(nullptr);
    expect(!port.send(makeSwitchReq(wf::kOperTypeOpen, 1), &reqId, &error) &&
               !arp::rtdb::RtdbMng::instance().popCommand(&cmd),
           QStringLiteral("UI-11 独立五防无校验器时拒发：") + error);

    {
        AsyncTestChecker asyncChecker;
        rig->service.setDeviceChecker(&asyncChecker);

        // 7a. 异步通过
        asyncChecker.delayMs = 20;
        asyncChecker.nextResult = wf::CheckResult();
        asyncChecker.nextResult.allowed = true;
        asyncChecker.nextResult.wfResult = wf::WfResultPassed;
        asyncChecker.nextResult.source = wf::CheckSource::Device;
        asyncChecker.nextResult.message = QStringLiteral("独立五防允许");
        expect(port.send(makeSwitchReq(wf::kOperTypeOpen, 1), &reqId, &error) &&
                   arp::rtdb::RtdbMng::instance().popCommand(&cmd) &&
                   cmd.wfResult == wf::WfResultPassed,
               QStringLiteral("UI-11 独立五防异步通过后下发并带 Passed：") + error);

        // 7b. 异步拒绝
        asyncChecker.nextResult.allowed = false;
        asyncChecker.nextResult.wfResult = wf::WfResultRejected;
        asyncChecker.nextResult.message = QStringLiteral("独立五防拒绝合闸");
        expect(!port.send(makeSwitchReq(wf::kOperTypeOpen, 1), &reqId, &error) &&
                   error.contains(QStringLiteral("独立五防拒绝合闸")) &&
                   !arp::rtdb::RtdbMng::instance().popCommand(&cmd),
               QStringLiteral("UI-11 独立五防异步拒绝立即拦截：") + error);

        // 7c. 异步超时 + 晚到回调（验证不悬空写栈、不拿默认 wfResult=1 放行）
        asyncChecker.firedCount = 0;
        asyncChecker.delayMs = 220;
        asyncChecker.nextResult.allowed = true;
        asyncChecker.nextResult.wfResult = wf::WfResultPassed;
        asyncChecker.nextResult.message = QStringLiteral("迟到的允许");
        port.setWfTimeoutMs(80);
        expect(!port.send(makeSwitchReq(wf::kOperTypeOpen, 1), &reqId, &error) &&
                   error.contains(QStringLiteral("超时")) &&
                   !arp::rtdb::RtdbMng::instance().popCommand(&cmd),
               QStringLiteral("UI-11 独立五防异步超时按失败拒发：") + error);
        expect(waitUntil([&asyncChecker]() { return asyncChecker.firedCount >= 1; }, 1000) &&
                   !arp::rtdb::RtdbMng::instance().popCommand(&cmd),
               QStringLiteral("UI-11 超时返回后迟到异步回调安全落空且无悬空写栈"));

        rig->service.setDeviceChecker(nullptr);
    }

    // 8. 未装配 WfService 时对开关遥控 fail-closed
    rig->service.setTables(rig->tables);
    RtdbDebugControlPort noWfPort(&rig->session, &liveSrc, nullptr);
    expect(!noWfPort.send(makeSwitchReq(wf::kOperTypeOpen, 1), &reqId, &error) &&
               !arp::rtdb::RtdbMng::instance().popCommand(&cmd),
           QStringLiteral("UI-11 缺少五防服务时开关调试遥控 fail-closed：") + error);

    // 9. 撤销步（controlStep==3）在五防闭锁态下仍允许下发释放悬空选择，且 wfResult 为 NotChecked(0)
    rig->live.setDigital(3003, 1.0);
    rig->live.setDigital(3001, 0.0);
    expect(port.send(makeSwitchReq(wf::kOperTypeClose, 3), &reqId, &error) &&
               arp::rtdb::RtdbMng::instance().popCommand(&cmd) && cmd.controlStep == 3 &&
               cmd.wfResult == wf::WfResultNotChecked,
           QStringLiteral("UI-11 撤销步放行且 wfResult 为 NotChecked(0)：") + error);

    resetLive(rig);
    rig->service.setTables(rig->tables);
    rig->service.reloadSigns();
    rig->session.begin(QStringLiteral("值班甲"), arp::ui::Role::Operator);
}

/* 结论经真实的实时库回来：遥控对话框的返校与执行结局，操作票的遥控项（被拒时票中止并写出原因，
 * 成功时完成归档）。 */
void checkRtdb(Rig *rig, const QString &rtdbmng) {
    resetLive(rig);
    RtdbHost host;
    if (!host.start(rtdbmng)) {
        expect(false, QStringLiteral("实时库宿主没有起来"));
        return;
    }
    {
        RtdbControlWriter writer(&rig->service.config());
        RtdbResultSource results;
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
    }
    rig->service.setWriter(rig->writer.get());
    rig->service.setResults(&rig->results);
    checkDebugControlPortSecurity(rig, host.instance());
}

/* 主接线图：样例站里的第一个断路器、第一个隔离刀闸改绑到夹具的甲断路器（201，遥信 3001）、
 * 甲母线刀闸（202，遥信 3002），挂牌角标和模拟预演都按它们核对。 */
struct SldRig {
    arp::canvas::Document document;
    QString breaker;
    QString disconnector;
};

QString bindSwitch(arp::canvas::Document *document, qint64 graId, qint64 EQUIPID,
                   qint64 YXID) {
    QList<arp::canvas::Element> &elements = document->sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        if (elements.at(i).graId != graId) {
            continue;
        }
        elements[i].equipId = EQUIPID;
        arp::canvas::PointBinding binding;
        binding.elementId = elements.at(i).id;
        binding.tableKind = arp::canvas::PointTableKind::RtDigital;
        binding.signalId = YXID;
        binding.pointId = YXID;
        binding.equipId = EQUIPID;
        document->sceneData().setBinding(binding);
        return elements.at(i).id;
    }
    return QString();
}

void buildSld(SldRig *rig) {
    arp::canvas::MockData::fillSampleDocument(&rig->document);
    rig->breaker = bindSwitch(&rig->document, arp::symbols::SymbolKindBreaker, 201, 3001);
    rig->disconnector = bindSwitch(&rig->document, arp::symbols::SymbolKindDisconnector, 202, 3002);
}

int activeSignCount(Rig *rig, qint64 EQUIPID) {
    QList<arp::HISSIGNDATA> signs;
    QString error;
    rig->service.signStore()->listActiveSignsForEquip(EQUIPID, &signs, &error);
    return signs.size();
}

QString badgeText(const QList<arp::canvas::SignBadge> &badges) {
    QStringList parts;
    for (int i = 0; i < badges.size(); ++i) {
        parts << arp::canvas::signBadgeLabel(badges.at(i)) +
                     (badges.at(i).blocking ? QStringLiteral("(闭锁)") : QStringLiteral("(提示)"));
    }
    return parts.join(QStringLiteral(" "));
}

/* 挂牌、摘牌对话框与主接线图角标、信息卡。 */
void checkSigns(Rig *rig) {
    SldRig sld;
    buildSld(&sld);
    SldView view;
    view.showDocument(sld.document);
    QObject::connect(&rig->service, &WfService::signsChanged, &view, [rig, &view]() {
        view.setEquipSigns(signInfoByEquip(rig->service.config()));
    });
    view.setEquipSigns(signInfoByEquip(rig->service.config()));
    expect(!sld.breaker.isEmpty() && !sld.disconnector.isEmpty() &&
               view.signBadgesOf(sld.breaker).isEmpty() && view.equipOfElement(sld.breaker) == 201,
           QStringLiteral("主接线图：断路器绑到设备 201，开始时没有角标"));
    QString error;

    // 值班甲挂两块「禁止合闸」、一块「当心触电」：同设备多牌叠加。
    const QPointF at = view.elementPos(sld.breaker);
    const qint64 models[] = {1, 1, 3};
    for (int i = 0; i < 3; ++i) {
        PlaceSignDialog dialog(&rig->service, 201, QStringLiteral("wf-check.pic"), at);
        expect(dialog.modelCount() == 5 && dialog.selectModel(models[i]) && dialog.place(&error) &&
                   dialog.placed().ID > 0,
               QStringLiteral("挂牌第 %1 块：").arg(i + 1) + error + dialog.message());
        if (i == 2) {
            expect(dialog.message().contains(QStringLiteral("现有 3 块")),
                   QStringLiteral("挂牌后写明设备现有几块：") + dialog.message());
        }
    }
    expect(activeSignCount(rig, 201) == 3, QStringLiteral("HISSIGNDATA 里 201 有 3 块在挂牌"));
    QList<arp::DbRow> rows;
    QList<arp::DbParam> params;
    params << arp::DbParam::text(QStringLiteral("wf-check.pic"));
    expect(rig->db.queryRows(QStringLiteral("SELECT \"POINTX\", \"POINTY\" FROM \"SIGNDATA\" "
                                            "WHERE \"PICNAME\" = ? AND \"NOACTIVE\" = 0"),
                             params, &rows, &error) &&
               rows.size() == 3,
           QStringLiteral("挂牌同时按画面名写 SIGNDATA：%1 行 %2").arg(rows.size()).arg(error));
    const QList<arp::canvas::SignBadge> badges = view.signBadgesOf(sld.breaker);
    expect(badges.size() == 2 && badges.at(0).blocking && badges.at(0).count == 2 &&
               arp::canvas::signBadgeLabel(badges.at(0)) == QStringLiteral("禁合×2") &&
               !badges.at(1).blocking &&
               arp::canvas::signBadgeLabel(badges.at(1)) == QStringLiteral("警示"),
           QStringLiteral("多牌角标：闭锁类在前、同类计数：") + badgeText(badges));
    arp::canvas::NodeGraphicsItem *node = view.nodeOf(sld.breaker);
    expect(node != nullptr && node->signTagged() && view.signBadgesOf(sld.disconnector).isEmpty(),
           QStringLiteral("挂了牌的断路器按挂牌画黄底块，别的设备没有角标"));
    {
        // 角标只画一行：最要紧的一块加「+N」；左下角贴着图形本体右上角；屏幕上的字保底 13、
        // 封顶 20 像素。
        arp::canvas::WiringScene *scene =
            qobject_cast<arp::canvas::WiringScene *>(node != nullptr ? node->scene() : nullptr);
        arp::canvas::SignBadgeItem *item =
            scene != nullptr ? scene->signBadgeItem(sld.breaker) : nullptr;
        const QRectF frame = node != nullptr ? node->sceneSymbolRect() : QRectF();
        bool clamped = item != nullptr;
        const qreal scales[] = {0.4, 0.83, 1.0, 6.0};
        for (int s = 0; item != nullptr && s < 4; ++s) {
            item->setViewScale(scales[s]);
            const qreal screen =
                arp::canvas::SignBadgeItem::kFontPixels * item->scale() * scales[s];
            clamped = clamped && screen >= arp::canvas::SignBadgeItem::kMinScreenPixels - 0.01 &&
                      screen <= arp::canvas::SignBadgeItem::kMaxScreenPixels + 0.01;
        }
        expect(item != nullptr && item->label() == QStringLiteral("禁合×2 +1") && clamped &&
                   frame.contains(item->pos()) && item->boundingRect().bottom() <= 1.0 &&
                   item->boundingRect().left() >= -1.0,
               QStringLiteral("角标一行「禁合×2 +1」，贴着本体右上角，屏幕字号 13～20：%1")
                   .arg(item != nullptr ? item->label() : QString()));
    }
    const arp::canvas::ElementInfo info = view.describe(sld.breaker);
    expect(info.signs.size() == 3 && info.signs.at(0).blocking &&
               info.signs.at(0).CREATEPERSON == QStringLiteral("值班甲") &&
               info.signs.at(2).banText.contains(QStringLiteral("仅提示")),
           QStringLiteral("信息卡内容带全部在挂牌：%1 块").arg(info.signs.size()));
    expect(view.showCardFor(sld.breaker, QPoint(10, 10)) &&
               view.cardText().contains(QStringLiteral("挂牌：3 块")) &&
               view.cardText().contains(QStringLiteral("禁止合闸 有人工作")) &&
               view.cardText().contains(QStringLiteral("挂牌人：值班甲")),
           QStringLiteral("信息卡列出牌名、闭锁、挂牌人：") + view.cardText());
    view.hideCard();

    // 值班乙代摘值班甲的牌：没有监护人确认被拒；本人不能监护；值班甲监护通过。
    rig->session.begin(QStringLiteral("值班乙"), arp::ui::Role::Operator);
    {
        RemoveSignDialog dialog(&rig->service, 201);
        expect(dialog.signCount() == 3 && dialog.selectedSign() == 0 &&
                   !dialog.removeButton()->isEnabled() && !dialog.needsSupervisor() &&
                   dialog.confirmText().isEmpty(),
               QStringLiteral("摘牌对话框打开时不自动选行，「摘牌」不能点"));
        expect(dialog.closeButton()->isDefault() && !dialog.removeButton()->isDefault() &&
                   !dialog.removeButton()->autoDefault(),
               QStringLiteral("摘牌对话框的缺省按钮是「关闭」，回车不摘牌"));
        expect(!dialog.removeSelected(&error) && activeSignCount(rig, 201) == 3 &&
                   error.contains(QStringLiteral("先选")),
               QStringLiteral("没选中时不摘：") + error);
        expect(dialog.selectSign(dialog.signIdAt(0)) && dialog.needsSupervisor() &&
                   dialog.needsPassword() && dialog.removeButton()->isEnabled(),
               QStringLiteral("非本人挂的牌要代摘确认"));
        expect(dialog.confirmText().contains(QStringLiteral("禁止合闸 有人工作")) &&
                   dialog.confirmText().contains(QStringLiteral("值班甲 挂于")) &&
                   dialog.confirmText().contains(QStringLiteral("解除禁合闭锁")),
               QStringLiteral("摘牌前的确认写牌名、挂牌人、时间和解除的闭锁：") +
                   dialog.confirmText());
        expect(!dialog.removeSelected(&error) && activeSignCount(rig, 201) == 3 &&
                   dialog.message().contains(QStringLiteral("代摘确认没有通过")),
               QStringLiteral("非本人无监护拒摘：") + dialog.message());
        dialog.people()->fill(rig->directory.password(QStringLiteral("值班乙")),
                              QStringLiteral("值班乙"),
                              rig->directory.password(QStringLiteral("值班乙")));
        expect(!dialog.removeSelected(&error) && activeSignCount(rig, 201) == 3,
               QStringLiteral("本人不能给自己监护：") + error);
        dialog.people()->fill(rig->directory.password(QStringLiteral("值班乙")),
                              QStringLiteral("值班甲"),
                              rig->directory.password(QStringLiteral("值班甲")));
        expect(dialog.removeSelected(&error) && dialog.remaining() == 2 &&
                   activeSignCount(rig, 201) == 2 &&
                   dialog.message().contains(QStringLiteral("还剩 2 块")),
               QStringLiteral("带监护代摘：") + error + dialog.message());
        expect(dialog.selectedSign() == 0 && !dialog.removeButton()->isEnabled(),
               QStringLiteral("摘完一块不自动选下一块"));
    }
    const QList<arp::canvas::SignBadge> after = view.signBadgesOf(sld.breaker);
    expect(after.size() == 2 && arp::canvas::signBadgeLabel(after.at(0)) == QStringLiteral("禁合"),
           QStringLiteral("摘了一块后角标跟着变：") + badgeText(after));

    // 值班甲摘自己的牌：不用监护，逐块摘完。
    rig->session.begin(QStringLiteral("值班甲"), arp::ui::Role::Operator);
    {
        RemoveSignDialog dialog(&rig->service, 201);
        // 第 0 行是闭锁类的「禁止合闸」：本人摘也要再输一遍口令。
        expect(dialog.selectSign(dialog.signIdAt(0)) && !dialog.needsSupervisor() &&
                   dialog.needsPassword() && !dialog.removeSelected(&error) &&
                   activeSignCount(rig, 201) == 2 &&
                   dialog.message().contains(QStringLiteral("摘牌确认没有通过")),
               QStringLiteral("本人摘闭锁类牌不输口令被拒：") + dialog.message());
        dialog.people()->fill(rig->directory.password(QStringLiteral("值班甲")), QString(),
                              QString());
        expect(dialog.removeSelected(&error) && dialog.remaining() == 1,
               QStringLiteral("本人摘闭锁类牌输对口令：") + error + dialog.message());
        // 剩下的「当心触电」是提示类：本人摘不用口令。
        expect(dialog.selectSign(dialog.signIdAt(0)) && !dialog.needsPassword() &&
                   dialog.removeSelected(&error) && dialog.remaining() == 0 &&
                   dialog.signCount() == 0 &&
                   dialog.message().contains(QStringLiteral("已没有在挂牌")),
               QStringLiteral("本人逐块摘牌：") + error + dialog.message());
    }
    expect(view.signBadgesOf(sld.breaker).isEmpty() && node != nullptr && !node->signTagged(),
           QStringLiteral("摘完牌角标和黄底块都去掉"));

    // 作用到间隔、全站的牌：挂之前要确认，角标写「·间」「·站」，全站牌在画面顶部提示。
    {
        PlaceSignDialog dialog(&rig->service, 201, QStringLiteral("wf-check.pic"), at);
        expect(
            dialog.selectModel(1) && dialog.scopeConfirmText().isEmpty() && dialog.selectModel(4) &&
                dialog.scopeConfirmText().contains(QStringLiteral("所属间隔")) &&
                dialog.selectModel(5) && dialog.scopeConfirmText().contains(QStringLiteral("全站")),
            QStringLiteral("间隔、全站牌挂之前确认：") + dialog.scopeConfirmText());
    }
    const qint64 scoped[] = {4, 5};
    for (int i = 0; i < 2; ++i) {
        wf::PlaceSignRequest request;
        request.MODELID = scoped[i];
        request.EQUIPID = 201;
        request.CREATEPERSON = QStringLiteral("值班甲");
        wf::PlaceSignResult result;
        rig->service.signStore()->placeSign(request, &result, &error);
    }
    rig->service.reloadSigns();
    const QList<arp::canvas::SignBadge> scopedBadges = view.signBadgesOf(sld.breaker);
    expect(scopedBadges.size() == 2 &&
               arp::canvas::signBadgeLabel(scopedBadges.at(0)) == QStringLiteral("禁操·间") &&
               arp::canvas::signBadgeLabel(scopedBadges.at(1)) == QStringLiteral("禁操·站") &&
               view.siteSignNoticeText().contains(QStringLiteral("禁止操作 全站检修")),
           QStringLiteral("角标写作用范围、全站牌顶部提示：") + badgeText(scopedBadges) +
               QStringLiteral(" / ") + view.siteSignNoticeText());
    int scopedRemoved = 0;
    int scopedLeft = 0;
    rig->service.signStore()->removeSignsForEquip(201, 0, QStringLiteral("值班甲"), QString(),
                                                  &scopedRemoved, &scopedLeft, &error);
    rig->service.reloadSigns();
    expect(view.siteSignNoticeText().isEmpty() && view.signBadgesOf(sld.breaker).isEmpty(),
           QStringLiteral("摘了全站牌顶部提示收起"));

    // 监视用户不能挂牌。
    rig->session.begin(QStringLiteral("监视丁"), arp::ui::Role::Monitor);
    {
        PlaceSignDialog dialog(&rig->service, 201, QStringLiteral("wf-check.pic"), at);
        dialog.selectModel(1);
        expect(!dialog.place(&error) && error.contains(QStringLiteral("登录")) &&
                   activeSignCount(rig, 201) == 0,
               QStringLiteral("监视用户不能挂牌：") + error);
    }
    rig->session.begin(QStringLiteral("值班甲"), arp::ui::Role::Operator);
}

/* 跑一张票：预演通过后连续执行到完成。 */
bool runTicket(Rig *rig, TicketWindow *window, QString *error) {
    if (!window->rehearse(error) ||
        !waitUntil([window]() { return window->summary().startsWith(QStringLiteral("预演")); })) {
        return false;
    }
    if (!window->summary().startsWith(QStringLiteral("预演通过"))) {
        *error = window->summary();
        return false;
    }
    fillPeople(rig, window->people());
    if (!window->execute(wf::kExecuteModeContinuous, error)) {
        return false;
    }
    return waitUntil(
               [window]() {
                   window->confirmItem();
                   return window->summary().startsWith(QStringLiteral("执行"));
               },
               10000) &&
           window->summary().startsWith(QStringLiteral("执行完成"));
}

/* 操作票的挂牌项、摘牌项：加项、预演、执行后设备上的牌跟着变，主接线图角标同步。 */
void checkSignTickets(Rig *rig) {
    resetLive(rig);
    SldRig sld;
    buildSld(&sld);
    SldView view;
    view.showDocument(sld.document);
    QObject::connect(&rig->service, &WfService::signsChanged, &view, [rig, &view]() {
        view.setEquipSigns(signInfoByEquip(rig->service.config()));
    });
    TicketWindow window(&rig->service);
    window.setSimulationHoldMs(0);
    QString error;
    expect(window.newTicket(QStringLiteral("甲母线刀闸挂警示牌"), &error) > 0 &&
               window.addSignItem(wf::kExecuteTypePlaceSign, 202, 3, &error) &&
               window.ticket().items.size() == 1 &&
               window.ticket().items.at(0).EXECUTETYPE == wf::kExecuteTypePlaceSign &&
               window.ticket().items.at(0).OPERTYPE == 3,
           QStringLiteral("加挂牌项：") + error + itemTerms(window.ticket()));
    expect(!window.addSignItem(wf::kExecuteTypePrompt, 202, 3, &error),
           QStringLiteral("别的类型不能走加挂摘牌项：") + error);
    {
        // 加摘牌项只列设备上实际在挂的牌，「全部在挂牌」放最后、不作缺省。
        const qint64 models[] = {1, 3};
        for (int i = 0; i < 2; ++i) {
            wf::PlaceSignRequest request;
            request.MODELID = models[i];
            request.EQUIPID = 201;
            request.CREATEPERSON = QStringLiteral("值班甲");
            wf::PlaceSignResult result;
            rig->service.signStore()->placeSign(request, &result, &error);
        }
        rig->service.reloadSigns();
        QComboBox models201;
        TicketWindow::fillRemovableSigns(&rig->service, 201, &models201);
        QComboBox models202;
        TicketWindow::fillRemovableSigns(&rig->service, 202, &models202);
        const int last = models201.count() - 1;
        expect(models201.currentIndex() == 0 && models201.currentData().toLongLong() == 1 &&
                   models201.itemText(0).contains(QStringLiteral("值班甲")) &&
                   models201.itemData(last).toLongLong() == 0 &&
                   models201.itemText(last).contains(QStringLiteral("全部在挂牌")) &&
                   models202.count() == 0 && models202.currentIndex() < 0,
               QStringLiteral("摘牌项只列在挂的牌，缺省不是「全部在挂牌」：%1 项，缺省 %2")
                   .arg(models201.count())
                   .arg(models201.currentText()));
        int removed = 0;
        int left = 0;
        rig->service.signStore()->removeSignsForEquip(201, 0, QStringLiteral("值班甲"), QString(),
                                                      &removed, &left, &error);
        rig->service.reloadSigns();
    }
    expect(runTicket(rig, &window, &error) && activeSignCount(rig, 202) == 1,
           QStringLiteral("执行挂牌项后设备挂上牌：") + error + window.summary());
    expect(waitUntil([&view, &sld]() { return view.signBadgesOf(sld.disconnector).size() == 1; }),
           QStringLiteral("票内挂牌后主接线图角标出来：") +
               badgeText(view.signBadgesOf(sld.disconnector)));

    expect(window.newTicket(QStringLiteral("甲母线刀闸摘牌"), &error) > 0 &&
               window.addSignItem(wf::kExecuteTypeRemoveSign, 202, 0, &error) &&
               window.ticket().items.size() == 1 &&
               window.ticket().items.at(0).EXECUTETYPE == wf::kExecuteTypeRemoveSign,
           QStringLiteral("加摘牌项（全部在挂牌）：") + error + itemTerms(window.ticket()));
    expect(runTicket(rig, &window, &error) && activeSignCount(rig, 202) == 0,
           QStringLiteral("执行摘牌项后设备上没有牌了：") + error + window.summary());
    expect(waitUntil([&view, &sld]() { return view.signBadgesOf(sld.disconnector).isEmpty(); }),
           QStringLiteral("票内摘牌后主接线图角标去掉"));
}

/* 审核流：系统参数要求审核时提交、批准、退回；没批准不能执行。 */
void checkReview(Rig *rig) {
    QString error;
    expect(
        rig->db.exec(QStringLiteral("UPDATE \"CFGWFSYSPARAM\" SET \"ISNEEDCHECKAFTERTICKET\" = 1"),
                     &error) &&
            rig->service.load(&rig->db, &error) && rig->service.config().reviewRequired(),
        QStringLiteral("夹具改成要求审核：") + error);
    resetLive(rig);
    TicketWindow window(&rig->service);
    QPushButton *submit = window.findChild<QPushButton *>(QStringLiteral("ticket.submitReview"));
    QPushButton *approveButton = window.findChild<QPushButton *>(QStringLiteral("ticket.approve"));
    QPushButton *reject = window.findChild<QPushButton *>(QStringLiteral("ticket.rejectReview"));
    const qint64 id = window.newTicket(QStringLiteral("审核流"), &error);
    expect(id > 0 && window.addOperation(201, wf::kOperTypeOpen, &error) && submit != nullptr &&
               submit->isEnabled() && !approveButton->isEnabled() && !reject->isEnabled() &&
               window.reviewText().contains(QStringLiteral("本站要求审核")),
           QStringLiteral("要求审核：拟票后只能提交审核：") + error + window.reviewText());
    expect(window.rehearse(&error) && waitUntil([&window]() {
               return window.summary().startsWith(QStringLiteral("预演通过"));
           }) &&
               !window.canExecute(),
           QStringLiteral("要求审核时预演通过也不能执行：") + window.summary());
    const QString self = rig->directory.password(QStringLiteral("值班甲"));
    const QString other = rig->directory.password(QStringLiteral("值班乙"));
    expect(window.submitForReview(&error) &&
               window.ticket().state() == wf::TicketState::PendingReview &&
               approveButton->isEnabled() && reject->isEnabled() && !submit->isEnabled() &&
               window.reviewText().startsWith(QStringLiteral("待审核")),
           QStringLiteral("提交审核：") + error + window.reviewText());
    expect(!window.approve(QStringLiteral("值班甲"), self, &error) &&
               error.contains(QStringLiteral("提交审核的本人")),
           QStringLiteral("审核人不能是提交人：") + error);
    expect(!window.approve(QStringLiteral("值班乙"), QStringLiteral("x"), &error) &&
               error.contains(QStringLiteral("口令")),
           QStringLiteral("审核人口令不对：") + error);
    expect(!window.approve(QStringLiteral("监视丁"),
                           rig->directory.password(QStringLiteral("监视丁")), &error) &&
               error.contains(QStringLiteral("没有审核权限")),
           QStringLiteral("监视用户不能审核：") + error);
    expect(window.approve(QStringLiteral("值班乙"), other, &error) &&
               window.ticket().state() == wf::TicketState::Approved && !window.canExecute() &&
               window.reviewText().contains(QStringLiteral("模拟预演通过后")),
           QStringLiteral("审核批准后还要预演：") + error + window.reviewText());
    expect(window.rejectReview(&error) && window.ticket().state() == wf::TicketState::Draft,
           QStringLiteral("退回修改回到已开票：") + error);
    expect(window.submitForReview(&error) &&
               window.approve(QStringLiteral("值班乙"), other, &error) && window.rehearse(&error) &&
               waitUntil([&window]() {
                   return window.summary().startsWith(QStringLiteral("预演通过"));
               }) &&
               window.ticket().state() == wf::TicketState::ReadyToExecute && window.canExecute(),
           QStringLiteral("批准并预演通过后可以执行：") + error + window.summary());
    expect(window.deleteTicket(&error), QStringLiteral("删掉审核流的票：") + error);
    expect(
        rig->db.exec(QStringLiteral("UPDATE \"CFGWFSYSPARAM\" SET \"ISNEEDCHECKAFTERTICKET\" = 0"),
                     &error) &&
            rig->service.load(&rig->db, &error) && !rig->service.config().reviewRequired(),
        QStringLiteral("夹具改回不要求审核：") + error);
}

QString readUtf8(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

/* 票面：历史票按打印模板排版（缺省模板），导出 HTML、文本，打印到
 * PDF；没执行的票写「开始执行时编号」。 */
void checkPrint(Rig *rig) {
    TicketWindow window(&rig->service);
    QString error;
    qint64 completed = 0;
    const QList<arp::WFHISTORYTICKET> history = window.history();
    for (int i = 0; i < history.size() && completed == 0; ++i) {
        if (history.at(i).WFHISTORYTICKETNAME == QStringLiteral("甲间隔转检修")) {
            completed = history.at(i).ID;
        }
    }
    expect(completed > 0 && window.openTicket(completed), QStringLiteral("打开归档的票"));
    const QString html = window.ticketHtml();
    const QString text = window.ticketText();
    expect(html.contains(QStringLiteral("电气倒闸操作票")) &&
               html.contains(QStringLiteral("拉开甲断路器")) &&
               html.contains(QStringLiteral("T-0")) && html.contains(QStringLiteral("值班甲")),
           QStringLiteral("票面 HTML：标题、票项、带前缀的票号、操作人"));
    expect(text.contains(QStringLiteral("操作人：值班甲")) &&
               text.contains(QStringLiteral("拉开甲断路器")),
           QStringLiteral("票面文本：") + text.left(200));
    QTemporaryDir dir;
    TicketPrintDialog dialog(window.ticket().head.NAME, html, text);
    const QString htmlPath = dir.filePath(QStringLiteral("ticket.html"));
    const QString textPath = dir.filePath(QStringLiteral("ticket.txt"));
    const QString pdfPath = dir.filePath(QStringLiteral("ticket.pdf"));
    expect(dir.isValid() && dialog.exportTo(htmlPath, TicketPrintDialog::Format::Html, &error) &&
               readUtf8(htmlPath) == html &&
               dialog.exportTo(textPath, TicketPrintDialog::Format::Text, &error) &&
               readUtf8(textPath) == text && dialog.message().contains(QStringLiteral("已导出")),
           QStringLiteral("导出 HTML、文本（UTF-8 原样）：") + error);
    expect(dialog.printToPdf(pdfPath, &error) && QFileInfo(pdfPath).size() > 1000,
           QStringLiteral("打印到 PDF：") + error);
    expect(html.contains(QStringLiteral("发令人：")) && html.contains(QStringLiteral("受令人：")) &&
               html.contains(QStringLiteral("发令时间：")) &&
               html.contains(QStringLiteral("备注：")) &&
               !html.contains(QStringLiteral("last-child")),
           QStringLiteral("票面带发令人、受令人、发令时间、备注手填栏"));
    const int previewPages = dialog.previewPageCount();
    expect(previewPages == 1,
           QStringLiteral("真分页预览：一页的票预览也是一页，末页后没有空白页：%1 页")
               .arg(previewPages));
    const qint64 draft = window.newTicket(QStringLiteral("未执行的票"), &error);
    expect(draft > 0 && window.addOperation(201, wf::kOperTypeOpen, &error) &&
               window.ticketText().contains(QStringLiteral("开始执行时编号")),
           QStringLiteral("没执行的票票号写「开始执行时编号」：") + window.ticketText().left(200));
    window.deleteTicket(&error);
}

/* 模拟预演联动主接线图：预演时叠加模拟位置和提示条、不下发遥控；实时刷新照收不画；结束后恢复。 */
void checkSimulation(Rig *rig) {
    resetLive(rig);
    rig->writer->orders.clear();
    SldRig sld;
    buildSld(&sld);
    SldView view;
    view.showDocument(sld.document);
    // 刷新器给过断路器的实时状态（合），隔离刀闸还没有实时状态。
    arp::canvas::DisplayState live;
    live.elementId = sld.breaker;
    live.position = arp::canvas::SwitchPosition::Closed;
    view.applyDisplayState(live);
    TicketWindow window(&rig->service);
    window.setSimulationHoldMs(0);
    QObject::connect(&window, &TicketWindow::rehearsalSimulationStarted, &view,
                     [&view](qint64, const QString &name) { view.beginSimulation(name); });
    QObject::connect(&window, &TicketWindow::rehearsalPositionSimulated, &view,
                     &SldView::setSimulatedPosition);
    QObject::connect(&window, &TicketWindow::rehearsalSimulationFinished, &view,
                     [&view](qint64) { view.endSimulation(); });
    // 第一项推进后看图面：断路器画成分；这时刷新器又来一次实时状态，不能盖掉模拟位置。
    bool breakerOpened = false;
    bool liveHeldBack = false;
    bool noticeShown = false;
    QObject::connect(
        &window, &TicketWindow::rehearsalPositionSimulated, &view, [&](qint64 YXID, bool closed) {
            if (YXID != 3001 || closed) {
                return;
            }
            breakerOpened =
                view.shownStateOf(sld.breaker).position == arp::canvas::SwitchPosition::Open;
            noticeShown = view.simulationNoticeText().contains(
                QStringLiteral("模拟预演态（未下发真实遥控）"));
            arp::canvas::DisplayState again = live;
            again.text = QStringLiteral("实时");
            view.applyDisplayState(again);
            liveHeldBack =
                view.shownStateOf(sld.breaker).position == arp::canvas::SwitchPosition::Open;
        });
    QString error;
    expect(window.newTicket(QStringLiteral("模拟预演联动"), &error) > 0 &&
               window.addOperation(201, wf::kOperTypeOpen, &error) &&
               window.addOperation(202, wf::kOperTypeOpen, &error),
           QStringLiteral("开票：拉开断路器、拉开母线刀闸：") + error);
    expect(window.rehearse(&error) && view.simulating() &&
               view.simulationNoticeText().contains(QStringLiteral("模拟预演联动")),
           QStringLiteral("预演开始主接线图进入模拟预演态：") + view.simulationNoticeText());
    expect(waitUntil([&view]() { return !view.simulating(); }) &&
               window.summary().startsWith(QStringLiteral("预演通过")),
           QStringLiteral("预演结束退出模拟预演态：") + window.summary());
    expect(breakerOpened && noticeShown && liveHeldBack,
           QStringLiteral("预演中断路器画成模拟的分位、顶部提示条、实时刷新不盖模拟位置"));
    expect(view.shownStateOf(sld.breaker).position == arp::canvas::SwitchPosition::Closed &&
               view.shownStateOf(sld.breaker).text == QStringLiteral("实时") &&
               view.shownStateOf(sld.disconnector).elementId.isEmpty() &&
               view.simulationNoticeText().isEmpty(),
           QStringLiteral("结束后按最新实时状态恢复，原来没有状态的回到静态外观"));
    expect(rig->writer->orders.isEmpty(), QStringLiteral("模拟预演不下发遥控"));

    // 预演完留着模拟位置时关窗：马上恢复实时断面。
    window.setSimulationHoldMs(60000);
    window.setAttribute(Qt::WA_DontShowOnScreen, true);
    window.show();
    expect(window.rehearse(&error) && waitUntil([&window]() {
               return window.summary().startsWith(QStringLiteral("预演通过"));
           }) &&
               view.simulating(),
           QStringLiteral("预演完先留着模拟位置：") + error);
    window.hide();
    expect(!view.simulating() && !window.simulating() &&
               view.shownStateOf(sld.breaker).position == arp::canvas::SwitchPosition::Closed,
           QStringLiteral("关窗后主接线图恢复实时断面"));

    // 预演完留着：提示条写结论、倒数；点「恢复实时断面」马上恢复（票窗也结束预演）。
    QObject::connect(&view, &SldView::simulationExitRequested, &window,
                     &TicketWindow::endSimulation);
    QObject::connect(&window, &TicketWindow::rehearsalSimulationHolding, &view,
                     [&view](qint64, int holdMs, const QString &result) {
                         view.setSimulationHold(holdMs, result);
                     });
    expect(window.simulationHoldMs() == 60000, QStringLiteral("保留时长可设"));
    {
        TicketWindow defaults(&rig->service);
        expect(
            defaults.simulationHoldMs() >= 30000,
            QStringLiteral("预演终态缺省至少保留 30 秒：%1 毫秒").arg(defaults.simulationHoldMs()));
    }
    window.show();
    expect(window.rehearse(&error) && waitUntil([&window]() {
               return window.summary().startsWith(QStringLiteral("预演通过"));
           }) &&
               view.simulating() &&
               view.simulationCountdownText().contains(QStringLiteral("预演通过")) &&
               view.simulationCountdownText().contains(QStringLiteral("秒后恢复实时")),
           QStringLiteral("提示条写预演结论和倒计时：") + view.simulationCountdownText());
    view.simulationExitButton()->click();
    expect(!view.simulating() && !window.simulating() &&
               view.shownStateOf(sld.breaker).position == arp::canvas::SwitchPosition::Closed,
           QStringLiteral("点「恢复实时断面」马上恢复"));
    window.setSimulationHoldMs(-1);
    expect(window.rehearse(&error) && waitUntil([&window]() {
               return window.summary().startsWith(QStringLiteral("预演通过"));
           }) &&
               view.simulating() &&
               view.simulationCountdownText().contains(QStringLiteral("保持到手动恢复")),
           QStringLiteral("保留时长设负数时一直留到手动恢复：") + view.simulationCountdownText());
    window.endSimulation();
    expect(!view.simulating() && !window.simulating(), QStringLiteral("票窗结束预演"));
    window.hide();
    window.deleteTicket(&error);
}

/* 连库后带在挂牌的主接线图（用户 2026-11-30 在 Debian 实机上复现：整图缩到左下角 45%）：窗口先以很小
 * 的视口铺一次（挂牌角标那时会被放大），再展开到 1920x1080，构图要同没有挂牌时一样。 */
void checkSignedFit(Rig *rig) {
    SldRig sld;
    buildSld(&sld);
    wf::PlaceSignRequest request;
    request.MODELID = 1;
    request.EQUIPID = 201;
    request.CREATEPERSON = QStringLiteral("值班甲");
    wf::PlaceSignResult result;
    QString error;
    rig->service.signStore()->placeSign(request, &result, &error);
    rig->service.reloadSigns();
    SldView plain;
    SldView signedView;
    SldView *views[] = {&plain, &signedView};
    signedView.setEquipSigns(signInfoByEquip(rig->service.config()));
    for (int i = 0; i < 2; ++i) {
        views[i]->setAttribute(Qt::WA_DontShowOnScreen, true);
        views[i]->showDocument(sld.document);
        if (i == 1) {
            views[i]->setEquipSigns(signInfoByEquip(rig->service.config()));
        }
        views[i]->resize(120, 80);
        views[i]->show();
        QApplication::processEvents();
        views[i]->resize(1920, 1080);
        QApplication::processEvents();
    }
    const QPoint a = plain.viewPosOf(sld.breaker);
    const QPoint b = signedView.viewPosOf(sld.breaker);
    expect(!signedView.signBadgesOf(sld.breaker).isEmpty() && (a - b).manhattanLength() <= 2 &&
               qAbs(plain.zoomFactor() - signedView.zoomFactor()) < 0.01 && a.x() > 100 &&
               a.y() > 100,
           QStringLiteral("带挂牌的主接线图先小后大构图同没挂牌的一样，不缩到一角：(%1,%2) / (%3,%4)")
               .arg(a.x())
               .arg(a.y())
               .arg(b.x())
               .arg(b.y()));
    int removed = 0;
    int remaining = 0;
    rig->service.signStore()->removeSignsForEquip(201, 0, QStringLiteral("值班甲"), QString(),
                                                  &removed, &remaining, &error);
    rig->service.reloadSigns();
}

/* 操作票逻辑审计回归：遥控停止撤销选择防幽灵执行、审核态票项锁定与跨窗口防自审、崩溃遗留执行中票
 * 清理归档、中间插入与字节校验编辑、典型票权限分层、模拟预演挂摘牌角标联动、电脑钥匙界面闭环。 */
void checkAuditRegressions(Rig *rig) {
    resetLive(rig);
    rig->writer->autoRespond = false;
    rig->writer->orders.clear();
    rig->writer->requestIds.clear();
    QString error;

    // 1. P0-1：等待返校期间停止操作票 -> 立即下发 Cancel，且随后迟到的 Select OK 绝不触发幽灵 Execute
    {
        TicketWindow window(&rig->service);
        const qint64 id = window.newTicket(QStringLiteral("停止防幽灵执行"), &error);
        expect(id > 0 && window.addOperation(201, wf::kOperTypeOpen, &error) &&
                   window.rehearse(&error) &&
                   waitUntil([&window]() {
                       return window.summary().startsWith(QStringLiteral("预演通过"));
                   }),
               QStringLiteral("P0-1 准备预演通过的遥控票：") + error);
        window.people()->fill(rig->directory.password(QStringLiteral("值班甲")),
                              QStringLiteral("值班乙"),
                              rig->directory.password(QStringLiteral("值班乙")),
                              QStringLiteral("维护丙"));
        expect(window.execute(wf::kExecuteModeContinuous, &error) &&
                   waitUntil([rig]() { return rig->writer->orders.size() == 1; }),
               QStringLiteral("P0-1 发出第 1 步 Select 请求：") + error);
        const qint64 selectReqId = rig->writer->requestIds.first();
        expect(rig->writer->orders.first().second == controlStepSelect(),
               QStringLiteral("P0-1 首条命令为 Select"));

        // 操作人在等待返校时点击停止
        window.stop();
        expect(waitUntil([&window]() {
                   return window.summary().startsWith(QStringLiteral("执行中止"));
               }),
               QStringLiteral("P0-1 停止后操作票中止归档：") + window.summary());
        expect(rig->writer->orders.size() == 2 &&
                   rig->writer->orders.last().second == controlStepCancel(),
               QStringLiteral("P0-1 停止时自动向前置补发 Cancel 撤销悬空预置"));

        // 模拟迟到的 Select 成功回执：绝不能再发出幽灵 Execute！
        ControlOutcome lateSelectOk;
        lateSelectOk.CTRLSIGNALID = rig->writer->orders.first().first.CTRLSIGNALID;
        lateSelectOk.controlStep = controlStepSelect();
        lateSelectOk.ticketId = id;
        lateSelectOk.ticketItem = 1;
        lateSelectOk.requestId = selectReqId;
        rig->results.push(lateSelectOk);
        for (int spin = 0; spin < 5; ++spin) {
            QApplication::processEvents(QEventLoop::AllEvents, 20);
            QThread::msleep(15);
        }
        int executeCount = 0;
        for (int i = 0; i < rig->writer->orders.size(); ++i) {
            if (rig->writer->orders.at(i).second == controlStepExecute()) {
                ++executeCount;
            }
        }
        expect(executeCount == 0,
               QStringLiteral("P0-1 迟到的 Select 回执被安全丢弃，零幽灵 Execute"));
    }

    // 2. P0-3：待审核/已审核态锁定票项编辑，且关闭窗口重开后仍拦截提交人自审
    {
        expect(rig->db.exec(
                   QStringLiteral("UPDATE \"CFGWFSYSPARAM\" SET \"ISNEEDCHECKAFTERTICKET\" = 1"),
                   &error) &&
                   rig->service.reloadTables(&error),
               QStringLiteral("P0-3 热重载开启审核要求：") + error);
        qint64 reviewId = 0;
        {
            TicketWindow firstWin(&rig->service);
            reviewId = firstWin.newTicket(QStringLiteral("审核锁定与跨窗防自审"), &error);
            expect(reviewId > 0 &&
                       firstWin.addItem(wf::kExecuteTypePrompt, QStringLiteral("步骤一"), 0, 0,
                                        &error) &&
                       firstWin.submitForReview(&error),
                   QStringLiteral("P0-3 在窗口一提交审核：") + error);
            expect(!firstWin.addItem(wf::kExecuteTypePrompt, QStringLiteral("违规偷加"), 0, 0,
                                     &error) &&
                       !firstWin.editItemText(0, QStringLiteral("违规篡改"), &error),
                   QStringLiteral("P0-3 待审核态禁止直接增改票项：") + error);
        }
        // 关闭窗口一后新开窗口二：仍应记住提交人「值班甲」，拦截自审！
        TicketWindow secondWin(&rig->service);
        expect(secondWin.openTicket(reviewId), QStringLiteral("P0-3 窗口二打开待审核票"));
        expect(!secondWin.approve(QStringLiteral("值班甲"),
                                  rig->directory.password(QStringLiteral("值班甲")), &error) &&
                   error.contains(QStringLiteral("提交审核的本人")),
               QStringLiteral("P0-3 重开窗口后依然阻止提交人本人自审：") + error);
        expect(secondWin.approve(QStringLiteral("值班乙"),
                                 rig->directory.password(QStringLiteral("值班乙")), &error) &&
                   !secondWin.removeItem(0, &error),
               QStringLiteral("P0-3 已审核态同样禁止直接删改票项：") + error);
        expect(secondWin.rejectReview(&error) &&
                   secondWin.editItemText(0, QStringLiteral("退回后合法修改"), &error) &&
                   secondWin.deleteTicket(&error),
               QStringLiteral("P0-3 退回修改后恢复编辑并清理：") + error);
        expect(rig->db.exec(
                   QStringLiteral("UPDATE \"CFGWFSYSPARAM\" SET \"ISNEEDCHECKAFTERTICKET\" = 0"),
                   &error) &&
                   rig->service.reloadTables(&error),
               QStringLiteral("P0-3 恢复免审核基线：") + error);
    }

    // 3. P1-1：崩溃遗留的「执行中」孤儿票可通过 abortInterrupted 核对人员后中止并归档
    {
        wf::Ticket orphan;
        orphan.head.TICKETTYPE = wf::kTicketTypeOperation;
        orphan.head.NAME = QStringLiteral("崩溃遗留执行中票");
        arp::WFTICKETITEM it;
        it.ITEMINDEX = 1;
        it.EXECUTETYPE = wf::kExecuteTypePrompt;
        it.OPERTERM = QStringLiteral("未完成现场步骤");
        orphan.items.append(it);
        expect(rig->service.store()->create(&orphan, &error),
               QStringLiteral("P1-1 创建测试票：") + error);
        arp::WFEXECUTETICKET exec;
        exec.ID = orphan.head.ID;
        exec.WFEXECUTETICKETNAME = orphan.head.NAME;
        exec.OPERATOR = QStringLiteral("值班甲");
        exec.SUPERVISOR = QStringLiteral("值班乙");
        exec.STARTTIME = QDateTime::currentDateTime();
        QString disp;
        expect(rig->service.store()->allocateAndBeginExecution(&exec, &disp, &error),
               QStringLiteral("P1-1 模拟进入执行态后进程重启：") + error);

        TicketWindow window(&rig->service);
        QPushButton *stopBtn = window.findChild<QPushButton *>(QStringLiteral("ticket.stop"));
        expect(window.openTicket(orphan.head.ID) && !window.executing() && stopBtn != nullptr &&
                   stopBtn->isEnabled(),
               QStringLiteral("P1-1 打开遗留执行中票时停止按钮可用"));
        window.people()->fill(rig->directory.password(QStringLiteral("值班甲")),
                              QStringLiteral("值班乙"),
                              rig->directory.password(QStringLiteral("值班乙")),
                              QStringLiteral("维护丙"));
        expect(window.abortInterrupted(&error) &&
                   window.ticket().state() == wf::TicketState::Aborted,
               QStringLiteral("P1-1 核对人员后中止遗留执行票并归档到历史票：") + error);
    }

    // 4. P1-5 / P2-1 / P2-2：中间插项、文字修改与 50 字节上限校验、预存票与典型票权限分层
    {
        TicketWindow window(&rig->service);
        const qint64 id = window.newTicket(QStringLiteral("插项编辑与模板权限"), &error);
        expect(id > 0 &&
                   window.addItem(wf::kExecuteTypePrompt, QStringLiteral("首项"), 0, 0, &error) &&
                   window.addItem(wf::kExecuteTypePrompt, QStringLiteral("末项"), 0, 0, &error) &&
                   window.insertItemAt(1, wf::kExecuteTypeManual, QStringLiteral("中间插入项"), 0,
                                       0, &error) &&
                   window.ticket().items.size() == 3 &&
                   window.ticket().items.at(1).OPERTERM == QStringLiteral("中间插入项"),
               QStringLiteral("P2-2 指定位置插入票项：") + error);
        const QString over50 =
            QStringLiteral("这是一段故意超过五十个UTF8字节长度上限的人工操作术语测试文本");
        expect(!window.editItemText(1, over50, &error) && error.contains(QStringLiteral("50")),
               QStringLiteral("P1-5 超过 50 字节时明确报错不静默截断：") + error);
        expect(window.editItemText(1, QStringLiteral("修改后的中间项"), &error) &&
                   window.ticket().items.at(1).OPERTERM == QStringLiteral("修改后的中间项"),
               QStringLiteral("P2-2 修改既有票项内容：") + error);

        qint64 presavedId = 0;
        qint64 typicalId = 0;
        expect(window.saveAsTemplate(wf::kTicketTypePresaved, QStringLiteral("班组预存票"),
                                     &presavedId, &error) &&
                   presavedId > 0,
               QStringLiteral("P2-1 值班员可存为预存票：") + error);
        expect(!window.saveAsTemplate(wf::kTicketTypeTypical, QStringLiteral("越权典型票"),
                                      &typicalId, &error) &&
                   error.contains(QStringLiteral("维护权限")),
               QStringLiteral("P2-1 值班员不能存为典型票：") + error);

        // 切为维护角色创建典型票，再切回值班员核对只读与禁删
        rig->session.begin(QStringLiteral("维护丙"), arp::ui::Role::Maintenance);
        expect(window.saveAsTemplate(wf::kTicketTypeTypical, QStringLiteral("受控典型票"),
                                     &typicalId, &error) &&
                   typicalId > 0,
               QStringLiteral("P2-1 维护角色可存为典型票：") + error);
        rig->session.begin(QStringLiteral("值班甲"), arp::ui::Role::Operator);
        expect(window.openTicket(typicalId) &&
                   !window.editItemText(0, QStringLiteral("值班员改典型票"), &error) &&
                   !window.deleteTicket(&error),
               QStringLiteral("P2-1 值班员对典型票只读不可删改：") + error);
        rig->session.begin(QStringLiteral("维护丙"), arp::ui::Role::Maintenance);
        expect(window.deleteTicket(&error) && window.openTicket(presavedId) &&
                   window.deleteTicket(&error) && window.openTicket(id) &&
                   window.deleteTicket(&error),
               QStringLiteral("P2-1 清理模板与测试票：") + error);
        rig->session.begin(QStringLiteral("值班甲"), arp::ui::Role::Operator);
    }

    // 5. P2-3：模拟预演期间主接线图同步叠加模拟挂牌角标，结束预演后恢复实时无牌态
    {
        SldRig sld;
        buildSld(&sld);
        SldView view;
        view.showDocument(sld.document);
        TicketWindow window(&rig->service);
        window.setSimulationHoldMs(-1);  // 保持到手动结束以便断言预演态角标
        QObject::connect(&window, &TicketWindow::rehearsalSimulationStarted, &view,
                         [&view](qint64, const QString &name) { view.beginSimulation(name); });
        QObject::connect(&window, &TicketWindow::rehearsalSignsSimulated, &view,
                         [rig, &view](const QList<arp::HISSIGNDATA> &signs) {
                             view.setSimulatedEquipSigns(
                                 signInfoByEquip(rig->service.config(), signs));
                         });
        QObject::connect(&window, &TicketWindow::rehearsalSimulationFinished, &view,
                         [&view](qint64) { view.endSimulation(); });
        const qint64 id = window.newTicket(QStringLiteral("模拟预演挂牌角标"), &error);
        expect(id > 0 && window.addSignItem(wf::kExecuteTypePlaceSign, 201, 1, &error) &&
                   window.rehearse(&error) &&
                   waitUntil([&window]() {
                       return window.summary().startsWith(QStringLiteral("预演通过"));
                   }),
               QStringLiteral("P2-3 含挂牌项操作票预演通过：") + error);
        expect(view.simulating() && !view.signBadgesOf(sld.breaker).isEmpty(),
               QStringLiteral("P2-3 模拟预演期间主接线图断路器显示模拟禁合角标"));
        window.endSimulation();
        expect(!view.simulating() && view.signBadgesOf(sld.breaker).isEmpty(),
               QStringLiteral("P2-3 结束模拟预演后主接线图恢复实时无牌状态"));
        window.deleteTicket(&error);
    }

    // 6. P2-5：CFGWFKEYCOMMPARAM 为空时隐藏电脑钥匙按钮，配置后显示并完成传票与回传归档闭环
    {
        TicketWindow defaultWin(&rig->service);
        QAction *sendAct = defaultWin.findChild<QAction *>(QStringLiteral("ticket.sendToKey"));
        QAction *retAct = defaultWin.findChild<QAction *>(QStringLiteral("ticket.returnFromKey"));
        expect(sendAct != nullptr && retAct != nullptr && !sendAct->isVisible() &&
                   !retAct->isVisible(),
               QStringLiteral("P2-5 未配 CFGWFKEYCOMMPARAM 时自动隐藏电脑钥匙动作"));

        expect(rig->db.exec(
                   QStringLiteral("INSERT INTO \"CFGWFKEYCOMMPARAM\" "
                                  "(\"ID\", \"KEYID\", \"HOSTNAME\", \"KEYTYPEID\", "
                                  "\"SERIALPORTNAME\", \"BAUDRATE\", \"STOPBIT\", \"DATABIT\", "
                                  "\"CHECKBIT\") "
                                  "VALUES (1, 1, 'test-ws', 1, 'COM6', 9600, 1, 8, 0)"),
                   &error) &&
                   rig->service.reloadTables(&error),
               QStringLiteral("P2-5 写入 CFGWFKEYCOMMPARAM 并热重载：") + error);

        TicketWindow keyWin(&rig->service);
        QAction *sendVisible = keyWin.findChild<QAction *>(QStringLiteral("ticket.sendToKey"));
        QAction *retVisible = keyWin.findChild<QAction *>(QStringLiteral("ticket.returnFromKey"));
        expect(sendVisible != nullptr && retVisible != nullptr && sendVisible->isVisible() &&
                   retVisible->isVisible(),
               QStringLiteral("P2-5 配有 CFGWFKEYCOMMPARAM 时自动显示电脑钥匙动作"));

        // 用进程内 MemoryByteTransport 模拟电脑钥匙对端
        arp::front::MemoryByteTransport keyPeer;
        keyPeer.open();
        wf::WfFrameStream keyStream;
        wf::KeyTicketPayload receivedTicket;
        QObject::connect(
            &keyPeer, &arp::front::ByteTransport::bytesReceived, &keyPeer,
            [&keyPeer, &keyStream, &receivedTicket](const QByteArray &bytes) {
                const QList<wf::WfRawFrame> frames = keyStream.feed(bytes);
                for (int i = 0; i < frames.size(); ++i) {
                    const wf::WfRawFrame &f = frames.at(i);
                    const wf::KeyFrameType type =
                        static_cast<wf::KeyFrameType>(static_cast<quint8>(f.type));
                    if (type == wf::KeyFrameType::SendTicket &&
                        wf::KeyTransferCodec::decodeSendTicket(f.payload, &receivedTicket)) {
                        keyPeer.write(wf::KeyTransferCodec::encodeCommandAck(
                            wf::KeyFrameType::SendTicket, true, QStringLiteral("钥匙已收票")));
                    } else if (type == wf::KeyFrameType::RequestReturn) {
                        wf::KeyReturnReport rep;
                        rep.ticketId = receivedTicket.ticketId;
                        rep.ticketNo = receivedTicket.ticketNo;
                        rep.completed = true;
                        rep.endTime = QDateTime::currentDateTime();
                        for (int s = 0; s < receivedTicket.steps.size(); ++s) {
                            wf::KeyReturnStep st;
                            st.itemIndex = receivedTicket.steps.at(s).itemIndex;
                            st.succeeded = true;
                            st.operTime = rep.endTime;
                            rep.steps.append(st);
                        }
                        keyPeer.write(wf::KeyTransferCodec::encodeReturnReport(rep));
                    }
                }
            });
        keyWin.setKeyTransportFactory(
            [&keyPeer](const wf::KeyLink &, QObject *parent) -> arp::front::ByteTransport * {
                arp::front::MemoryByteTransport *hostSide =
                    new arp::front::MemoryByteTransport(parent);
                arp::front::MemoryByteTransport::pair(hostSide, &keyPeer);
                return hostSide;
            });

        const qint64 keyTicketId = keyWin.newTicket(QStringLiteral("电脑钥匙闭环测试票"), &error);
        expect(keyTicketId > 0 &&
                   keyWin.addItem(wf::kExecuteTypeManual, QStringLiteral("现场解锁拉开手工刀闸"), 0,
                                  0, &error) &&
                   keyWin.rehearse(&error) &&
                   waitUntil([&keyWin]() {
                       return keyWin.summary().startsWith(QStringLiteral("预演通过"));
                   }),
               QStringLiteral("P2-5 电脑钥匙测试票预演通过：") + error);
        keyWin.people()->fill(rig->directory.password(QStringLiteral("值班甲")),
                              QStringLiteral("值班乙"),
                              rig->directory.password(QStringLiteral("值班乙")),
                              QStringLiteral("维护丙"));
        expect(keyWin.sendTicketToKey(&error) &&
                   keyWin.ticket().state() == wf::TicketState::Executing &&
                   receivedTicket.ticketId == keyTicketId && receivedTicket.ticketNo > 0,
               QStringLiteral("P2-5 传票至电脑钥匙并进入执行中状态：") + error);
        expect(keyWin.returnTicketFromKey(&error) &&
                   keyWin.ticket().state() == wf::TicketState::Completed,
               QStringLiteral("P2-5 钥匙回传并事务归档至已完成历史票：") + error);

        rig->db.exec(QStringLiteral("DELETE FROM \"CFGWFKEYCOMMPARAM\""), &error);
        rig->service.reloadTables(&error);
    }
}

/* UI-10：会话注销、超时或降权为非操作员时，遥控确认对话框与操作票窗口必须阻断继续选择/执行并撤销在途 SBO。 */
void checkSessionControlSecurity(Rig *rig) {
    resetLive(rig);
    rig->session.begin(QStringLiteral("值班甲"), arp::ui::Role::Operator);
    QString error;

    // 1. 遥控对话框到达 Selected 后会话注销：execute() 拒绝下发执行并主动发送 Cancel 撤销 SBO
    {
        rig->writer->orders.clear();
        rig->writer->requestIds.clear();
        ControlDialog dialog(&rig->service, breaker());
        dialog.people()->fill(rig->directory.password(QStringLiteral("值班甲")),
                              QStringLiteral("值班乙"),
                              rig->directory.password(QStringLiteral("值班乙")));
        expect(dialog.select(&error) &&
                   waitUntil([&dialog]() { return dialog.stage() == ControlDialog::Stage::Selecting; }),
               QStringLiteral("UI-10 预置进入 Selecting：") + error);
        ControlOutcome sel;
        sel.CTRLSIGNALID = 4001;
        sel.controlStep = controlStepSelect();
        sel.requestId = rig->writer->requestIds.at(0);
        sel.resultCode = 0;
        rig->results.push(sel);
        expect(waitUntil([&dialog]() { return dialog.stage() == ControlDialog::Stage::Selected; }),
               QStringLiteral("UI-10 预置进入 Selected"));

        rig->session.end();
        expect(!dialog.canExecute(), QStringLiteral("UI-10 注销后 canExecute 为假"));
        expect(!dialog.execute(&error) && error.contains(QStringLiteral("登录")),
               QStringLiteral("UI-10 注销后 execute 被拒：") + error);
        bool sawExecute = false;
        bool sawCancel = false;
        for (int i = 0; i < rig->writer->orders.size(); ++i) {
            if (rig->writer->orders.at(i).second == controlStepExecute()) {
                sawExecute = true;
            }
            if (rig->writer->orders.at(i).second == controlStepCancel()) {
                sawCancel = true;
            }
        }
        expect(!sawExecute && sawCancel && dialog.stage() == ControlDialog::Stage::Ready,
               QStringLiteral("UI-10 注销后绝不下发 Execute 并撤销在途选择"));
    }

    // 2. Ready 态降权为监视角色：canSelect 为假，select() 拒绝且不下发
    rig->session.begin(QStringLiteral("值班甲"), arp::ui::Role::Operator);
    {
        rig->writer->orders.clear();
        rig->writer->requestIds.clear();
        ControlDialog dialog(&rig->service, breaker());
        dialog.people()->fill(rig->directory.password(QStringLiteral("值班甲")),
                              QStringLiteral("值班乙"),
                              rig->directory.password(QStringLiteral("值班乙")));
        rig->session.begin(QStringLiteral("监视丁"), arp::ui::Role::Monitor);
        expect(!dialog.canSelect() && !dialog.select(&error) && rig->writer->orders.isEmpty(),
               QStringLiteral("UI-10 降权为监视后禁止选择且 0 发令：") + error);
    }

    // 3. Selected 态降权为监视角色：execute() 拒绝下发执行并撤销 SBO
    rig->session.begin(QStringLiteral("值班甲"), arp::ui::Role::Operator);
    {
        rig->writer->orders.clear();
        rig->writer->requestIds.clear();
        ControlDialog dialog(&rig->service, breaker());
        dialog.people()->fill(rig->directory.password(QStringLiteral("值班甲")),
                              QStringLiteral("值班乙"),
                              rig->directory.password(QStringLiteral("值班乙")));
        expect(dialog.select(&error) &&
                   waitUntil([&dialog]() { return dialog.stage() == ControlDialog::Stage::Selecting; }),
               QStringLiteral("UI-10 降权用例进入 Selecting：") + error);
        ControlOutcome sel;
        sel.CTRLSIGNALID = 4001;
        sel.controlStep = controlStepSelect();
        sel.requestId = rig->writer->requestIds.at(0);
        sel.resultCode = 0;
        rig->results.push(sel);
        expect(waitUntil([&dialog]() { return dialog.stage() == ControlDialog::Stage::Selected; }),
               QStringLiteral("UI-10 降权用例进入 Selected"));

        rig->session.begin(QStringLiteral("监视丁"), arp::ui::Role::Monitor);
        expect(!dialog.canExecute() && !dialog.execute(&error),
               QStringLiteral("UI-10 降权为监视后 execute 被拒：") + error);
        bool sawExecute = false;
        bool sawCancel = false;
        for (int i = 0; i < rig->writer->orders.size(); ++i) {
            if (rig->writer->orders.at(i).second == controlStepExecute()) {
                sawExecute = true;
            }
            if (rig->writer->orders.at(i).second == controlStepCancel()) {
                sawCancel = true;
            }
        }
        expect(!sawExecute && sawCancel,
               QStringLiteral("UI-10 降权为监视后不发 Execute 并撤销在途选择"));
    }

    // 4. Selecting 态收到 abortForSessionChange：不弹阻断确认窗，立即关闭并发送 Cancel
    rig->session.begin(QStringLiteral("值班甲"), arp::ui::Role::Operator);
    {
        rig->writer->orders.clear();
        rig->writer->requestIds.clear();
        ControlDialog dialog(&rig->service, breaker());
        dialog.setAttribute(Qt::WA_DontShowOnScreen, true);
        dialog.show();
        QApplication::processEvents();
        dialog.people()->fill(rig->directory.password(QStringLiteral("值班甲")),
                              QStringLiteral("值班乙"),
                              rig->directory.password(QStringLiteral("值班乙")));
        expect(dialog.select(&error) &&
                   waitUntil([&dialog]() { return dialog.stage() == ControlDialog::Stage::Selecting; }),
               QStringLiteral("UI-10 强制中止用例进入 Selecting：") + error);

        rig->session.end();
        dialog.abortForSessionChange(QStringLiteral("会话超时"));
        QApplication::processEvents();
        bool sawCancel = false;
        for (int i = 0; i < rig->writer->orders.size(); ++i) {
            if (rig->writer->orders.at(i).second == controlStepCancel()) {
                sawCancel = true;
            }
        }
        expect(!dialog.isVisible() && dialog.result() == QDialog::Rejected && sawCancel,
               QStringLiteral("UI-10 Selecting 态 abortForSessionChange 立即关窗并发送 Cancel"));
    }

    // 5. 操作票逐项执行中会话注销：proceed / confirmItem 被拦，abortForSessionChange 立即中止执行
    rig->session.begin(QStringLiteral("值班甲"), arp::ui::Role::Operator);
    {
        rig->writer->orders.clear();
        rig->writer->requestIds.clear();
        TicketWindow window(&rig->service);
        const qint64 id = window.newTicket(QStringLiteral("UI-10 会话注销拦截票"), &error);
        expect(id > 0 &&
                   window.addItem(wf::kExecuteTypePrompt, QStringLiteral("确认现场安全措施"), 0, 0,
                                  &error) &&
                   window.addOperation(201, wf::kOperTypeOpen, &error) && window.rehearse(&error) &&
                   waitUntil([&window]() {
                       return window.summary().startsWith(QStringLiteral("预演通过"));
                   }),
               QStringLiteral("UI-10 操作票预演通过：") + error);
        window.people()->fill(rig->directory.password(QStringLiteral("值班甲")),
                              QStringLiteral("值班乙"),
                              rig->directory.password(QStringLiteral("值班乙")));
        expect(window.execute(wf::kExecuteModeStep, &error) && window.executing(),
               QStringLiteral("UI-10 操作票进入逐项执行：") + error);

        rig->session.end();
        window.proceed();
        window.confirmItem();
        QApplication::processEvents();
        expect(window.executing() && rig->writer->orders.isEmpty(),
               QStringLiteral("UI-10 注销后操作票 proceed/confirmItem 被阻断且不发令"));

        window.abortForSessionChange(QStringLiteral("会话已退出"));
        expect(waitUntil([&window]() { return !window.executing(); }),
               QStringLiteral("UI-10 abortForSessionChange 中止在途操作票执行"));
    }

    rig->session.begin(QStringLiteral("值班甲"), arp::ui::Role::Operator);
    resetLive(rig);
}

/* UI-12 回归：WfService::setDatabase(nullptr / newDb) 遇到 m_runner->busy() 时，必须先安全中止
 * 在途执行/预演并撤销未完成 SBO 选择，再完成解绑/切库，绝不静默跳过保留悬空 Database*。 */
void checkBusyDatabaseDetach(const QStringList &positional, Rig *rig) {
    QTemporaryDir dir1;
    QTemporaryDir dir2;
    QString error;
    expect(dir1.isValid() && dir2.isValid(), QStringLiteral("UI-12 建临时目录"));
    if (!dir1.isValid() || !dir2.isValid()) {
        return;
    }

    // 1. 执行中（WaitControl 阶段已发 Select）调用 setDatabase(nullptr)：必须中止执行、补发 Cancel、
    //    清空 store/signStore/runner，并在释放旧 Database 对象后继续操作不崩溃。
    {
        std::unique_ptr<arp::db::Database> db1(new arp::db::Database());
        expect(buildDatabase(positional, dir1.path(), db1.get(), &error),
               QStringLiteral("UI-12 建临时库 1：") + error);
        if (!db1->isOpen()) {
            return;
        }
        wf::SimulatedStateView live;
        live.setDigital(3001, 1.0);
        live.setDigital(3002, 1.0);
        live.setDigital(3003, 0.0);
        live.setDigital(3004, 1.0);
        MemoryResultSource results;
        WfService svc;
        RecordingWriter writer(&results, &live, &svc.config());
        expect(svc.load(db1.get(), &error), QStringLiteral("UI-12 装载五防库 1：") + error);
        svc.setLiveView(&live);
        svc.setWriter(&writer);
        svc.setResults(&results);
        svc.setPeople(&rig->session, &rig->directory);

        int runnerChangedCount = 0;
        QObject::connect(&svc, &WfService::runnerChanged, &svc,
                         [&runnerChangedCount]() { ++runnerChangedCount; });

        TicketWindow win(&svc);
        const qint64 ticketId = win.newTicket(QStringLiteral("UI-12 执行中解绑测试票"), &error);
        expect(ticketId > 0 && win.addOperation(201, wf::kOperTypeOpen, &error) &&
                   win.rehearse(&error) &&
                   waitUntil([&win]() { return win.summary().startsWith(QStringLiteral("预演通过")); }),
               QStringLiteral("UI-12 准备待执行操作票：") + error);
        win.people()->fill(rig->directory.password(QStringLiteral("值班甲")),
                           QStringLiteral("值班乙"),
                           rig->directory.password(QStringLiteral("值班乙")));
        expect(win.execute(wf::kExecuteModeContinuous, &error) &&
                   waitUntil([&writer]() { return writer.orders.size() >= 1; }) &&
                   svc.runner() != nullptr && svc.runner()->busy(),
               QStringLiteral("UI-12 操作票进入在途遥控选择阶段：") + error);

        runnerChangedCount = 0;
        svc.setDatabase(nullptr);
        QApplication::processEvents();

        bool sawCancel = false;
        for (int i = 0; i < writer.orders.size(); ++i) {
            if (writer.orders.at(i).second == controlStepCancel()) {
                sawCancel = true;
            }
        }
        wf::Ticket archived;
        wf::TicketStore checkStore(db1.get());
        const bool loadedArchived = checkStore.load(ticketId, &archived, &error);
        expect(runnerChangedCount == 1 && svc.runner() == nullptr && svc.store() == nullptr &&
                   svc.signStore() == nullptr && !win.executing() && sawCancel && loadedArchived &&
                   archived.state() == wf::TicketState::Aborted,
               QStringLiteral("UI-12 执行中 setDatabase(nullptr) 中止票、撤销选择并完全解绑"));

        // 立即销毁底层数据库对象，后续调用绝不能触发 UAF。
        db1->close();
        db1.reset();
        expect(!svc.reloadTables(&error) && !svc.refreshActiveSigns(&error) &&
                   !svc.reloadSigns(&error),
               QStringLiteral("UI-12 旧库销毁后 WfService 安全返回不可用"));
        win.refreshLists();
    }

    // 2. 预演中（Rehearsing）直接切换至新库 setDatabase(dbB)：必须中止旧库预演、切到新库，
    //    随后释放旧库并继续在新库创建操作票不触发 UAF。
    {
        QTemporaryDir dirA;
        expect(dirA.isValid(), QStringLiteral("UI-12 建临时目录 A"));
        std::unique_ptr<arp::db::Database> dbA(new arp::db::Database());
        std::unique_ptr<arp::db::Database> dbB(new arp::db::Database());
        expect(buildDatabase(positional, dirA.path(), dbA.get(), &error) &&
                   buildDatabase(positional, dir2.path(), dbB.get(), &error),
               QStringLiteral("UI-12 建切换测试库 A/B：") + error);
        if (!dbA->isOpen() || !dbB->isOpen()) {
            return;
        }
        wf::SimulatedStateView live;
        live.setDigital(3001, 1.0);
        live.setDigital(3002, 1.0);
        live.setDigital(3003, 0.0);
        live.setDigital(3004, 1.0);
        MemoryResultSource results;
        WfService svc;
        RecordingWriter writer(&results, &live, &svc.config());
        expect(svc.load(dbA.get(), &error), QStringLiteral("UI-12 装载五防库 A：") + error);
        svc.setLiveView(&live);
        svc.setWriter(&writer);
        svc.setResults(&results);
        svc.setPeople(&rig->session, &rig->directory);

        wf::Ticket draft;
        draft.head.NAME = QStringLiteral("UI-12 预演中切库测试票");
        draft.head.TICKETTYPE = wf::kTicketTypeOperation;
        arp::WFTICKETITEM item;
        item.ITEMINDEX = 1;
        item.EXECUTETYPE = wf::kExecuteTypeControl;
        item.YXID = 3001;
        item.OPERTYPE = wf::kOperTypeOpen;
        item.OPERTERM = QStringLiteral("拉开 101 断路器");
        draft.items.append(item);
        expect(svc.store()->create(&draft, &error) && draft.head.ID > 0 &&
                   svc.runner()->rehearse(draft.head.ID, &error) && svc.runner()->busy(),
               QStringLiteral("UI-12 操作票进入预演 busy 状态：") + error);

        bool rehearsalAborted = false;
        QObject::connect(svc.runner(), &wf::TicketRunner::rehearsalFinished, &svc,
                         [&rehearsalAborted](qint64, bool passed, qint64, const QString &) {
                             rehearsalAborted = !passed;
                         });
        int runnerChangedCount = 0;
        QObject::connect(&svc, &WfService::runnerChanged, &svc,
                         [&runnerChangedCount]() { ++runnerChangedCount; });

        svc.setDatabase(dbB.get());
        dbA->close();
        dbA.reset();
        QApplication::processEvents();

        wf::Ticket secondDraft = draft;
        secondDraft.head.ID = 0;
        secondDraft.head.NAME = QStringLiteral("UI-12 新库建票验证");
        expect(rehearsalAborted && runnerChangedCount == 1 && svc.runner() != nullptr &&
                   !svc.runner()->busy() && svc.store() != nullptr &&
                   svc.store()->create(&secondDraft, &error) && secondDraft.head.ID > 0,
               QStringLiteral("UI-12 预演中切库中止旧预演、释放旧库并在新库正常工作：") + error);
        svc.setDatabase(nullptr);
        dbB->close();
        dbB.reset();
    }
}

/* 截图：主接线图上叠加的挂牌角标与模拟预演提示条，挂牌、代摘牌对话框。用完摘掉挂的牌。 */
bool snapSigns(Rig *rig, const QString &dir) {
    SldRig sld;
    buildSld(&sld);
    const qint64 models[] = {1, 1, 3, 2};
    const qint64 equips[] = {201, 201, 201, 202};
    for (int i = 0; i < 4; ++i) {
        wf::PlaceSignRequest request;
        request.MODELID = models[i];
        request.EQUIPID = equips[i];
        request.CREATEPERSON = QStringLiteral("值班甲");
        wf::PlaceSignResult result;
        QString error;
        rig->service.signStore()->placeSign(request, &result, &error);
    }
    rig->service.reloadSigns();
    SldView view;
    view.setAttribute(Qt::WA_DontShowOnScreen, true);
    view.resize(1600, 900);
    view.showDocument(sld.document);
    view.setEquipSigns(signInfoByEquip(rig->service.config()));
    view.show();
    QApplication::processEvents();
    view.showWholeDiagram();
    QApplication::processEvents();
    bool ok = view.grab().save(QDir(dir).filePath(QStringLiteral("sld-signs.png")));
    view.zoomAt(view.viewPosOf(sld.breaker), 6.0);
    QApplication::processEvents();
    ok = view.grab().save(QDir(dir).filePath(QStringLiteral("sld-signs-zoom.png"))) && ok;
    view.beginSimulation(QStringLiteral("甲间隔转检修"));
    view.setSimulatedPosition(3001, false);
    QApplication::processEvents();
    ok = view.grab().save(QDir(dir).filePath(QStringLiteral("sld-simulation.png"))) && ok;
    view.endSimulation();
    view.hide();
    PlaceSignDialog place(&rig->service, 201, QString(), QPointF());
    place.setAttribute(Qt::WA_DontShowOnScreen, true);
    place.show();
    QApplication::processEvents();
    ok = place.grab().save(QDir(dir).filePath(QStringLiteral("sign-place.png"))) && ok;
    place.hide();
    rig->session.begin(QStringLiteral("值班乙"), arp::ui::Role::Operator);
    {
        RemoveSignDialog remove(&rig->service, 201);
        remove.setAttribute(Qt::WA_DontShowOnScreen, true);
        remove.show();
        QApplication::processEvents();
        ok = remove.grab().save(QDir(dir).filePath(QStringLiteral("sign-remove.png"))) && ok;
    }
    rig->session.begin(QStringLiteral("值班甲"), arp::ui::Role::Operator);
    int removed = 0;
    int remaining = 0;
    QString error;
    rig->service.signStore()->removeSignsForEquip(201, 0, QStringLiteral("值班甲"), QString(),
                                                  &removed, &remaining, &error);
    rig->service.signStore()->removeSignsForEquip(202, 0, QStringLiteral("值班甲"), QString(),
                                                  &removed, &remaining, &error);
    rig->service.reloadSigns();
    return ok;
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
    // 登录窗口（任务栏「未登录」点开的那个）：两组的行对齐、时长两行四列。
    arp::ui::LoginDialog login;
    login.setAttribute(Qt::WA_DontShowOnScreen, true);
    login.setUsers(rig->directory.users());
    login.show();
    QApplication::processEvents();
    ok = login.grab().save(QDir(dir).filePath(QStringLiteral("login.png"))) && ok;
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
    checkSigns(&rig);
    checkSignTickets(&rig);
    checkReview(&rig);
    checkPrint(&rig);
    checkSimulation(&rig);
    checkSignedFit(&rig);
    checkAuditRegressions(&rig);
    checkSessionControlSecurity(&rig);
    checkBusyDatabaseDetach(positional, &rig);
    if (!snapDir.isEmpty()) {
        QDir().mkpath(snapDir);
        expect(snap(&rig, snapDir) && snapSigns(&rig, snapDir),
               QStringLiteral("存截图到 ") + snapDir);
    }

    out() << kProgram << QStringLiteral(": %1 项通过，%2 项失败\n").arg(g_passes).arg(g_failures);
    return g_failures == 0 ? 0 : 1;
}
