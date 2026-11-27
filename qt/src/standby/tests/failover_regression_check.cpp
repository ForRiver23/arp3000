// arp_standby_failover_regression_check：双机主备防脑裂与高可用回归自检。
// 覆盖：
//   1. 单向防火墙阻断（B->A 阻断 与 A->B 阻断双向）：真实双进程验证全程零双主、主动退让无重叠；
//   2. 外部见证点（TCP witness）隔离防脑裂：失联见证点时运行主主动降备，孤立启动拒绝升主；
//   3. arp_standby 正常退出与崩溃/卡死租约超时 fail-safe：段头保持双机备态，不回退单机上岗；
//   4. 节点配置本地 JSON 缓存（node_config.h）落盘与回退装载（不含口令）；
//   5. StateRelay 在 !rolesResolved 时立刻回拒备机遥控、收敛瞬间不吞指令。

#include "event_sync.h"
#include "node_config.h"
#include "standby_pair_node.h"
#include "state_relay.h"

#include "arp/core/cli.h"
#include "arp/core/text.h"
#include "arp/db/database.h"
#include "arp/netbus/net_bus.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QCoreApplication>
#include <QDataStream>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRandomGenerator>
#include <QStringList>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QThread>
#include <QUdpSocket>

#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace {

const char kProgram[] = "arp_standby_failover_regression_check";
const int kWaitMs = 15000;

int g_checks = 0;
int g_failures = 0;

void expect(bool ok, const char *what)
{
    ++g_checks;
    if (ok) {
        std::printf("  PASS %s\n", what);
        return;
    }
    ++g_failures;
    std::fprintf(stderr, "%s: FAIL: %s\n", kProgram, what);
}

bool waitUntil(const std::function<bool()> &ready, int timeoutMs)
{
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < timeoutMs) {
        QCoreApplication::processEvents();
        if (ready()) {
            return true;
        }
        QThread::msleep(25);
    }
    QCoreApplication::processEvents();
    return ready();
}

int allocateBasePort(int span)
{
    const QHostAddress host(QHostAddress::LocalHost);
    for (int attempt = 0; attempt < 64; ++attempt) {
        const int base = QRandomGenerator::global()->bounded(20000, 31500 - span);
        bool allFree = true;
        for (int i = 0; i < span && allFree; ++i) {
            const quint16 p = static_cast<quint16>(base + i);
            QTcpServer tcp;
            QUdpSocket udp;
            allFree = tcp.listen(host, p) && udp.bind(host, p);
        }
        if (allFree) {
            return base;
        }
    }
    return -1;
}

struct NodeStatus {
    bool valid = false;
    int role = 0;
    int peerRole = 0;
    bool started = false;
    bool bidirectional = true;
    bool witnessReachable = true;
    qint64 epoch = 0;
};

NodeStatus readStatus(const QString &path)
{
    NodeStatus out;
    // Windows 上对端进程 QSaveFile::commit() 替换文件的瞬间 open 可能短暂遇到共享冲突，重试几次避开瞬态竞争。
    for (int attempt = 0; attempt < 10; ++attempt) {
        QFile file(path);
        if (file.open(QIODevice::ReadOnly)) {
            const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
            if (doc.isObject()) {
                const QJsonObject obj = doc.object();
                out.valid = true;
                out.role = obj.value(QStringLiteral("role")).toInt();
                out.peerRole = obj.value(QStringLiteral("peerRole")).toInt();
                out.started = obj.value(QStringLiteral("started")).toBool();
                out.bidirectional = obj.value(QStringLiteral("bidirectional")).toBool(true);
                out.witnessReachable = obj.value(QStringLiteral("witnessReachable")).toBool(true);
                out.epoch = static_cast<qint64>(obj.value(QStringLiteral("epoch")).toDouble());
                return out;
            }
        }
        QThread::msleep(5);
    }
    return out;
}

