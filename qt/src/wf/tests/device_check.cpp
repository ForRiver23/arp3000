/*
 * arp_wf_device_check：独立五防装置自检（ctest wf_device）。
 *
 * 用法：arp_wf_device_check <arp_db_sqlite 驱动> <01_schema.sql> <wf_fixture.sql>
 *       arp_wf_device_check --help | --version
 *
 * 模拟五防机（报文格式模拟专用）经 TCP 接在本机回环上，监听端口为 0，由系统分配，每次运行不同；
 * 结束时关闭。核对：
 *  - 没连上时不通过（五防不可用）；
 *  - 允许；禁止（原因编码按 CFGWFRULEWARNINGTYPE 找提示，找不到用装置的文字，都没有用缺省）；
 *  - 不应答：到应答时间判超时，不通过；
 *  - 断线：等应答时五防机断开，在等的和排队的请求都不通过；断开后再请求立即不通过；
 *    五防机恢复后重连可用；
 *  - 一问一答：连发两个请求按顺序应答；预演标志、五防设备编号（含中文、空格）原样送到五防机；
 *  - 经内存传输（代替串口）允许、禁止；
 *  - 五防入口在独立装置方式下：闭锁投入时超时、没连上 WFINVALIDYK 为 0 的遥控不允许下发、为 1 的
 *    按设置允许，五防机禁止时不允许；闭锁退出时没连上、禁止都照实给结果，仍允许下发；
 *  - 链路参数：SYSINFOTABLE 串口、WFHOSTCFG 网口与串口、参数有误时的报错、按约定选链路、建传输。
 * 返回 0 表示全部通过。
 */

#include "check_support.h"

#include "arp/wf/device_checker.h"
#include "arp/wf/device_link.h"
#include "arp/wf/gate.h"
#include "arp/wf/simulated_device_driver.h"
#include "arp/wf/simulated_host.h"
#include "arp/wf/state_view.h"
#include "arp/wf/wf_config.h"
#include "arp/wf/wf_convention.h"

#include "arp/db/database.h"
#include "arp/front/memory_byte_transport.h"
#include "arp/front/serial_transport.h"
#include "arp/front/tcp_client_transport.h"
#include "arp/front/tcp_server_transport.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QHostAddress>
#include <QList>
#include <QPointer>
#include <QStringList>
#include <QTemporaryDir>

#include <cstdio>
#include <memory>

