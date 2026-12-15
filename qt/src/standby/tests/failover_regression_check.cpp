// arp_standby_failover_regression_check：双机主备防脑裂与高可用回归自检。
// 覆盖：
//   1. 单向防火墙阻断（B->A 阻断 与 A->B 阻断双向）：真实双进程验证全程零双主、主动退让无重叠；
//   2. 外部见证点（TCP witness）隔离防脑裂：失联见证点时运行主主动降备，孤立启动拒绝升主；
//   3. arp_standby 正常退出与崩溃/卡死租约超时 fail-safe：段头保持双机备态，不回退单机上岗；
//   4. 节点配置本地 JSON 缓存（node_config.h）落盘与回退装载（不含口令）；
//   5. StateRelay 在 !rolesResolved 时立刻回拒备机遥控、收敛瞬间不吞指令。

#include "event_sync.h"
#include "image_sync.h"
#include "modify_log_store.h"
#include "modify_sync.h"
#include "node_config.h"
#include "arp/standby/standby_machine.h"
#include "standby_pair_node.h"
#include "state_relay.h"

#include "arp/core/cli.h"
#include "arp/core/text.h"
#include "arp/db/database.h"
#include "arp/dbmodify/modify_server.h"
#include "arp/dbsync/sync_engine.h"
#include "arp/netbus/net_bus.h"
#include "arp/operate/online_modify.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QCoreApplication>
#include <QDataStream>
#include <QDateTime>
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

// P1-2 & P1-3 回归：
// 1. 备机转发失败时（send 返回 false），确认/遥控/人工命令必须进入有界重发队列并在链路恢复后按序补发；
// 2. 重发队列内滞留超时的遥控命令必须在备机本机回写超时拒绝结论，不再转发；
// 3. 主机收到过期转发遥控报文时必须拦截并写超时拒绝结论，不得注入主机命令队列。
void testRelayRetryAndExpiry(const QString &suffix)
{
    arp::rtdb::RtdbMng &db = arp::rtdb::RtdbMng::instance();
    arp::rtdb::Capacity cap;
    cap.analogPoints = 16;
    cap.digitalPoints = 16;
    cap.powerPoints = 16;
    cap.ackQueue = 16;
    cap.commandQueue = 16;
    cap.controlResultQueue = 16;
    cap.manualQueue = 16;
    const std::string inst = (QStringLiteral("arpreg_retry_") + suffix).toStdString();
    expect(db.createShared(inst, cap) == arp::rtdb::kOk,
           "relay-retry: created isolated shared segment");
    db.publishNodeRole(arp::rtdb::NodeRoleStandby, 1u, arp::rtdb::RtdbMng::monotonicNowMs(), true);

    arp::netbus::NetBus bus;
    const QString proc = QStringLiteral("relay_retry");
    bus.registerProcess(proc, arp::netbus::kBusTcp);
    // 故障注入使双平面全断，触发 bus.send() 返回 false。
    bus.failNet(arp::netbus::kNetA);
    bus.failNet(arp::netbus::kNetB);

    arp::standby::StateRelay standbyRelay;
    standbyRelay.setCommandMaxAgeMs(500);
    standbyRelay.tick(100, true, false, &bus, proc);

    arp::rtdb::AckValue ack = arp::rtdb::AckValue();
    ack.YXSIGNALID = 201;
    ack.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    arp::rtdb::CommandValue cmd = arp::rtdb::CommandValue::empty();
    cmd.CTRLSIGNALID = 301;
    cmd.controlStep = 1;
    cmd.requestId = 5151;
    cmd.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    arp::rtdb::ManualCommand manual = arp::rtdb::ManualCommand();
    manual.pointType = 1;
    manual.pointId = 101;
    manual.action = 1;
    manual.value = 12.0;
    manual.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();

    expect(db.writeAck(ack) == arp::rtdb::kOk && db.writeCommand(cmd) == arp::rtdb::kOk
               && db.writeManual(manual) == arp::rtdb::kOk,
           "relay-retry: enqueued ack, command and manual while send fails");
    standbyRelay.tick(150, true, false, &bus, proc);
    expect(standbyRelay.pendingForwardCount() == 3
               && standbyRelay.stats().commandsForwarded == 0,
           "relay-retry: failed send buffered all 3 items in retry queue instead of dropping");

    // 恢复 A 平面后下一轮必须按序补发全部 3 条。
    bus.recoverNet(arp::netbus::kNetA);
    standbyRelay.tick(200, true, false, &bus, proc);
    expect(standbyRelay.pendingForwardCount() == 0
               && standbyRelay.stats().retriedForwards == 3
               && standbyRelay.stats().acksForwarded == 1
               && standbyRelay.stats().commandsForwarded == 1
               && standbyRelay.stats().manualForwarded == 1,
           "relay-retry: link recovery flushed all 3 buffered forwards in order");

    // 清空总线并测试滞留超时：先断网压入一条命令，推进单调时间超过 500ms 后再 tick。
    arp::netbus::Message msg;
    while (bus.receive(proc, arp::netbus::kBusTcp, &msg)) {
    }
    bus.failNet(arp::netbus::kNetA);
    arp::rtdb::CommandValue expCmd = arp::rtdb::CommandValue::empty();
    expCmd.CTRLSIGNALID = 302;
    expCmd.controlStep = 1;
    expCmd.requestId = 5152;
    expCmd.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    expect(db.writeCommand(expCmd) == arp::rtdb::kOk,
           "relay-retry: enqueued command for retry-queue expiry check");
    standbyRelay.tick(300, true, false, &bus, proc);
    expect(standbyRelay.pendingForwardCount() == 1,
           "relay-retry: second command queued while link down");
    bus.recoverNet(arp::netbus::kNetA);
    standbyRelay.tick(1200, true, false, &bus, proc);
    arp::rtdb::ControlResult refusal = arp::rtdb::ControlResult();
    expect(standbyRelay.pendingForwardCount() == 0
               && standbyRelay.stats().expiredCommands == 1
               && db.popControlResult(&refusal) && refusal.requestId == 5152
               && refusal.resultCode == 2,
           "relay-retry: expired queued command refused locally with timeout instead of forwarding");

    // 主机端防重放/滞后拦截：让宽容备机转发一条 3 秒前时标的命令，严格主机（maxAge=500ms）必须拦截。
    while (bus.receive(proc, arp::netbus::kBusTcp, &msg)) {
    }
    standbyRelay.setCommandMaxAgeMs(60000);
    arp::rtdb::CommandValue delayedCmd = arp::rtdb::CommandValue::empty();
    delayedCmd.CTRLSIGNALID = 303;
    delayedCmd.controlStep = 2;
    delayedCmd.requestId = 5153;
    delayedCmd.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch() - 3000LL;
    expect(db.writeCommand(delayedCmd) == arp::rtdb::kOk,
           "relay-expiry: enqueued 3s-old command on standby");
    standbyRelay.tick(1300, true, false, &bus, proc);
    QByteArray delayedPayload;
    while (bus.receive(proc, arp::netbus::kBusTcp, &msg)) {
        if (msg.payload.size() >= 2 && msg.payload.at(0) == arp::standby::StateRelay::kPrefix
            && msg.payload.at(1) == 'C') {
            delayedPayload = msg.payload;
        }
    }
    expect(!delayedPayload.isEmpty(), "relay-expiry: captured delayed command wire payload");

    // 切到干净队列作为主机实时库，验证主机 handleMessage 拒绝过期转发命令且不注入命令队列。
    arp::rtdb::CommandValue drainCmd;
    while (db.popCommand(&drainCmd)) {
    }
    arp::rtdb::ControlResult drainRes;
    while (db.popControlResult(&drainRes)) {
    }
    arp::standby::StateRelay masterRelay;
    masterRelay.setCommandMaxAgeMs(500);
    masterRelay.tick(1400, true, true, &bus, proc);
    masterRelay.handleMessage(delayedPayload);
    arp::rtdb::CommandValue injected;
    arp::rtdb::ControlResult masterRefusal = arp::rtdb::ControlResult();
    expect(masterRelay.stats().expiredCommands == 1
               && !db.popCommand(&injected)
               && db.popControlResult(&masterRefusal) && masterRefusal.requestId == 5153
               && masterRefusal.resultCode == 2,
           "relay-expiry: master rejected stale relayed command without injecting into command queue");
    db.close();
}