bool sendNodeCommand(const QString &instance, arp::standby::PairCommand cmd)
{
    arp::rtdb::RtdbMng &db = arp::rtdb::RtdbMng::instance();
    if (db.attachShared(instance.toStdString()) != arp::rtdb::kOk) {
        return false;
    }
    arp::rtdb::CommandValue value;
    std::memset(&value, 0, sizeof(value));
    value.CTRLSIGNALID = static_cast<std::int64_t>(cmd);
    value.controlStep = arp::standby::kNodeCommandStep;
    const bool ok = db.writeCommand(value) == arp::rtdb::kOk;
    db.close();
    return ok;
}

bool waitReady(QProcess *proc, int timeoutMs)
{
    QElapsedTimer clock;
    clock.start();
    QByteArray out;
    while (clock.elapsed() < timeoutMs) {
        if (proc->state() == QProcess::NotRunning) {
            return false;
        }
        proc->waitForReadyRead(50);
        out += proc->readAllStandardOutput();
        if (out.contains("ARP_READY")) {
            return true;
        }
    }
    return false;
}

void stopNodeProcess(QProcess *proc, const QString &instance)
{
    if (proc->state() == QProcess::NotRunning) {
        return;
    }
    sendNodeCommand(instance, arp::standby::PairCommandStop);
    if (!proc->waitForFinished(5000)) {
        proc->kill();
        proc->waitForFinished(2000);
    }
}