namespace arp {
namespace wf {
namespace {

const char kProgram[] = "arp_wf_device_check";
const char kSummary[] =
    "模拟五防机经本机 TCP（端口由系统分配）与内存传输，"
    "核对独立五防装置的允许、禁止、超时、断线与链路参数。";

const int kAnswerTimeoutMs = 300;
const int kWaitMs = 5000;

OperationRequest operation(qint64 EQUIPID, qint64 CTRLSIGNALID, qint64 OPERTYPE) {
    OperationRequest request;
    request.EQUIPID = EQUIPID;
    request.CTRLSIGNALID = CTRLSIGNALID;
    request.OPERTYPE = OPERTYPE;
    return request;
}

// 收一次回调的结果。
struct Answer {
    bool called = false;
    CheckResult result;
};

Checker::Callback collect(Answer *answer) {
    return [answer](const CheckResult &result) {
        answer->called = true;
        answer->result = result;
    };
}

CheckResult checkAndWait(Checker *checker, const OperationRequest &request, bool *called) {
    SimulatedStateView unused;
    Answer answer;
    checker->check(request, unused, collect(&answer));
    *called = test::waitUntil([&answer]() { return answer.called; }, kWaitMs);
    return answer.result;
}

void checkTcp(test::Checks &checks, const WfConfig &config) {
    checks.section(QStringLiteral("模拟五防机：TCP"));
    front::TcpServerTransport *listener = new front::TcpServerTransport();
    listener->setListenPort(0);
    SimulatedHost host(listener);
    host.start();
    const int port = listener->listenPort();
    if (!checks.expect(port > 0, QStringLiteral("模拟五防机监听（端口由系统分配）"))) {
        return;
    }
    DeviceLink link;
    link.kind = DeviceLink::Kind::Network;
    link.addressA = QHostAddress(QHostAddress::LocalHost).toString();
    link.port = port;
    front::ByteTransport *transport = createDeviceTransport(link, nullptr);
    front::TcpClientTransport *tcp = qobject_cast<front::TcpClientTransport *>(transport);
    checks.expect(tcp != nullptr, QStringLiteral("网口链路建的是 TCP 客户端"));
    if (tcp != nullptr) {
        tcp->setReconnectIntervalMs(100);
        tcp->setConnectTimeoutMs(2000);
    }
    SimulatedDeviceDriver driver(transport);
    DeviceChecker checker(&config, &driver);
    checker.setAnswerTimeoutMs(kAnswerTimeoutMs);
    bool called = false;

    CheckResult r = checkAndWait(&checker, operation(102, 2002, kOperTypeClose), &called);
    checks.expect(called && !r.allowed && r.wfResult == WfResultUnavailable &&
                      r.source == CheckSource::Disconnected,
                  QStringLiteral("没连上时不通过：") + r.message);

    driver.start();
    checks.expect(test::waitUntil([&driver]() { return driver.isConnected(); }, kWaitMs),
                  QStringLiteral("连上模拟五防机"));

    r = checkAndWait(&checker, operation(102, 2002, kOperTypeClose), &called);
    checks.expect(
        called && r.allowed && r.wfResult == WfResultPassed && r.source == CheckSource::Device,
        QStringLiteral("五防机允许：") + r.message);
    const DeviceRequest seen = host.lastRequest();
    checks.expect(seen.EQUIPID == 102 && seen.YXID == 1002 && seen.CTRLSIGNALID == 2002 &&
                      seen.OPERTYPE == kOperTypeClose && !seen.rehearsal &&
                      seen.WFEQUIPSN == QStringLiteral("QS102"),
                  QStringLiteral("请求带设备、状态遥信、遥控、操作、五防编号"));

    host.setBehaviorFor(102, SimulatedHost::Behavior::Deny, 21, QStringLiteral("装置的文字"));
    r = checkAndWait(&checker, operation(102, 2002, kOperTypeClose), &called);
    checks.expect(called && !r.allowed && r.wfResult == WfResultRejected &&
                      r.source == CheckSource::Device && r.WARNINGCODE == 21 &&
                      r.WARNINGTYPEID == 1,
                  QStringLiteral("五防机禁止，带原因编码"));
    checks.expectText(r.message, QStringLiteral("该设备已被五防闭锁"),
                      QStringLiteral("原因编码按提示表找提示"));
    host.setBehaviorFor(102, SimulatedHost::Behavior::Deny, 99, QStringLiteral("装置的文字"));
    r = checkAndWait(&checker, operation(102, 2002, kOperTypeClose), &called);
    checks.expectText(r.message, QStringLiteral("装置的文字"),
                      QStringLiteral("提示表里没有的编码用装置的文字"));
    host.setBehaviorFor(102, SimulatedHost::Behavior::Deny, 0, QString());
    r = checkAndWait(&checker, operation(102, 2002, kOperTypeClose), &called);
    checks.expectText(r.message, QStringLiteral("五防装置禁止该操作"),
                      QStringLiteral("没有编码也没有文字用缺省提示"));
    r = checkAndWait(&checker, operation(103, 2003, kOperTypeClose), &called);
    checks.expect(r.allowed, QStringLiteral("按设备设的行为不影响别的设备"));
    host.clearBehaviors();

    OperationRequest rehearsal = operation(104, 2004, kOperTypeOpen);
    rehearsal.rehearsal = true;
    r = checkAndWait(&checker, rehearsal, &called);
    checks.expect(r.allowed && host.lastRequest().rehearsal, QStringLiteral("预演标志送到五防机"));

    SimulatedStateView unused;
    Answer first;
    Answer second;
    const int before = host.requestCount();
    checker.check(operation(102, 2002, kOperTypeClose), unused, collect(&first));
    checker.check(operation(103, 2003, kOperTypeOpen), unused, collect(&second));
    checks.expect(test::waitUntil([&]() { return first.called && second.called; }, kWaitMs) &&
                      first.result.allowed && second.result.allowed &&
                      host.requestCount() == before + 2,
                  QStringLiteral("连发两个请求一问一答，都有应答"));

    host.setBehavior(SimulatedHost::Behavior::Silent);
    QElapsedTimer timer;
    timer.start();
    r = checkAndWait(&checker, operation(102, 2002, kOperTypeClose), &called);
    checks.expect(called && !r.allowed && r.wfResult == WfResultUnavailable &&
                      r.source == CheckSource::Timeout && timer.elapsed() >= kAnswerTimeoutMs - 50,
                  QStringLiteral("五防机不应答：超时，不通过：") + r.message);

    host.setBehavior(SimulatedHost::Behavior::Drop);
    first = Answer();
    second = Answer();
    checker.check(operation(102, 2002, kOperTypeClose), unused, collect(&first));
    checker.check(operation(103, 2003, kOperTypeClose), unused, collect(&second));
    checks.expect(test::waitUntil([&]() { return first.called && second.called; }, kWaitMs),
                  QStringLiteral("断线时在等的和排队的请求都有结果"));
    checks.expect(!first.result.allowed && first.result.source == CheckSource::Disconnected &&
                      first.result.wfResult == WfResultUnavailable && !second.result.allowed &&
                      second.result.source == CheckSource::Disconnected,
                  QStringLiteral("五防机断开：不通过：") + first.result.message);
    r = checkAndWait(&checker, operation(102, 2002, kOperTypeClose), &called);
    checks.expect(called && !r.allowed && r.source == CheckSource::Disconnected,
                  QStringLiteral("断开后再请求立即不通过：") + r.message);

    host.setBehavior(SimulatedHost::Behavior::Allow);
    host.start();
    checks.expect(test::waitUntil([&driver]() { return driver.isConnected(); }, kWaitMs),
                  QStringLiteral("模拟五防机恢复后重连"));
    r = checkAndWait(&checker, operation(102, 2002, kOperTypeClose), &called);
    checks.expect(r.allowed, QStringLiteral("重连后允许：") + r.message);

    driver.stop();
    host.stop();
}

void checkMemory(test::Checks &checks, const WfTables &tables) {
    checks.section(QStringLiteral("模拟五防机：内存传输（代替串口）"));
    WfTables copy = tables;
    for (arp::CFGEQUIP &equip : copy.equips) {
        if (equip.EQUIPID == 103) {
            equip.WFEQUIPSN = QStringLiteral("测试 线路-刀闸");
        }
    }
    const WfConfig config(copy);
    front::MemoryByteTransport *hostSide = new front::MemoryByteTransport();
    front::MemoryByteTransport *driverSide = new front::MemoryByteTransport();
    front::MemoryByteTransport::pair(hostSide, driverSide);
    SimulatedHost host(hostSide);
    SimulatedDeviceDriver driver(driverSide);
    host.start();
    driver.start();
    DeviceChecker checker(&config, &driver);
    checker.setAnswerTimeoutMs(kAnswerTimeoutMs);
    bool called = false;
    CheckResult r = checkAndWait(&checker, operation(103, 2003, kOperTypeClose), &called);
    checks.expect(called && r.allowed, QStringLiteral("内存传输：允许"));
    checks.expectText(host.lastRequest().WFEQUIPSN, QStringLiteral("测试 线路-刀闸"),
                      QStringLiteral("五防编号含中文、空格、连字符原样送到"));
    host.setBehavior(SimulatedHost::Behavior::Deny, 12);
    r = checkAndWait(&checker, operation(103, 2003, kOperTypeClose), &called);
    checks.expect(
        called && !r.allowed && r.message == QStringLiteral("接地刀闸在合位，不能合隔离刀闸"),
        QStringLiteral("内存传输：禁止：") + r.message);
}

void checkGate(test::Checks &checks, const WfTables &tables) {
    checks.section(QStringLiteral("五防入口：独立装置方式"));
    WfTables device = tables;
    device.sysInfo[0].WFTYPE = kWfTypeDevice;
    const WfConfig config(device);
    front::MemoryByteTransport *hostSide = new front::MemoryByteTransport();
    front::MemoryByteTransport *driverSide = new front::MemoryByteTransport();
    front::MemoryByteTransport::pair(hostSide, driverSide);
    SimulatedHost host(hostSide);
    SimulatedDeviceDriver driver(driverSide);
    host.start();
    driver.start();
    DeviceChecker checker(&config, &driver);
    checker.setAnswerTimeoutMs(kAnswerTimeoutMs);
    Gate gate(&config, &checker);
    host.setBehavior(SimulatedHost::Behavior::Silent);
    bool called = false;
    CheckResult r = checkAndWait(&gate, operation(104, 2004, kOperTypeClose), &called);
    checks.expect(called && !r.allowed && r.wfResult == WfResultUnavailable,
                  QStringLiteral("独立装置超时、WFINVALIDYK 为 0：入口给不通过：") + r.message);
    r = checkAndWait(&gate, operation(101, 2007, kOperTypeClose), &called);
    checks.expect(called && r.allowed && r.permit == Permit::BySetting &&
                      r.wfResult == WfResultUnavailable && r.source == CheckSource::Timeout &&
                      r.message == QStringLiteral("五防不可用（五防装置没有应答），按设置允许遥控"),
                  QStringLiteral("独立装置超时、WFINVALIDYK 为 1：按设置允许：") + r.message);
    host.setBehavior(SimulatedHost::Behavior::Deny, 21);
    r = checkAndWait(&gate, operation(101, 2007, kOperTypeClose), &called);
    checks.expect(called && !r.allowed && r.wfResult == WfResultRejected,
                  QStringLiteral("五防机禁止时 WFINVALIDYK 不放行：") + r.message);
    const int before = host.requestCount();
    r = checkAndWait(&gate, operation(105, 2005, kOperTypeClose), &called);
    checks.expect(
        called && r.allowed && r.wfResult == WfResultNotChecked && host.requestCount() == before,
        QStringLiteral("不经五防的遥控不问五防机"));
    driver.stop();
    r = checkAndWait(&gate, operation(101, 2007, kOperTypeClose), &called);
    checks.expect(called && r.permit == Permit::BySetting &&
                      r.source == CheckSource::Disconnected &&
                      r.message == QStringLiteral("五防不可用（五防装置没有连上），按设置允许遥控"),
                  QStringLiteral("五防机没连上、WFINVALIDYK 为 1：按设置允许：") + r.message);
    r = checkAndWait(&gate, operation(104, 2004, kOperTypeClose), &called);
    checks.expect(called && !r.allowed && r.wfResult == WfResultUnavailable &&
                      r.message == QStringLiteral("五防不可用：五防装置没有连上"),
                  QStringLiteral("五防机没连上、WFINVALIDYK 为 0：不通过：") + r.message);

    // 五防闭锁退出：五防机禁止、没连上都照实给结果，仍允许下发。
    WfTables released = device;
    released.sysInfo[0].WFLOCK = 0;
    const WfConfig releasedConfig(released);
    Gate releasedGate(&releasedConfig, &checker);
    r = checkAndWait(&releasedGate, operation(104, 2004, kOperTypeClose), &called);
    checks.expect(called && r.allowed && r.wfResult == WfResultUnavailable &&
                      r.permit == Permit::LockReleased,
                  QStringLiteral("闭锁退出、五防机没连上：仍允许下发：") + r.message);
    driver.start();
    host.setBehavior(SimulatedHost::Behavior::Deny, 21);
    r = checkAndWait(&releasedGate, operation(104, 2004, kOperTypeClose), &called);
    checks.expect(called && r.allowed && r.wfResult == WfResultRejected &&
                      r.permit == Permit::LockReleased &&
                      r.message == QStringLiteral("五防不通过（该设备已被五防闭锁），"
                                                  "五防闭锁已退出，仍允许下发"),
                  QStringLiteral("闭锁退出、五防机禁止：仍允许下发，提示照实：") + r.message);
}

void checkLinks(test::Checks &checks, const WfConfig &config) {
    checks.section(QStringLiteral("链路参数"));
    DeviceLink link;
    QString error;
    checks.expect(deviceLinkFromSysInfo(config.sysInfo(), &link, &error) &&
                      link.kind == DeviceLink::Kind::Serial &&
                      link.serialDevice == serialDeviceNameOf(3) &&
                      link.serial.PARAASYNBAUD == 9600 && link.serial.PARAASYNDATABIT == 8 &&
                      link.serial.PARAASYNSTOPBIT == 1 && link.serial.PARAASYNCHECKBIT == 2,
                  QStringLiteral("SYSINFOTABLE 的串口参数：") + error);
    checks.expect(deviceLinkOf(config, &link, &error) && link.kind == DeviceLink::Kind::Serial,
                  QStringLiteral("按约定取 SYSINFOTABLE 的串口"));

    arp::WFHOSTCFG host = config.tables().hosts.first();
    checks.expect(!deviceLinkFromHostConfig(host, &link, &error) &&
                      error == QStringLiteral("五防主机的网络地址或端口设置有误"),
                  QStringLiteral("WFHOSTCFG 网口地址没设：报错：") + error);
    host.IP_A = QHostAddress(QHostAddress::LocalHost).toString();
    host.WFHOSTPORT = 2404;
    checks.expect(deviceLinkFromHostConfig(host, &link, &error) &&
                      link.kind == DeviceLink::Kind::Network && link.addressA == host.IP_A &&
                      link.port == 2404,
                  QStringLiteral("WFHOSTCFG 网口"));
    std::unique_ptr<front::ByteTransport> tcp(createDeviceTransport(link, nullptr));
    checks.expect(qobject_cast<front::TcpClientTransport *>(tcp.get()) != nullptr,
                  QStringLiteral("网口建 TCP 客户端"));

    host.COMMTYPE = kHostCommSerial;
    host.COMNO = 2;
    host.BAUDRATE = 19200;
    host.DATABITS = 8;
    host.STOPBITS = 1;
    host.PARITY = 0;
    checks.expect(
        deviceLinkFromHostConfig(host, &link, &error) && link.kind == DeviceLink::Kind::Serial &&
            link.serialDevice == serialDeviceNameOf(2) && link.serial.PARAASYNBAUD == 19200,
        QStringLiteral("WFHOSTCFG 串口"));
    host.COMNAME = QStringLiteral("COM7");
    checks.expect(deviceLinkFromHostConfig(host, &link, &error) &&
                      link.serialDevice == QStringLiteral("COM7"),
                  QStringLiteral("WFHOSTCFG 有串口名时用它"));
    std::unique_ptr<front::ByteTransport> serial(createDeviceTransport(link, nullptr));
    front::SerialTransport *port = qobject_cast<front::SerialTransport *>(serial.get());
    checks.expect(port != nullptr && port->deviceName() == QStringLiteral("COM7") &&
                      port->serialLink().PARAASYNBAUD == 19200,
                  QStringLiteral("串口建串口传输（不打开）"));
    host.BAUDRATE = 0;
    checks.expect(!deviceLinkFromHostConfig(host, &link, &error) &&
                      error == QStringLiteral("五防装置的波特率、数据位或停止位设置有误"),
                  QStringLiteral("波特率为 0：报错：") + error);
    host.COMMTYPE = 7;
    checks.expect(!deviceLinkFromHostConfig(host, &link, &error),
                  QStringLiteral("通讯方式不认识：报错"));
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
    const WfConfig config(tables);
    checkTcp(checks, config);
    checkMemory(checks, tables);
    checkGate(checks, tables);
    checkLinks(checks, config);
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