// P2-5、P2-7 & P3 回归：
// 1. 节点名与 abFlag 完全相同时，StandbyMachine 不得双双宣称胜出；提供不同随机仲裁令牌后收敛为一主一备；
// 2. StandbyPairNode 配置 nodeName == peerName 时直接报错退出码 2；
// 3. ImageSync 拒绝落后于 m_peerEpoch 的旧纪元帧与跳帧，并对超剩余字节的畸形 count 安全拒绝不 OOM。
void testTieBreakAndImageSyncGuards(const QString &suffix)
{
    // 1. 同名配置防双主与随机令牌裁决。
    auto makeIdenticalMachine = []() {
        arp::standby::StandbyMachine *m = new arp::standby::StandbyMachine();
        m->setDeterministicTieBreak(true);
        arp::standby::RtNodeInfo node;
        node.nodeName = QStringLiteral("dup_srv");
        node.abFlag = arp::standby::NumberField::of(0);
        node.hostSlaveProp = 0;
        node.nodeStatus = arp::standby::NumberField::of(arp::standby::NodeStatusOnline);
        node.bDoubleNet = arp::standby::NumberField::of(arp::standby::DoubleNetDual);
        node.card1Status = arp::standby::NumberField::of(arp::standby::CardStatusOnline);
        node.card2Status = arp::standby::NumberField::of(arp::standby::CardStatusOnline);
        m->setLocalNode(node);
        m->setPeerNode(node);
        arp::standby::SysInfoTable sys;
        sys.serverMode = arp::standby::ServerModeDual;
        sys.netMode = arp::standby::NumberField::of(arp::standby::NetModeDual);
        m->setSysInfo(sys);
        return m;
    };
    arp::standby::StandbyMachine *m1 = makeIdenticalMachine();
    arp::standby::StandbyMachine *m2 = makeIdenticalMachine();
    m1->start(1000);
    m2->start(1000);
    m1->markHeartbeat(arp::standby::MachineSideLocal, 1100);
    m1->markHeartbeat(arp::standby::MachineSidePeer, 1100);
    m2->markHeartbeat(arp::standby::MachineSideLocal, 1100);
    m2->markHeartbeat(arp::standby::MachineSidePeer, 1100);
    m1->tick(1100);
    m2->tick(1100);
    expect(!(m1->localRole() == arp::standby::RoleMaster
             && m2->localRole() == arp::standby::RoleMaster),
           "tie-break: identical config without nonces never elects dual master");

    m1->setTieBreakNonces(1001u, 2002u);
    m2->setTieBreakNonces(2002u, 1001u);
    m1->tick(1200);
    m2->tick(1200);
    expect(m1->localRole() == arp::standby::RoleMaster
               && m2->localRole() == arp::standby::RoleStandby,
           "tie-break: distinct tie-break nonces converge identical config to 1 master + 1 standby");
    delete m1;
    delete m2;

    // 2. StandbyPairNode 显式配置相同本机名与对端名时 fail-fast 退出码 2。
    QProcess dupProc;
    dupProc.start(QCoreApplication::applicationFilePath(),
                  QStringList()
                      << QStringLiteral("--node")
                      << QStringLiteral("--instance") << (QStringLiteral("arpreg_dup_") + suffix)
                      << QStringLiteral("--name") << QStringLiteral("same_host")
                      << QStringLiteral("--peer-name") << QStringLiteral("same_host"));
    expect(dupProc.waitForFinished(5000) && dupProc.exitStatus() == QProcess::NormalExit
               && dupProc.exitCode() == 2,
           "tie-break: StandbyPairNode fails fast with exit code 2 when nodeName == peerName");

    // 3. ImageSync 拒绝旧纪元回退与畸形大 count 防 OOM。
    arp::rtdb::RtdbMng &db = arp::rtdb::RtdbMng::instance();
    arp::rtdb::Capacity cap;
    cap.analogPoints = 16;
    cap.digitalPoints = 16;
    cap.powerPoints = 16;
    const std::string syncInst = (QStringLiteral("arpreg_img_") + suffix).toStdString();
    expect(db.createShared(syncInst, cap) == arp::rtdb::kOk,
           "image-sync-guard: created isolated shared segment");

    arp::netbus::NetBus bus;
    const QString proc = QStringLiteral("img_guard");
    bus.registerProcess(proc, arp::netbus::kBusTcp);
    std::vector<qint64> ids;
    ids.push_back(1);

    // 主机纪元 10 生成帧（点 1 = 42.0）。
    arp::rtdb::AnalogValue v10 = {1, 42.0, 0, 1700000010000LL, 0};
    db.updateYcImage(v10);
    arp::standby::ImageSync master10;
    master10.setIds(arp::standby::ImageAnalog, ids);
    master10.becomeMaster(10u);
    master10.masterTick(1000, &bus, proc);
    QByteArray frameEpoch10;
    arp::netbus::Message msg;
    while (bus.receive(proc, arp::netbus::kBusTcp, &msg)) {
        if (msg.payload.size() >= 2 && msg.payload.at(0) == 'I'
            && msg.payload.at(1) == arp::standby::ImageSync::kTagData) {
            frameEpoch10 = msg.payload;
        }
    }

    // 旧纪元 5 生成帧（点 1 = 999.0）。
    arp::rtdb::AnalogValue v5 = {1, 999.0, 0, 1700000005000LL, 0};
    db.updateYcImage(v5);
    arp::standby::ImageSync master5;
    master5.setIds(arp::standby::ImageAnalog, ids);
    master5.becomeMaster(5u);
    master5.masterTick(1000, &bus, proc);
    QByteArray frameEpoch5;
    while (bus.receive(proc, arp::netbus::kBusTcp, &msg)) {
        if (msg.payload.size() >= 2 && msg.payload.at(0) == 'I'
            && msg.payload.at(1) == arp::standby::ImageSync::kTagData) {
            frameEpoch5 = msg.payload;
        }
    }
    expect(!frameEpoch10.isEmpty() && !frameEpoch5.isEmpty(),
           "image-sync-guard: generated valid frames for epoch 10 and stale epoch 5");

    // 备机先收纪元 10，再收旧纪元 5：旧纪元帧必须被拒绝，不得覆盖 42.0。
    arp::rtdb::AnalogValue zero = {1, 0.0, 0, 0, 0};
    db.updateYcImage(zero);
    arp::standby::ImageSync standby;
    standby.setIds(arp::standby::ImageAnalog, ids);
    standby.becomeStandby();
    standby.handleMessage(frameEpoch10, false, 1000, &bus, proc);
    arp::rtdb::AnalogValue after10 = arp::rtdb::AnalogValue();
    expect(db.readYc(1, &after10) && after10.REALVALUE == 42.0
               && standby.stats().epochsSeen == 1 && standby.stats().framesApplied == 1,
           "image-sync-guard: epoch 10 applied cleanly");

    standby.handleMessage(frameEpoch5, false, 1100, &bus, proc);
    arp::rtdb::AnalogValue after5 = arp::rtdb::AnalogValue();
    expect(db.readYc(1, &after5) && after5.REALVALUE == 42.0
               && standby.stats().epochsSeen == 1 && standby.stats().framesApplied == 1,
           "image-sync-guard: stale epoch 5 frame rejected without overwriting newer image");

    // 构造畸形帧：'I' + kTagData + kKindDelta(1) + epoch=10 + seq=2 + sections=1 + table=0 + count=50000000，无记录载荷。
    QByteArray malformed;
    malformed.append('I');
    malformed.append(arp::standby::ImageSync::kTagData);
    malformed.append(static_cast<char>(1));  // kKindDelta
    auto putU64Le = [](QByteArray *out, quint64 v) {
        for (int i = 0; i < 8; ++i) {
            out->append(static_cast<char>((v >> (8 * i)) & 0xffu));
        }
    };
    putU64Le(&malformed, 10u);  // epoch
    putU64Le(&malformed, 2u);   // next seq
    malformed.append(static_cast<char>(1));  // sections = 1
    malformed.append(static_cast<char>(0));  // table = ImageAnalog
    quint64 hugeCount = 50000000u;
    while (hugeCount >= 0x80u) {
        malformed.append(static_cast<char>((hugeCount & 0x7fu) | 0x80u));
        hugeCount >>= 7;
    }
    malformed.append(static_cast<char>(hugeCount));

    standby.handleMessage(malformed, false, 1200, &bus, proc);
    expect(standby.stats().framesApplied == 1,
           "image-sync-guard: malformed oversized-count frame safely rejected without OOM");
    db.close();
}