void testUnidirectionalFirewall(const QString &dir, const QString &suffix)
{
    const int base = allocateBasePort(8);
    expect(base > 0, "unidirectional: allocated loopback ports");
    if (base <= 0) {
        return;
    }
    const QString instA = QStringLiteral("arpreg_a_") + suffix;
    const QString instB = QStringLiteral("arpreg_b_") + suffix;
    const QString statusA = QDir(dir).filePath(QStringLiteral("uni_a.json"));
    const QString statusB = QDir(dir).filePath(QStringLiteral("uni_b.json"));
    const QString busName = QStringLiteral("reg_uni_") + suffix;
    const QString exe = QCoreApplication::applicationFilePath();

    QProcess nodeA;
    QProcess nodeB;
    nodeA.start(exe, QStringList()
                         << QStringLiteral("--node")
                         << QStringLiteral("--instance") << instA
                         << QStringLiteral("--name") << QStringLiteral("node_a")
                         << QStringLiteral("--peer-name") << QStringLiteral("node_b")
                         << QStringLiteral("--master-name") << QStringLiteral("node_a")
                         << QStringLiteral("--host-prop") << QStringLiteral("1")
                         << QStringLiteral("--peer-prop") << QStringLiteral("2")
                         << QStringLiteral("--port-local-a") << QString::number(base)
                         << QStringLiteral("--port-peer-a") << QString::number(base + 2)
                         << QStringLiteral("--port-local-b") << QString::number(base + 1)
                         << QStringLiteral("--port-peer-b") << QString::number(base + 3)
                         << QStringLiteral("--points") << QStringLiteral("16")
                         << QStringLiteral("--status-file") << statusA
                         << QStringLiteral("--bus-name") << busName
                         << QStringLiteral("--start-wait-ms") << QStringLiteral("1500")
                         << QStringLiteral("--confirm-ms") << QStringLiteral("1500"));
    nodeB.start(exe, QStringList()
                         << QStringLiteral("--node")
                         << QStringLiteral("--instance") << instB
                         << QStringLiteral("--name") << QStringLiteral("node_b")
                         << QStringLiteral("--peer-name") << QStringLiteral("node_a")
                         << QStringLiteral("--master-name") << QStringLiteral("node_a")
                         << QStringLiteral("--host-prop") << QStringLiteral("2")
                         << QStringLiteral("--peer-prop") << QStringLiteral("1")
                         << QStringLiteral("--port-local-a") << QString::number(base + 2)
                         << QStringLiteral("--port-peer-a") << QString::number(base)
                         << QStringLiteral("--port-local-b") << QString::number(base + 3)
                         << QStringLiteral("--port-peer-b") << QString::number(base + 1)
                         << QStringLiteral("--points") << QStringLiteral("16")
                         << QStringLiteral("--status-file") << statusB
                         << QStringLiteral("--bus-name") << busName
                         << QStringLiteral("--start-wait-ms") << QStringLiteral("1500")
                         << QStringLiteral("--confirm-ms") << QStringLiteral("1500"));
    expect(waitReady(&nodeA, kWaitMs) && waitReady(&nodeB, kWaitMs),
           "unidirectional: both pair nodes ready");
    expect(waitUntil([&]() {
               const NodeStatus a = readStatus(statusA);
               const NodeStatus b = readStatus(statusB);
               return a.valid && b.valid && a.role == 1 && b.role == 2 && a.bidirectional
                      && b.bidirectional;
           }, kWaitMs),
           "unidirectional: converged to A=master B=standby bidirectional");

    // 方向 1：B->A 阻断、A->B 仍通（让 A 丢弃入站报文）。A 保持主，B 检测到单向回执中断并坚持做备。
    expect(sendNodeCommand(instA, arp::standby::PairCommandDropInbound),
           "unidirectional(B->A blocked): injected drop-inbound on master node_a");
    bool dualMasterSeen = false;
    bool bSawUnidirectional = false;
    QElapsedTimer holdClock;
    holdClock.start();
    while (holdClock.elapsed() < 2600) {
        const NodeStatus a = readStatus(statusA);
        const NodeStatus b = readStatus(statusB);
        if (a.role == 1 && b.role == 1) {
            dualMasterSeen = true;
        }
        if (b.valid && !b.bidirectional) {
            bSawUnidirectional = true;
        }
        QThread::msleep(25);
    }
    const NodeStatus afterDir1A = readStatus(statusA);
    const NodeStatus afterDir1B = readStatus(statusB);
    expect(!dualMasterSeen, "unidirectional(B->A blocked): zero dual-master observed");
    expect(bSawUnidirectional, "unidirectional(B->A blocked): standby detected unidirectional link");
    expect(afterDir1A.role == 1 && afterDir1B.role == 2,
           "unidirectional(B->A blocked): A stays master and B stays standby");

    // 恢复双向。
    expect(sendNodeCommand(instA, arp::standby::PairCommandRestoreInbound),
           "unidirectional: restored inbound on node_a");
    expect(waitUntil([&]() {
               const NodeStatus a = readStatus(statusA);
               const NodeStatus b = readStatus(statusB);
               return a.role == 1 && b.role == 2 && a.bidirectional && b.bidirectional;
           }, kWaitMs),
           "unidirectional: bidirectional handshake recovered");

    // 方向 2：A->B 阻断、B->A 仍通（让 B 丢弃入站报文）。
    // B 将在心跳超时(1000ms)+confirmMs(1500ms)后升主；A 应在 1000ms 单向检测处提前退让，全程零双主。
    expect(sendNodeCommand(instB, arp::standby::PairCommandDropInbound),
           "unidirectional(A->B blocked): injected drop-inbound on standby node_b");
    bool dualMasterDir2 = false;
    const bool handedOver = waitUntil([&]() {
        const NodeStatus a = readStatus(statusA);
        const NodeStatus b = readStatus(statusB);
        if (a.role == 1 && b.role == 1) {
            dualMasterDir2 = true;
        }
        return a.role == 2 && b.role == 1;
    }, kWaitMs);
    expect(handedOver, "unidirectional(A->B blocked): A stepped down and B promoted to master");
    expect(!dualMasterDir2,
           "unidirectional(A->B blocked): zero dual-master overlap (A yielded before B promoted)");

    stopNodeProcess(&nodeA, instA);
    stopNodeProcess(&nodeB, instB);
}

void testWitnessAndLeaseFailSafe(const QString &dir, const QString &suffix)
{
    QTcpServer witness;
    expect(witness.listen(QHostAddress::LocalHost, 0), "witness: started loopback TCP witness");
    const quint16 witnessPort = witness.serverPort();
    const QString witnessEndpoint
        = QStringLiteral("127.0.0.1:%1").arg(static_cast<int>(witnessPort));

    const int base = allocateBasePort(8);
    expect(base > 0, "witness: allocated loopback ports");
    if (base <= 0) {
        return;
    }
    const QString instW = QStringLiteral("arpreg_w_") + suffix;
    const QString statusW = QDir(dir).filePath(QStringLiteral("witness_w.json"));
    const QString exe = QCoreApplication::applicationFilePath();

    // 1. 见证点在线时，孤立节点允许升主并发布有效租约。
    QProcess nodeW;
    nodeW.start(exe, QStringList()
                         << QStringLiteral("--node")
                         << QStringLiteral("--instance") << instW
                         << QStringLiteral("--name") << QStringLiteral("node_w")
                         << QStringLiteral("--peer-name") << QStringLiteral("node_ghost")
                         << QStringLiteral("--master-name") << QStringLiteral("node_w")
                         << QStringLiteral("--host-prop") << QStringLiteral("1")
                         << QStringLiteral("--peer-prop") << QStringLiteral("2")
                         << QStringLiteral("--port-local-a") << QString::number(base)
                         << QStringLiteral("--port-peer-a") << QString::number(base + 2)
                         << QStringLiteral("--port-local-b") << QString::number(base + 1)
                         << QStringLiteral("--port-peer-b") << QString::number(base + 3)
                         << QStringLiteral("--points") << QStringLiteral("8")
                         << QStringLiteral("--status-file") << statusW
                         << QStringLiteral("--bus-name") << (QStringLiteral("reg_w_") + suffix)
                         << QStringLiteral("--start-wait-ms") << QStringLiteral("400")
                         << QStringLiteral("--witness") << witnessEndpoint);
    expect(waitReady(&nodeW, kWaitMs), "witness: isolated node ready");
    expect(waitUntil([&]() {
               const NodeStatus st = readStatus(statusW);
               return st.valid && st.started && st.witnessReachable && st.role == 1;
           }, kWaitMs),
           "witness: node promoted to master while witness reachable");

    // 校验运行主在实时库段头写入了双机标记与未过期租约。
    {
        arp::rtdb::RtdbMng &db = arp::rtdb::RtdbMng::instance();
        const bool attached = db.attachShared(instW.toStdString()) == arp::rtdb::kOk;
        const bool redundant = attached && db.redundantMode();
        const int eff = attached ? db.effectiveNodeRole(arp::rtdb::RtdbMng::monotonicNowMs()) : -1;
        const qint64 lease = attached ? db.roleLeaseMs() : 0;
        if (attached) {
            db.close();
        }
        expect(attached && redundant && eff == arp::rtdb::NodeRoleMaster && lease > 0,
               "lease: active master published redundant role + valid monotonic lease");
    }

    // 2. 关闭见证点服务：孤立主机在失联见证点后必须主动降备。
    witness.close();
    expect(waitUntil([&]() {
               const NodeStatus st = readStatus(statusW);
               return st.valid && !st.witnessReachable && st.role == 2;
           }, kWaitMs),
           "witness: isolated master stepped down to standby after witness became unreachable");

    stopNodeProcess(&nodeW, instW);

    // 3. 单独验证独立共享段的租约过期 fail-safe（模拟 arp_standby SIGKILL/卡死）：
    //    原始 nodeRole 仍停在 Master，但超过 kRoleLeaseTtlMs 后 effectiveNodeRole 必须返回 Standby。
    {
        arp::rtdb::RtdbMng &db = arp::rtdb::RtdbMng::instance();
        arp::rtdb::Capacity cap;
        cap.analogPoints = 16;
        cap.digitalPoints = 16;
        cap.powerPoints = 16;
        const std::string leaseInst = (QStringLiteral("arpreg_lease_") + suffix).toStdString();
        expect(db.createShared(leaseInst, cap) == arp::rtdb::kOk,
               "lease-ttl: created isolated shared segment");
        const qint64 now = arp::rtdb::RtdbMng::monotonicNowMs();
        expect(db.publishNodeRole(arp::rtdb::NodeRoleMaster, 7u, now, true) == arp::rtdb::kOk,
               "lease-ttl: published master lease");
        expect(db.redundantMode() && db.roleEpoch() == 7u,
               "lease-ttl: redundantMode and roleEpoch readable from header");
        expect(db.effectiveNodeRole(now + 500) == arp::rtdb::NodeRoleMaster,
               "lease-ttl: effectiveNodeRole stays master within TTL");
        expect(db.effectiveNodeRole(now + arp::rtdb::RtdbMng::kRoleLeaseTtlMs + 50)
                   == arp::rtdb::NodeRoleStandby,
               "lease-ttl: effectiveNodeRole fails safe to standby after lease expires");
        // 正常退出清零租约 + 写备：即使 nodeRole 写 Unknown，redundantMode 下也必须 fail-safe 为备。
        expect(db.publishNodeRole(arp::rtdb::NodeRoleUnknown, 7u, 0, true) == arp::rtdb::kOk,
               "lease-ttl: wrote unknown with redundant flag");
        expect(db.effectiveNodeRole(now) == arp::rtdb::NodeRoleStandby,
               "lease-ttl: redundant mode never treats NodeRoleUnknown as standalone master");
        db.close();
    }
}