arp::dbmodify::OnlineModifyBatch makeModifyBatch(const QString &tag, qint64 recordId)
{
    arp::dbmodify::OnlineModifyBatch batch;
    batch.modifyContent = arp::dbmodify::Nullable<QString>::from(tag);
    batch.saveHistory = 1;
    batch.modifyUser = QStringLiteral("stdby01");
    batch.saveUser = QStringLiteral("stdby01");
    batch.indexType = 1;
    arp::dbmodify::OnlineModifyItem item;
    item.tableType = 1;
    item.tableId = 1;
    item.recordId = recordId;
    item.modifyType = 2;
    item.dbType = 1;
    item.contentBefore = arp::dbmodify::Nullable<QString>::from(QStringLiteral("old"));
    item.contentAfter = arp::dbmodify::Nullable<QString>::from(tag);
    batch.items.push_back(item);
    return batch;
}

bool startLoopbackNetBusPair(arp::netbus::NetBus *busA, arp::netbus::NetBus *busB,
                             const QString &proc)
{
    QTcpServer probeA;
    QTcpServer probeB;
    if (!probeA.listen(QHostAddress::LocalHost, 0) || !probeB.listen(QHostAddress::LocalHost, 0)) {
        return false;
    }
    const int portA = static_cast<int>(probeA.serverPort());
    const int portB = static_cast<int>(probeB.serverPort());
    probeA.close();
    probeB.close();
    const QString lo = QHostAddress(QHostAddress::LocalHost).toString();
    busA->registerProcess(proc, arp::netbus::kBusTcp);
    busB->registerProcess(proc, arp::netbus::kBusTcp);
    busA->setLayout(arp::netbus::kNetLayoutSingleA);
    busB->setLayout(arp::netbus::kNetLayoutSingleA);
    arp::netbus::TransportParams pa;
    pa.planes[0].configured = true;
    pa.planes[0].localAddress = lo;
    pa.planes[0].localPort = portA;
    pa.planes[0].peerAddress = lo;
    pa.planes[0].peerPort = portB;
    pa.heartbeatMs = 100;
    arp::netbus::TransportParams pb;
    pb.planes[0].configured = true;
    pb.planes[0].localAddress = lo;
    pb.planes[0].localPort = portB;
    pb.planes[0].peerAddress = lo;
    pb.planes[0].peerPort = portA;
    pb.heartbeatMs = 100;
    if (!busA->startTransport(pa) || !busB->startTransport(pb)) {
        return false;
    }
    return waitUntil([&]() {
        return busA->transportConnected(arp::netbus::kBusTcp, arp::netbus::kNetA)
               && busB->transportConnected(arp::netbus::kBusTcp, arp::netbus::kNetA)
               && busA->planeUp(arp::netbus::kBusTcp, arp::netbus::kNetA)
               && busB->planeUp(arp::netbus::kBusTcp, arp::netbus::kNetA);
    }, 5000);
}