void testConfigCacheAndStateRelay(const QString &dir, const QString &suffix)
{
    // 1. 节点配置本地缓存往返校验（不含口令）。
    arp::standby::PairNodeOptions src;
    src.nodeName = QStringLiteral("srv_a");
    src.peerName = QStringLiteral("srv_b");
    src.masterNodeName = QStringLiteral("srv_a");
    src.hostSlaveProp = 1;
    src.peerHostSlaveProp = 2;
    src.planeB = true;
    src.localAddressA = QStringLiteral("127.0.0.1");
    src.peerAddressA = QStringLiteral("127.0.0.2");
    src.localAddressB = QStringLiteral("127.0.0.3");
    src.peerAddressB = QStringLiteral("127.0.0.4");
    src.analogIds.push_back(101);
    src.analogIds.push_back(102);
    src.digitalIds.push_back(201);
    src.powerIds.push_back(301);

    const QString cachePath = QDir(dir).filePath(QStringLiteral("node_cache.json"));
    QString error;
    expect(arp::standby::saveNodeConfigCache(cachePath, src, &error),
           "config-cache: saved node config JSON cache");
    QFile rawFile(cachePath);
    const bool opened = rawFile.open(QIODevice::ReadOnly);
    const QByteArray raw = opened ? rawFile.readAll() : QByteArray();
    expect(opened && !raw.contains("password") && !raw.contains("PASSWORD"),
           "config-cache: cached file contains no password field");

    arp::standby::PairNodeOptions dst;
    expect(arp::standby::loadNodeConfigCache(cachePath, &dst, &error),
           "config-cache: reloaded node config JSON cache");
    expect(dst.nodeName == src.nodeName && dst.peerName == src.peerName
               && dst.masterNodeName == src.masterNodeName
               && dst.hostSlaveProp == src.hostSlaveProp
               && dst.peerHostSlaveProp == src.peerHostSlaveProp && dst.planeB == src.planeB
               && dst.localAddressA == src.localAddressA && dst.peerAddressA == src.peerAddressA
               && dst.localAddressB == src.localAddressB && dst.peerAddressB == src.peerAddressB
               && dst.analogIds == src.analogIds && dst.digitalIds == src.digitalIds
               && dst.powerIds == src.powerIds,
           "config-cache: all fields and point ID tables match after reload");

    // 2. StateRelay：!rolesResolved 时备机遥控立即回拒，收敛瞬间新下发的指令不得被吞。
    arp::rtdb::RtdbMng &db = arp::rtdb::RtdbMng::instance();
    arp::rtdb::Capacity cap;
    cap.analogPoints = 16;
    cap.digitalPoints = 16;
    cap.powerPoints = 16;
    cap.commandQueue = 16;
    cap.controlResultQueue = 16;
    const std::string relayInst = (QStringLiteral("arpreg_relay_") + suffix).toStdString();
    expect(db.createShared(relayInst, cap) == arp::rtdb::kOk,
           "state-relay: created isolated shared segment");
    db.publishNodeRole(arp::rtdb::NodeRoleStandby, 1u, arp::rtdb::RtdbMng::monotonicNowMs(), true);

    arp::netbus::NetBus bus;
    const QString procName = QStringLiteral("relay_test");
    bus.registerProcess(procName, arp::netbus::kBusTcp);
    arp::standby::StateRelay relay;
    // 先调用一次初始化游标到队尾（模拟节点空队列启动）。
    relay.tick(100, false, false, &bus, procName);

    // 在 !rolesResolved 时写入一条人机遥控命令，StateRelay 必须立刻写 Rejected 结论，而不是静默挂死。
    arp::rtdb::CommandValue cmd1;
    std::memset(&cmd1, 0, sizeof(cmd1));
    cmd1.CTRLSIGNALID = 10;
    cmd1.controlStep = 1;
    cmd1.requestId = 4242;
    expect(db.writeCommand(cmd1) == arp::rtdb::kOk,
           "state-relay: enqueued standby command while roles unresolved");
    relay.tick(200, false, false, &bus, procName);
    arp::rtdb::ControlResult res;
    std::memset(&res, 0, sizeof(res));
    expect(db.popControlResult(&res) && res.requestId == 4242 && res.resultCode == 1,
           "state-relay: standby command rejected immediately while sync channel not ready");

    // 在角色刚收敛前一瞬写入第二条命令，收敛后的首次 tick 必须将其转发而非 cursorAtEnd 吞掉。
    arp::rtdb::CommandValue cmd2;
    std::memset(&cmd2, 0, sizeof(cmd2));
    cmd2.CTRLSIGNALID = 11;
    cmd2.controlStep = 1;
    cmd2.requestId = 4243;
    expect(db.writeCommand(cmd2) == arp::rtdb::kOk,
           "state-relay: enqueued standby command at convergence boundary");
    relay.tick(300, true, false, &bus, procName);
    expect(relay.stats().commandsForwarded == 1,
           "state-relay: command at convergence boundary forwarded without swallowing");
    db.close();
}

bool createSqliteEventDb(const QString &iniPath, const QString &dbPath, const QString &driverPath,
                         const QString &schemaPath)
{
    QFile ini(iniPath);
    if (!ini.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    ini.write(QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                  .arg(driverPath, dbPath)
                  .toUtf8());
    ini.close();
    arp::db::Database db;
    QString err;
    int stmts = 0;
    if (!db.loadFromIni(iniPath, &err) || !db.open(&err)
        || !db.execScript(schemaPath, &stmts, &err)) {
        return false;
    }
    db.close();
    return true;
}

void testEventSyncCollision(const QString &dir, const QString &driverPath,
                            const QString &schemaPath)
{
    if (driverPath.isEmpty() || schemaPath.isEmpty()) {
        return;
    }
    const QString iniA = QDir(dir).filePath(QStringLiteral("ev_a.ini"));
    const QString dbPathA = QDir(dir).filePath(QStringLiteral("ev_a.sqlite"));
    const QString iniB = QDir(dir).filePath(QStringLiteral("ev_b.ini"));
    const QString dbPathB = QDir(dir).filePath(QStringLiteral("ev_b.sqlite"));
    expect(createSqliteEventDb(iniA, dbPathA, driverPath, schemaPath)
               && createSqliteEventDb(iniB, dbPathB, driverPath, schemaPath),
           "event-collision: initialized pair SQLite databases");

    arp::db::Database dbA;
    arp::db::Database dbB;
    QString err;
    expect(dbA.loadFromIni(iniA, &err) && dbA.open(&err) && dbB.loadFromIni(iniB, &err)
               && dbB.open(&err),
           "event-collision: opened pair SQLite databases");

    // 模拟双主期间两边都产生了 LOCALID=1，但 YXID 与 STARTTIME 不同；A 还有 LOCALID=2。
    expect(dbA.exec(QStringLiteral(
               "INSERT INTO \"HTCOSLOG\" (\"LOCALID\", \"REMOTEID\", \"YXID\", \"YXNAME\", "
               "\"OLDVALUE\", \"NEWVALUE\", \"STARTTIME\", \"MSEC\", \"SITEID\", \"FLAGACK\") "
               "VALUES (1, 0, 101, 'A_EV1', 0, 1, '2026-06-01 10:00:00', 0, 1, 0)"), &err)
               && dbA.exec(QStringLiteral(
                   "INSERT INTO \"HTCOSLOG\" (\"LOCALID\", \"REMOTEID\", \"YXID\", \"YXNAME\", "
                   "\"OLDVALUE\", \"NEWVALUE\", \"STARTTIME\", \"MSEC\", \"SITEID\", \"FLAGACK\") "
                   "VALUES (2, 0, 102, 'A_EV2', 0, 1, '2026-06-01 10:00:02', 0, 1, 0)"), &err),
           "event-collision: seeded A rows (LOCALID 1=YX101, 2=YX102)");
    expect(dbB.exec(QStringLiteral(
               "INSERT INTO \"HTCOSLOG\" (\"LOCALID\", \"REMOTEID\", \"YXID\", \"YXNAME\", "
               "\"OLDVALUE\", \"NEWVALUE\", \"STARTTIME\", \"MSEC\", \"SITEID\", \"FLAGACK\") "
               "VALUES (1, 0, 202, 'B_EV1', 0, 1, '2026-06-01 10:00:05', 0, 1, 0)"), &err),
           "event-collision: seeded B colliding row (LOCALID 1=YX202)");

    arp::netbus::NetBus busA;
    arp::netbus::NetBus busB;
    const QString proc = QStringLiteral("ev_collision");
    busA.registerProcess(proc, arp::netbus::kBusTcp);
    busB.registerProcess(proc, arp::netbus::kBusTcp);

    arp::standby::EventSync syncA;
    arp::standby::EventSync syncB;
    syncA.configure(&dbA, iniA);
    syncB.configure(&dbB, iniB);

    // 令 syncA 收到 peerMax=0 的报告（模拟 B 在本地写 1 号前已报过 0），触发 syncA 发 LOCALID=1,2 给 B。
    syncA.tick(100, true, &busA, proc);
    syncB.tick(100, true, &busB, proc);
    arp::netbus::Message msg;
    while (busA.receive(proc, &msg)) {
    }
    while (busB.receive(proc, &msg)) {
    }
    QByteArray reportZero;
    reportZero.append(arp::standby::EventSync::kPrefix);
    reportZero.append('V');
    {
        QDataStream out(&reportZero, QIODevice::Append);
        out.setVersion(QDataStream::Qt_5_6);
        for (int t = 0; t < arp::standby::kEventTableCount; ++t) {
            out << static_cast<qint64>(0);
        }
    }
    syncA.handleMessage(reportZero, 200, &busA, proc);

    QByteArray capturedRowsPayload;
    while (busA.receive(proc, &msg)) {
        if (msg.payload.size() >= 2 && msg.payload.at(0) == arp::standby::EventSync::kPrefix
            && msg.payload.at(1) == 'R') {
            capturedRowsPayload = msg.payload;
        }
        syncB.handleMessage(msg.payload, 250, &busB, proc);
    }
    expect(!capturedRowsPayload.isEmpty(), "event-collision: captured rows packet from A");

    QList<arp::DbRow> rowsB;
    expect(dbB.queryRows(QStringLiteral(
               "SELECT \"LOCALID\", \"YXID\" FROM \"HTCOSLOG\" ORDER BY \"LOCALID\""),
               QList<arp::DbParam>(), &rowsB, &err),
           "event-collision: queried B HTCOSLOG after collision merge");
    bool has202 = false;
    bool has102 = false;
    bool has101 = false;
    for (int i = 0; i < rowsB.size(); ++i) {
        if (rowsB.at(i).size() >= 2) {
            const qint64 yx = rowsB.at(i).at(1).toInteger();
            if (yx == 202) has202 = true;
            if (yx == 102) has102 = true;
            if (yx == 101) has101 = true;
        }
    }
    expect(rowsB.size() == 3 && has202 && has102 && has101,
           "event-collision: colliding LOCALID=1 preserved via reallocation (zero lost events)");

    // 再次重放同一份 R 报文给 syncB：相同指纹的 LOCALID=2 跳过，已有事件不重复丢失。
    // 注：LOCALID=1 处仍是 YX202，先验证非冲突的 LOCALID=2 重放时跳过计数增加。
    const quint64 skippedBefore = syncB.stats().rowsSkipped;
    QByteArray replayPayload;
    // 用 syncA 从 LOCALID=1 之后再发一次（仅含 LOCALID=2，与 B 的 LOCALID=2 完全一致）。
    QByteArray reportOne;
    reportOne.append(arp::standby::EventSync::kPrefix);
    reportOne.append('V');
    {
        QDataStream out(&reportOne, QIODevice::Append);
        out.setVersion(QDataStream::Qt_5_6);
        for (int t = 0; t < arp::standby::kEventTableCount; ++t) {
            out << static_cast<qint64>(1);
        }
    }
    syncA.handleMessage(reportOne, 1000, &busA, proc);
    while (busA.receive(proc, &msg)) {
        if (msg.payload.size() >= 2 && msg.payload.at(1) == 'R') {
            replayPayload = msg.payload;
        }
    }
    expect(!replayPayload.isEmpty(), "event-collision: generated identical-row replay packet");
    syncB.handleMessage(replayPayload, 1050, &busB, proc);
    rowsB.clear();
    dbB.queryRows(QStringLiteral("SELECT COUNT(*) FROM \"HTCOSLOG\""), QList<arp::DbParam>(), &rowsB, &err);
    expect(!rowsB.isEmpty() && rowsB.first().first().toInteger() == 3
               && syncB.stats().rowsSkipped > skippedBefore,
           "event-collision: identical replay skipped cleanly without duplicating rows");
    dbA.close();
    dbB.close();
}

}  // namespace