QVector<arp::dbsync::NodeRoleRecord> makePrimaryStandbyRoles()
{
    QVector<arp::dbsync::NodeRoleRecord> roles(2);
    roles[0].nodeId = 1;
    roles[0].hostSlaveProp = 1;
    roles[0].mainSlaveStatus = arp::dbsync::OptInt::of(1);
    roles[1].nodeId = 2;
    roles[1].hostSlaveProp = 2;
    roles[1].mainSlaveStatus = arp::dbsync::OptInt::of(2);
    return roles;
}

void pumpModifySyncPair(arp::standby::ModifySync *primary, arp::standby::ModifySync *standby,
                        arp::netbus::NetBus *busP, arp::netbus::NetBus *busS, const QString &proc,
                        qint64 *simNowMs, const std::function<bool()> &done, int maxRounds)
{
    for (int round = 0; round < maxRounds && !done(); ++round) {
        QCoreApplication::processEvents();
        *simNowMs += 200;
        arp::netbus::Message msg;
        while (busP->receive(proc, arp::netbus::kBusTcp, &msg)) {
            primary->handleMessage(msg.payload, *simNowMs, busP, proc);
        }
        while (busS->receive(proc, arp::netbus::kBusTcp, &msg)) {
            standby->handleMessage(msg.payload, *simNowMs, busS, proc);
        }
        primary->tick(*simNowMs, busP, proc);
        standby->tick(*simNowMs, busS, proc);
        QCoreApplication::processEvents();
        QThread::msleep(20);
    }
}