int main(int argc, char *argv[])
{
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    if (args.contains(QLatin1String("--node"))) {
        const arp::standby::PairNodeOptions options
            = arp::standby::StandbyPairNode::optionsFromArguments(args);
        arp::standby::StandbyPairNode node(options);
        return node.run();
    }
    QString driverPath;
    QString schemaPath;
    for (int i = 1; i < args.size(); ++i) {
        if (args.at(i) == QLatin1String("--driver") && i + 1 < args.size()) {
            driverPath = args.at(++i);
        } else if (args.at(i) == QLatin1String("--schema") && i + 1 < args.size()) {
            schemaPath = args.at(++i);
        } else if (args.at(i) == QLatin1String("--help") || args.at(i) == QLatin1String("--version")
                   || args.at(i) == QLatin1String("-v")) {
            arp::core::Cli cli(kProgram,
                               "用法：arp_standby_failover_regression_check [--driver <sqlite> --schema <sql>]");
            int exitCode = arp::core::kExitOk;
            cli.parse(argc, argv, &exitCode);
            return exitCode;
        }
    }

    QTemporaryDir dir;
    expect(dir.isValid(), "temp dir valid");
    if (!dir.isValid()) {
        return 1;
    }
    const QString suffix = QStringLiteral("%1x%2")
                               .arg(QCoreApplication::applicationPid())
                               .arg(QRandomGenerator::global()->bounded(1000000));

    testUnidirectionalFirewall(dir.path(), suffix);
    testWitnessAndLeaseFailSafe(dir.path(), suffix);
    testConfigCacheAndStateRelay(dir.path(), suffix);
    testEventSyncCollision(dir.path(), driverPath, schemaPath);

    std::printf("%s: %s (%d checks, %d failed)\n", kProgram,
                g_failures == 0 ? "PASS" : "FAIL", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