void testModifySyncStdb01Regressions(const QString &dir, const QString &driverPath,
                                     const QString &schemaPath, const QString &suffix)
{
    const QVector<arp::dbsync::NodeRoleRecord> roles = makePrimaryStandbyRoles();

    // 故障类 (a)：隔离期产生更高版本号的备机归队后，严禁反向覆写主机；主机强制全量重置备机。
    {
        arp::netbus::NetBus busP;
        arp::netbus::NetBus busS;
        const QString proc = QStringLiteral("stdby01_a_") + suffix;
        expect(startLoopbackNetBusPair(&busP, &busS, proc),
               "stdby01(a): loopback NetBus pair connected");

        arp::dbmodify::ModifyServer primaryServer;
        arp::dbmodify::ModifyServer standbyServer;
        expect(primaryServer.commit(makeModifyBatch(QStringLiteral("primary-v1"), 11)).ok
                   && primaryServer.commit(makeModifyBatch(QStringLiteral("primary-v2"), 12)).ok,
               "stdby01(a): primary committed authoritative v1..v2");
        expect(standbyServer.commit(makeModifyBatch(QStringLiteral("rogue-v1"), 21)).ok
                   && standbyServer.commit(makeModifyBatch(QStringLiteral("rogue-v2"), 22)).ok
                   && standbyServer.commit(makeModifyBatch(QStringLiteral("rogue-v3"), 23)).ok
                   && standbyServer.commit(makeModifyBatch(QStringLiteral("rogue-v4"), 24)).ok,
               "stdby01(a): isolated standby accumulated rogue v1..v4");

        arp::standby::ModifySync primarySync(&primaryServer);
        arp::standby::ModifySync standbySync(&standbyServer);
        primarySync.setRoles(roles, 1);
        standbySync.setRoles(roles, 2);

        qint64 simNow = 1000;
        pumpModifySyncPair(&primarySync, &standbySync, &busP, &busS, proc, &simNow,
                           [&]() {
                               return standbyServer.currentVersion() == 2
                                   && standbySync.stats().checkedVersion == 2
                                   && standbySync.stats().channelEqual == 1;
                           },
                           80);

        expect(primaryServer.currentVersion() == 2 && primarySync.stats().snapshotsApplied == 0
                   && primarySync.stats().resetsApplied == 0
                   && primarySync.stats().resetsSent >= 1,
               "stdby01(a): primary stayed at authoritative v2 and was never overwritten by standby");
        expect(standbyServer.currentVersion() == 2 && standbySync.stats().resetsApplied >= 1
                   && standbySync.resetGeneration() >= 1
                   && standbySync.stats().checkedVersion == 2
                   && standbySync.stats().channelEqual == 1,
               "stdby01(a): rogue v4 standby reset to primary v2 via resetToSnapshot");
        const arp::dbmodify::VersionSyncSnapshot pAll = primaryServer.syncAfter(0).snapshot;
        const arp::dbmodify::VersionSyncSnapshot sAll = standbyServer.syncAfter(0).snapshot;
        expect(arp::dbsync::versionChannelsEqual(arp::standby::ModifySync::channelOf(pAll),
                                                 arp::standby::ModifySync::channelOf(sAll))
                   && arp::standby::ModifyLogStore::snapshotsMatch(pAll, sAll),
               "stdby01(a): primary and standby histories and details are byte-for-byte aligned");

        // 验证主机后续提交 v3 不受阻塞且正常同步到备机。
        simNow += 200;
        const arp::dbmodify::CommitResult c3 = primarySync.commit(
            makeModifyBatch(QStringLiteral("primary-v3"), 13), simNow, &busP, proc);
        expect(c3.ok && c3.version == 3,
               "stdby01(a): primary commit v3 succeeds immediately after reset");
        pumpModifySyncPair(&primarySync, &standbySync, &busP, &busS, proc, &simNow,
                           [&]() {
                               return standbyServer.currentVersion() == 3
                                   && standbySync.stats().checkedVersion == 3
                                   && standbySync.stats().channelEqual == 1;
                           },
                           80);
        expect(standbyServer.currentVersion() == 3 && standbySync.stats().channelEqual == 1,
               "stdby01(a): standby catches up to primary v3 cleanly");

        // 边界情形：主机停在 v0，孤立备机有 v2 -> 备机必须被重置回 v0。
        arp::dbmodify::ModifyServer emptyPrimary;
        arp::dbmodify::ModifyServer aheadStandby;
        expect(aheadStandby.commit(makeModifyBatch(QStringLiteral("orphan-v1"), 31)).ok
                   && aheadStandby.commit(makeModifyBatch(QStringLiteral("orphan-v2"), 32)).ok,
               "stdby01(a): seeded v0-primary vs v2-standby");
        arp::standby::ModifySync emptyPrimarySync(&emptyPrimary);
        arp::standby::ModifySync aheadStandbySync(&aheadStandby);
        emptyPrimarySync.setRoles(roles, 1);
        aheadStandbySync.setRoles(roles, 2);
        arp::netbus::Message drain;
        while (busP.receive(proc, arp::netbus::kBusTcp, &drain)) {
        }
        while (busS.receive(proc, arp::netbus::kBusTcp, &drain)) {
        }
        simNow += 1000;
        pumpModifySyncPair(&emptyPrimarySync, &aheadStandbySync, &busP, &busS, proc, &simNow,
                           [&]() {
                               return aheadStandby.currentVersion() == 0
                                   && aheadStandbySync.stats().checkedVersion == 0
                                   && aheadStandbySync.stats().channelEqual == 1;
                           },
                           80);
        expect(emptyPrimary.currentVersion() == 0 && aheadStandby.currentVersion() == 0
                   && aheadStandbySync.stats().resetsApplied >= 1
                   && aheadStandbySync.stats().channelEqual == 1,
               "stdby01(a): v0 primary resets v2 standby back to v0 cleanly");

        busP.stopTransport();
        busS.stopTransport();
    }

    // 故障类 (b)：同版本号但内容分叉后，不得因 checkedVersion == local 永久停检，必须触发 resetToSnapshot 恢复一致。
    {
        arp::netbus::NetBus busP;
        arp::netbus::NetBus busS;
        const QString proc = QStringLiteral("stdby01_b_") + suffix;
        expect(startLoopbackNetBusPair(&busP, &busS, proc),
               "stdby01(b): loopback NetBus pair connected");

        arp::dbmodify::ModifyServer primaryServer;
        arp::dbmodify::ModifyServer standbyServer;
        for (int v = 1; v <= 3; ++v) {
            expect(primaryServer.commit(
                       makeModifyBatch(QStringLiteral("auth-v%1").arg(v), 100 + v)).ok,
                   "stdby01(b): primary commit");
            expect(standbyServer.commit(
                       makeModifyBatch(QStringLiteral("fork-v%1").arg(v), 200 + v)).ok,
                   "stdby01(b): diverged standby commit at identical version");
        }
        expect(primaryServer.currentVersion() == 3 && standbyServer.currentVersion() == 3,
               "stdby01(b): both sides start at identical version 3 with diverged content");

        arp::standby::ModifySync primarySync(&primaryServer);
        arp::standby::ModifySync standbySync(&standbyServer);
        primarySync.setRoles(roles, 1);
        standbySync.setRoles(roles, 2);

        qint64 simNow = 1000;
        pumpModifySyncPair(&primarySync, &standbySync, &busP, &busS, proc, &simNow,
                           [&]() {
                               return standbySync.stats().resetsApplied >= 1
                                   && standbySync.stats().checkedVersion == 3
                                   && standbySync.stats().channelEqual == 1;
                           },
                           100);

        const arp::dbmodify::VersionSyncSnapshot pAll = primaryServer.syncAfter(0).snapshot;
        const arp::dbmodify::VersionSyncSnapshot sAll = standbyServer.syncAfter(0).snapshot;
        expect(standbySync.stats().checks >= 2 && standbySync.stats().resetsApplied >= 1
                   && standbySync.stats().checkedVersion == 3
                   && standbySync.stats().channelEqual == 1
                   && arp::standby::ModifyLogStore::snapshotsMatch(pAll, sAll),
               "stdby01(b): same-version divergence cleared checkedVersion deadlock and recovered "
               "via resetToSnapshot");
        busP.stopTransport();
        busS.stopTransport();
    }

    // 故障类 (c)：同版号 v+1 并发冲突（ModifyLogStore 冲突检测与全量原子覆写 + 双进程 StandbyPairNode 并发提交与外库写竞争）。
    if (driverPath.isEmpty() || schemaPath.isEmpty()) {
        return;
    }
    {
        const QString iniConflict = QDir(dir).filePath(QStringLiteral("stdby01_c1.ini"));
        const QString dbConflict = QDir(dir).filePath(QStringLiteral("stdby01_c1.sqlite"));
        expect(createSqliteEventDb(iniConflict, dbConflict, driverPath, schemaPath),
               "stdby01(c1): created sqlite db");

        arp::db::Database storeDb;
        arp::standby::ModifyLogStore store;
        store.configure(&storeDb, iniConflict);

        arp::dbmodify::ModifyServer authServer;
        expect(store.load(&authServer, 100), "stdby01(c1): store initial load ok");
        expect(authServer.commit(makeModifyBatch(QStringLiteral("base-v1"), 1)).ok,
               "stdby01(c1): committed base v1");
        const arp::dbmodify::VersionSyncSnapshot delta1 = authServer.syncAfter(0).snapshot;
        expect(store.flushDelta(delta1, 200) == arp::standby::ModifyLogStore::FlushOutcome::Written,
               "stdby01(c1): flushed base v1");

        // 模拟并发 v+1：外部组态工具向库写入 v2 ("tool-v2")，同时主线程内存提交不同的 v2 ("main-v2")。
        arp::db::Database toolDb;
        QString err;
        expect(toolDb.loadFromIni(iniConflict, &err) && toolDb.open(&err),
               "stdby01(c1): tool db opened");
        arp::operate::OnlineModifyRequest req;
        req.summary = QStringLiteral("tool-v2");
        req.modifyUser = QStringLiteral("tool");
        req.saveUser = QStringLiteral("tool");
        req.source = arp::operate::OnlineModifySourceDbConfig;
        req.changes.append(arp::operate::OnlineModifyChange::update(QStringLiteral("RTANALOG"), 999));
        arp::operate::OnlineModifyLog toolLog(&toolDb);
        qint64 toolVer = 0;
        expect(toolLog.commit(req, &toolVer, &err) && toolVer == 2,
               "stdby01(c1): external tool concurrently committed v2 to sqlite");
        toolDb.close();

        expect(authServer.commit(makeModifyBatch(QStringLiteral("main-v2"), 2)).ok
                   && authServer.currentVersion() == 2,
               "stdby01(c1): main thread concurrently committed authoritative v2 in memory");
        const arp::dbmodify::VersionSyncSnapshot delta2 = authServer.syncAfter(1).snapshot;
        expect(store.flushDelta(delta2, 300)
                   == arp::standby::ModifyLogStore::FlushOutcome::ConflictNeedRewrite,
               "stdby01(c1): flushDelta detected concurrent same-version DB conflict instead of "
               "silently dropping");
        expect(store.rewriteSnapshot(authServer.syncAfter(0).snapshot, 400),
               "stdby01(c1): rewriteSnapshot atomically overwrote DB with authoritative v1..v2");
        storeDb.close();

        // 用全新 ModifyServer 从库重载，验证库内容严格等于内存权威态（"main-v2"）。
        arp::db::Database verifyDb;
        arp::standby::ModifyLogStore verifyStore;
        verifyStore.configure(&verifyDb, iniConflict);
        arp::dbmodify::ModifyServer reloaded;
        expect(verifyStore.load(&reloaded, 500) && reloaded.currentVersion() == 2,
               "stdby01(c1): reloaded rewritten DB cleanly to v2");
        expect(arp::standby::ModifyLogStore::snapshotsMatch(authServer.syncAfter(0).snapshot,
                                                            reloaded.syncAfter(0).snapshot),
               "stdby01(c1): rewritten DB matches authoritative memory state without bidirectional drop");
        verifyDb.close();
    }

    // 故障类 (c2)：真实双进程 StandbyPairNode，同时向主机内存发 PairCommandCommitTestModify 与向主库外部写同一版号 v+1。
    {
        const QString iniA = QDir(dir).filePath(QStringLiteral("stdby01_c2_a.ini"));
        const QString dbA = QDir(dir).filePath(QStringLiteral("stdby01_c2_a.sqlite"));
        const QString iniB = QDir(dir).filePath(QStringLiteral("stdby01_c2_b.ini"));
        const QString dbB = QDir(dir).filePath(QStringLiteral("stdby01_c2_b.sqlite"));
        expect(createSqliteEventDb(iniA, dbA, driverPath, schemaPath)
                   && createSqliteEventDb(iniB, dbB, driverPath, schemaPath),
               "stdby01(c2): initialized pair sqlite databases");

        const int base = allocateBasePort(4);
        const int portA1 = base;
        const int portA2 = base + 1;
        const int portB1 = base + 2;
        const int portB2 = base + 3;
        expect(base > 0, "stdby01(c2): allocated free loopback ports");

        const QString instA = QStringLiteral("arpreg_c2a_") + suffix;
        const QString instB = QStringLiteral("arpreg_c2b_") + suffix;
        const QString statusA = QDir(dir).filePath(QStringLiteral("stdby01_c2_a.json"));
        const QString statusB = QDir(dir).filePath(QStringLiteral("stdby01_c2_b.json"));
        const QString busName = QStringLiteral("stdby01_c2_") + suffix;

        QProcess nodeA;
        QProcess nodeB;
        const auto startPairNode = [&](QProcess *proc, const QString &inst, const QString &name,
                                       const QString &peer, int hostProp, int peerProp, int la,
                                       int pa, int lb, int pb, const QString &stFile,
                                       const QString &ini) {
            proc->setProcessChannelMode(QProcess::MergedChannels);
            proc->start(QCoreApplication::applicationFilePath(),
                        QStringList()
                            << QStringLiteral("--node")
                            << QStringLiteral("--instance") << inst
                            << QStringLiteral("--name") << name
                            << QStringLiteral("--peer-name") << peer
                            << QStringLiteral("--master-name") << QStringLiteral("node_a")
                            << QStringLiteral("--host-prop") << QString::number(hostProp)
                            << QStringLiteral("--peer-prop") << QString::number(peerProp)
                            << QStringLiteral("--port-local-a") << QString::number(la)
                            << QStringLiteral("--port-peer-a") << QString::number(pa)
                            << QStringLiteral("--port-local-b") << QString::number(lb)
                            << QStringLiteral("--port-peer-b") << QString::number(pb)
                            << QStringLiteral("--points") << QStringLiteral("16")
                            << QStringLiteral("--status-file") << stFile
                            << QStringLiteral("--db-config") << ini
                            << QStringLiteral("--bus-name") << busName
                            << QStringLiteral("--start-wait-ms") << QStringLiteral("1200"));
        };
        startPairNode(&nodeA, instA, QStringLiteral("node_a"), QStringLiteral("node_b"), 1, 2,
                      portA1, portB1, portA2, portB2, statusA, iniA);
        startPairNode(&nodeB, instB, QStringLiteral("node_b"), QStringLiteral("node_a"), 2, 1,
                      portB1, portA1, portB2, portA2, statusB, iniB);

        const auto readModify = [](const QString &path, qint64 *ver, qint64 *persisted,
                                   qint64 *checked, int *eq, int *storeFail, bool *ready) {
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly)) {
                return false;
            }
            const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
            if (!doc.isObject()) {
                return false;
            }
            const QJsonObject mod = doc.object().value(QStringLiteral("modify")).toObject();
            *ver = mod.value(QStringLiteral("version")).toString(QStringLiteral("-1")).toLongLong();
            *persisted
                = mod.value(QStringLiteral("persistedVersion")).toString(QStringLiteral("-1")).toLongLong();
            *checked
                = mod.value(QStringLiteral("checkedVersion")).toString(QStringLiteral("-1")).toLongLong();
            *eq = mod.value(QStringLiteral("channelEqual")).toInt(-1);
            *storeFail = mod.value(QStringLiteral("storeFailures")).toInt(-1);
            *ready = mod.value(QStringLiteral("storeReady")).toBool(false);
            return true;
        };

        expect(waitUntil([&]() {
                   const NodeStatus sa = readStatus(statusA);
                   const NodeStatus sb = readStatus(statusB);
                   qint64 va = -1, pa = -1, ca = -1, vb = -1, pb = -1, cb = -1;
                   int ea = -1, fa = -1, eb = -1, fb = -1;
                   bool ra = false, rb = false;
                   return sa.valid && sb.valid && sa.role == 1 && sb.role == 2
                       && readModify(statusA, &va, &pa, &ca, &ea, &fa, &ra)
                       && readModify(statusB, &vb, &pb, &cb, &eb, &fb, &rb) && ra && rb;
               }, kWaitMs),
               "stdby01(c2): live pair converged as node_a master, node_b standby with stores ready");

        const auto sendCommitCmd = [](const QString &inst) {
            arp::rtdb::RtdbMng &rt = arp::rtdb::RtdbMng::instance();
            if (rt.attachShared(inst.toStdString()) != arp::rtdb::kOk) {
                return false;
            }
            arp::rtdb::CommandValue cmd;
            std::memset(&cmd, 0, sizeof(cmd));
            cmd.CTRLSIGNALID = arp::standby::PairCommandCommitTestModify;
            cmd.SETTINGVALUE = 2.0;
            cmd.OPERTYPE = 16;
            cmd.controlStep = arp::standby::kNodeCommandStep;
            const bool ok = rt.writeCommand(cmd) == arp::rtdb::kOk;
            rt.close();
            return ok;
        };

        // 先提交 v1 建立基线并对齐。
        expect(sendCommitCmd(instA), "stdby01(c2): queued baseline commit v1 on master");
        expect(waitUntil([&]() {
                   qint64 va = -1, pa = -1, ca = -1, vb = -1, pb = -1, cb = -1;
                   int ea = -1, fa = -1, eb = -1, fb = -1;
                   bool ra = false, rb = false;
                   return readModify(statusA, &va, &pa, &ca, &ea, &fa, &ra)
                       && readModify(statusB, &vb, &pb, &cb, &eb, &fb, &rb)
                       && va == 1 && pa == 1 && vb == 1 && pb == 1 && cb == 1 && eb == 1;
               }, kWaitMs),
               "stdby01(c2): baseline v1 aligned on both nodes and databases");

        // 同时向主库写入外部工具版本 v2 与向主机节点队列发 PairCommandCommitTestModify（竞态产生同版号 v+1）。
        {
            arp::db::Database toolDb;
            QString err;
            expect(toolDb.loadFromIni(iniA, &err) && toolDb.open(&err),
                   "stdby01(c2): opened master db for concurrent tool commit");
            arp::operate::OnlineModifyRequest req;
            req.summary = QStringLiteral("concurrent-tool-v2");
            req.modifyUser = QStringLiteral("tool");
            req.saveUser = QStringLiteral("tool");
            req.source = arp::operate::OnlineModifySourceDbConfig;
            req.changes.append(
                arp::operate::OnlineModifyChange::update(QStringLiteral("RTANALOG"), 777));
            arp::operate::OnlineModifyLog toolLog(&toolDb);
            qint64 toolVer = 0;
            bool committed = false;
            for (int attempt = 0; attempt < 20; ++attempt) {
                if (toolLog.commit(req, &toolVer, &err)) {
                    committed = true;
                    break;
                }
                QThread::msleep(50);
            }
            expect(committed && toolVer == 2,
                   "stdby01(c2): external tool wrote concurrent v2 to master db");
            toolDb.close();
        }
        expect(sendCommitCmd(instA), "stdby01(c2): concurrently queued node commit on master");

        // 无论顺序如何（串行化成 v2+v3，还是同版号冲突重写收敛到 v2），双机内存与双库必须最终严格一致、零停滞。
        qint64 finalVer = -1;
        expect(waitUntil([&]() {
                   qint64 va = -1, pa = -1, ca = -1, vb = -1, pb = -1, cb = -1;
                   int ea = -1, fa = -1, eb = -1, fb = -1;
                   bool ra = false, rb = false;
                   if (!readModify(statusA, &va, &pa, &ca, &ea, &fa, &ra)
                       || !readModify(statusB, &vb, &pb, &cb, &eb, &fb, &rb)) {
                       return false;
                   }
                   if (va >= 2 && va == pa && vb == va && pb == va && cb == va && eb == 1
                       && fa == 0 && fb == 0) {
                       finalVer = va;
                       return true;
                   }
                   return false;
               }, kWaitMs),
               "stdby01(c2): concurrent v+1 race converged cleanly across both nodes and DBs");

        stopNodeProcess(&nodeA, instA);
        stopNodeProcess(&nodeB, instB);

        // 离线重载两库核对：双库改库日志与版本通道逐行一致。
        arp::db::Database checkDbA;
        arp::db::Database checkDbB;
        arp::standby::ModifyLogStore checkStoreA;
        arp::standby::ModifyLogStore checkStoreB;
        checkStoreA.configure(&checkDbA, iniA);
        checkStoreB.configure(&checkDbB, iniB);
        arp::dbmodify::ModifyServer srvA;
        arp::dbmodify::ModifyServer srvB;
        expect(checkStoreA.load(&srvA, 100) && checkStoreB.load(&srvB, 100)
                   && srvA.currentVersion() == finalVer && srvB.currentVersion() == finalVer
                   && arp::standby::ModifyLogStore::snapshotsMatch(srvA.syncAfter(0).snapshot,
                                                                   srvB.syncAfter(0).snapshot),
               "stdby01(c2): both sqlite databases hold identical authoritative logs after race");
        checkDbA.close();
        checkDbB.close();
    }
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
    testRelayRetryAndExpiry(suffix);
    testTieBreakAndImageSyncGuards(suffix);
    testEventSyncCollision(dir.path(), driverPath, schemaPath);
    testModifySyncStdb01Regressions(dir.path(), driverPath, schemaPath, suffix);

    std::printf("%s: %s (%d checks, %d failed)\n", kProgram,
                g_failures == 0 ? "PASS" : "FAIL", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
