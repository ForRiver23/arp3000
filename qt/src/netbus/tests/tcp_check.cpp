// arp_netbus_tcp_check：双平面真实传输自检（ctest 名 netbus_tcp）。返回 0 表示通过。总时限 30 秒。
//
// 同一进程内起两个节点，A、B 两平面都绑回环地址、各用不同端口，依次验证：
//   1. 双平面建连，TCP 与 UDP 都能收发；
//   2. 同一报文经 A、B 各发一份，接收端只交付一次，另一份计入去重丢弃；
//   3. 断开 A 平面后报文继续经 B 送达，一条不丢，A 平面不再写出；
//   4. A 平面插回后自动重连，回到双网；
//   5. 对端 A 平面端口有应答却不回心跳，保活超时触发切网，套接字仍连着；
//   6. 与子进程（--child 模式，即本程序自己）跨进程收发。
// 地址统一用 QHostAddress::LocalHost，代码里不写 IP 字面量。

#include "arp/netbus/net_bus.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QHostAddress>
#include <QList>
#include <QNetworkProxy>
#include <QProcess>
#include <QRandomGenerator>
#include <QSet>
#include <QStringList>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QUdpSocket>

#include <cstddef>
#include <cstdio>
#include <functional>

namespace {

namespace netbus = arp::netbus;

const char kProgramName[] = "arp_netbus_tcp_check";
const char kProgramVersion[] = "2.01beta";
const char kChildFlag[] = "--child";
const int kBudgetMs = 30000;
const int kHeartbeatMs = 200;
const int kMessageCount = 20;
// 自检隔离：端口段每次运行随机选取，不写死（见 CLAUDE.md「自检隔离」）。
// 同机多个 worktree 会同时跑 ctest，写死的端口会互相撞上。
// 只在临时端口范围以下选（Linux 缺省 32768 起，Windows 49152 起）：别的进程的出站连接
// 不会占到这一段，子进程绑定前的空档里端口也不会被抢走。
const int kPortSpan = 16;
const int kPortFirst = 20000;
const int kPortLast = 32000;
int g_basePort = 0;

QElapsedTimer g_clock;
int g_failures = 0;

QObject& appGuardObject() {
    static QObject guard;
    return guard;
}

// QTextStream 与 QCommandLineParser 都按本地编码写，中文 Windows 上是 GBK。这里自己按 UTF-8 写。
void printUtf8(FILE* stream, const QString& text) {
    const QByteArray bytes = text.toUtf8();
    std::fwrite(bytes.constData(), 1, static_cast<std::size_t>(bytes.size()), stream);
}

void say(FILE* stream, const QString& text) {
    printUtf8(stream, text + QLatin1Char('\n'));
}

QString utf8(const char* text) {
    return QString::fromUtf8(text);
}

QString ascii(const char* text) {
    return QString::fromLatin1(text);
}

QString rtdbName() {
    return ascii("rtdb");
}

QString calcName() {
    return ascii("calc");
}

bool overBudget() {
    return g_clock.elapsed() > kBudgetMs;
}

// 最多等 timeoutMs 毫秒，等待期间处理事件，套接字回调才会跑。条件满足返回 true。
bool waitUntil(const std::function<bool()>& ready, int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    for (;;) {
        if (ready()) {
            return true;
        }
        if (timer.elapsed() >= timeoutMs || overBudget()) {
            return false;
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(5);
    }
}

void expect(bool condition, const QString& what) {
    if (condition) {
        say(stdout, utf8("  通过  ") + what);
        return;
    }
    ++g_failures;
    say(stderr, ascii(kProgramName) + utf8(": 未通过: ") + what);
}

QString loopback() {
    return QHostAddress(QHostAddress::LocalHost).toString();
}

int port(int offset) {
    return g_basePort + offset;
}

// 找一段回环上 TCP 与 UDP 都能绑的连续端口。找不到返回 -1。
int allocateBasePort() {
    const QHostAddress host(QHostAddress::LocalHost);
    for (int attempt = 0; attempt < 64; ++attempt) {
        const int base = QRandomGenerator::global()->bounded(kPortFirst, kPortLast - kPortSpan);
        bool allFree = true;
        for (int offset = 0; offset < kPortSpan && allFree; ++offset) {
            const quint16 candidate = static_cast<quint16>(base + offset);
            QTcpServer tcp;
            QUdpSocket udp;
            allFree = tcp.listen(host, candidate) && udp.bind(host, candidate);
        }
        if (allFree) {
            return base;
        }
    }
    return -1;
}

// 一个平面的地址：本端与对端都在回环上，端口由调用方给。
netbus::PlaneAddress plane(int localPort, int peerPort) {
    netbus::PlaneAddress address;
    address.configured = true;
    address.localAddress = loopback();
    address.localPort = localPort;
    address.peerAddress = loopback();
    address.peerPort = peerPort;
    return address;
}

netbus::TransportParams params(int localA, int peerA, int localB, int peerB) {
    netbus::TransportParams config;
    config.planes[0] = plane(localA, peerA);
    config.planes[1] = plane(localB, peerB);
    config.heartbeatMs = kHeartbeatMs;
    return config;
}

void registerNames(netbus::NetBus& node) {
    const netbus::BusKind buses[2] = {netbus::kBusTcp, netbus::kBusUdp};
    for (int i = 0; i < 2; ++i) {
        node.registerProcess(rtdbName(), buses[i]);
        node.registerProcess(calcName(), buses[i]);
    }
}

// TCP、UDP 的 A、B 四条链路都连通且逻辑可用。
bool allConnected(const netbus::NetBus& node) {
    const netbus::BusKind buses[2] = {netbus::kBusTcp, netbus::kBusUdp};
    const netbus::NetPlane planes[2] = {netbus::kNetA, netbus::kNetB};
    for (int b = 0; b < 2; ++b) {
        for (int p = 0; p < 2; ++p) {
            if (!node.transportConnected(buses[b], planes[p]) ||
                !node.planeUp(buses[b], planes[p])) {
                return false;
            }
        }
    }
    return true;
}

int sendBatch(netbus::NetBus& node,
              netbus::BusKind kind,
              const QString& from,
              const QString& to,
              const char* prefix,
              int count) {
    const netbus::NodeEndpoint endpoint = netbus::NodeEndpoint::fieldNamePlaceholder();
    int accepted = 0;
    for (int i = 0; i < count; ++i) {
        const QByteArray payload = QByteArray(prefix) + QByteArray::number(i);
        if (node.send(from, to, kind, endpoint, payload)) {
            ++accepted;
        }
    }
    return accepted;
}

void drain(netbus::NetBus& node,
           netbus::BusKind kind,
           const QString& process,
           QList<QByteArray>* out) {
    netbus::Message message;
    while (node.receive(process, kind, &message)) {
        out->append(message.payload);
    }
}

// got 恰好是 prefix0 .. prefix(count-1) 各一条：没有缺，没有重复，没有多余。
bool isExactSet(const QList<QByteArray>& got, const char* prefix, int count) {
    QSet<QByteArray> seen;
    for (int i = 0; i < got.size(); ++i) {
        seen.insert(got.at(i));
    }
    if (got.size() != count || seen.size() != count) {
        return false;
    }
    for (int i = 0; i < count; ++i) {
        if (!seen.contains(QByteArray(prefix) + QByteArray::number(i))) {
            return false;
        }
    }
    return true;
}

// 等 node 在 kind 上收齐 count 条报文，然后核对恰好是这一批。
bool receiveExact(netbus::NetBus& node, netbus::BusKind kind, const char* prefix, int count) {
    QList<QByteArray> got;
    waitUntil([&]() {
        drain(node, kind, calcName(), &got);
        return got.size() >= count;
    }, 4000);
    drain(node, kind, calcName(), &got);
    return isExactSet(got, prefix, count);
}

// 双平面并行收发与去重：每条报文 A、B 各写一份，接收端交付一次，另一份计入去重丢弃。
void checkParallelAndDedup(netbus::NetBus& x, netbus::NetBus& y, netbus::BusKind kind,
                           const char* prefix, const QString& label) {
    const unsigned long long sentA0 = x.linkCounters(kind, netbus::kNetA).sent;
    const unsigned long long sentB0 = x.linkCounters(kind, netbus::kNetB).sent;
    const unsigned long long recvA0 = y.linkCounters(kind, netbus::kNetA).received;
    const unsigned long long recvB0 = y.linkCounters(kind, netbus::kNetB).received;
    const unsigned long long dupA0 = y.linkCounters(kind, netbus::kNetA).duplicates;
    const unsigned long long dupB0 = y.linkCounters(kind, netbus::kNetB).duplicates;

    const int accepted = sendBatch(x, kind, rtdbName(), calcName(), prefix, kMessageCount);
    expect(accepted == kMessageCount, label + utf8(": 发送 20 条全部被接受"));

    // 第二份副本可能比第一份晚到，等两份都到齐再核对计数。
    const bool counted = waitUntil([&]() {
        const unsigned long long received =
            (y.linkCounters(kind, netbus::kNetA).received - recvA0) +
            (y.linkCounters(kind, netbus::kNetB).received - recvB0);
        const unsigned long long dups =
            (y.linkCounters(kind, netbus::kNetA).duplicates - dupA0) +
            (y.linkCounters(kind, netbus::kNetB).duplicates - dupB0);
        return received == 2ULL * kMessageCount &&
               dups == static_cast<unsigned long long>(kMessageCount);
    }, 3000);
    expect(counted, label + utf8(": A、B 两平面各收到一份副本，另一份被去重丢弃"));
    expect(receiveExact(y, kind, prefix, kMessageCount),
           label + utf8(": 接收端恰好交付 20 条，不重复"));
    expect(x.linkCounters(kind, netbus::kNetA).sent - sentA0 == kMessageCount &&
               x.linkCounters(kind, netbus::kNetB).sent - sentB0 == kMessageCount,
           label + utf8(": A、B 两平面都写出了 20 帧"));
}

// 两条总线的 A 平面都判故障。
bool aDownOnBoth(const netbus::NetBus& node) {
    return !node.planeUp(netbus::kBusTcp, netbus::kNetA) &&
           !node.planeUp(netbus::kBusUdp, netbus::kNetA);
}

// 第 1 至 4 项：双网收发、拔出 A 后经 B 不丢、插回 A 后回到双网。
void runPairScenario() {
    netbus::NetBus x;
    netbus::NetBus y;
    registerNames(x);
    registerNames(y);
    expect(x.startTransport(params(port(0), port(2), port(1), port(3))), "节点 X 真实传输启动");
    expect(y.startTransport(params(port(2), port(0), port(3), port(1))), "节点 Y 真实传输启动");
    expect(waitUntil([&]() { return allConnected(x) && allConnected(y); }, 6000),
           utf8("双平面建连：TCP、UDP 的 A、B 四条链路两端都连通且可用"));

    checkParallelAndDedup(x, y, netbus::kBusTcp, "a", utf8("TCP 双网"));
    checkParallelAndDedup(x, y, netbus::kBusUdp, "b", utf8("UDP 双网"));

    expect(x.disconnectPlane(netbus::kNetA), utf8("X 拔出 A 平面"));
    expect(waitUntil([&]() { return aDownOnBoth(x) && aDownOnBoth(y); }, 3000),
           utf8("A 平面断开后两端 TCP、UDP 的 A 链路都判故障"));
    expect(!x.transportConnected(netbus::kBusTcp, netbus::kNetA), utf8("X 的 TCP A 套接字已关闭"));
    expect(x.roleAgreesWithDualNet() && y.roleAgreesWithDualNet(),
           utf8("单网运行时双网状态与卡、占用字段一致"));

    const unsigned long long tcpSentA = x.linkCounters(netbus::kBusTcp, netbus::kNetA).sent;
    const unsigned long long udpSentA = x.linkCounters(netbus::kBusUdp, netbus::kNetA).sent;
    const int tcpAccepted =
        sendBatch(x, netbus::kBusTcp, rtdbName(), calcName(), "c", kMessageCount);
    const int udpAccepted =
        sendBatch(x, netbus::kBusUdp, rtdbName(), calcName(), "d", kMessageCount);
    expect(tcpAccepted == kMessageCount && udpAccepted == kMessageCount,
           utf8("A 平面断开后 TCP、UDP 发送仍被接受"));
    expect(receiveExact(y, netbus::kBusTcp, "c", kMessageCount),
           utf8("A 平面断开后 TCP 报文经 B 平面送达，一条不丢"));
    expect(receiveExact(y, netbus::kBusUdp, "d", kMessageCount),
           utf8("A 平面断开后 UDP 报文经 B 平面送达，一条不丢"));
    expect(x.linkCounters(netbus::kBusTcp, netbus::kNetA).sent == tcpSentA &&
               x.linkCounters(netbus::kBusUdp, netbus::kNetA).sent == udpSentA,
           utf8("A 平面故障期间不再向 A 写帧"));

    expect(x.connectPlane(netbus::kNetA), utf8("X 插回 A 平面"));
    expect(waitUntil([&]() { return allConnected(x) && allConnected(y); }, 8000),
           utf8("A 平面插回后两端四条链路自动重连并恢复可用"));
    const netbus::DualNetStatus state = x.status();
    expect(state.layout == netbus::kNetLayoutDual && state.bDoubleNet == 1 &&
               state.netMode == netbus::kNetModeDual && state.card1Status == 1 &&
               state.aChannelUsing == 1 && state.bChannelUsing == 1,
           utf8("恢复后回到双网：布局、卡、占用字段都回到双网取值"));
    expect(x.roleAgreesWithDualNet() && y.roleAgreesWithDualNet(),
           utf8("恢复后双网状态与字段一致"));
    checkParallelAndDedup(x, y, netbus::kBusTcp, "e", utf8("恢复后 TCP 双网"));
}

// 第 5 项：对端 A 平面端口有应答却不回心跳，本端 A 因保活超时切网，套接字仍连着。
void runKeepaliveScenario() {
    const QHostAddress host(QHostAddress::LocalHost);
    QTcpServer silentTcp;
    QUdpSocket silentUdp;
    expect(silentTcp.listen(host, static_cast<quint16>(port(6))) &&
               silentUdp.bind(host, static_cast<quint16>(port(6))),
           utf8("对端 A 平面的静默端口就绪（只接收、从不回心跳）"));

    netbus::NetBus peer;
    netbus::NetBus x2;
    registerNames(peer);
    registerNames(x2);
    expect(peer.setLayout(netbus::kNetLayoutSingleB), utf8("对端设为单 B 网，不打开 A 平面"));
    expect(x2.startTransport(params(port(4), port(6), port(5), port(7))), utf8("X2 双网传输启动"));
    expect(peer.startTransport(params(port(6), port(4), port(7), port(5))),
           utf8("对端 B 平面传输启动"));
    expect(waitUntil([&]() {
        return x2.transportConnected(netbus::kBusTcp, netbus::kNetA) &&
               x2.transportConnected(netbus::kBusTcp, netbus::kNetB) &&
               peer.transportConnected(netbus::kBusTcp, netbus::kNetB) &&
               x2.planeUp(netbus::kBusTcp, netbus::kNetB);
    }, 6000), utf8("X2 的 A 平面连上静默端口，B 平面与对端建连"));

    expect(waitUntil([&]() { return !x2.planeUp(netbus::kBusTcp, netbus::kNetA); }, 4000),
           utf8("静默的 A 平面由保活超时判故障"));
    expect(!x2.planeUp(netbus::kBusUdp, netbus::kNetA), utf8("UDP 的 A 链路同样由保活超时判故障"));
    expect(x2.transportConnected(netbus::kBusTcp, netbus::kNetA),
           utf8("超时时 A 套接字仍连着：故障来自保活，不是断线"));
    expect(x2.planeUp(netbus::kBusTcp, netbus::kNetB) && x2.planeUp(netbus::kBusUdp, netbus::kNetB),
           utf8("B 平面不受影响，仍可用"));

    const unsigned long long tcpSentA = x2.linkCounters(netbus::kBusTcp, netbus::kNetA).sent;
    const int accepted =
        sendBatch(x2, netbus::kBusTcp, rtdbName(), calcName(), "k", kMessageCount);
    expect(accepted == kMessageCount, utf8("保活切网后 TCP 发送仍被接受"));
    expect(receiveExact(peer, netbus::kBusTcp, "k", kMessageCount),
           utf8("保活切网后 TCP 报文经 B 平面送达对端"));
    expect(x2.linkCounters(netbus::kBusTcp, netbus::kNetA).sent == tcpSentA,
           utf8("保活切网后不再经 A 平面写出"));
}

// 第 5b 项：全平面单向静默（如单向防火墙只阻断回程）时，普通报文停发，高优先级心跳仍经
// 未钉住的出站健康链路送达对端；人工钉住故障后高优先级也停发。
void runOneWayPriorityScenario() {
    const QHostAddress host(QHostAddress::LocalHost);
    QTcpServer silentTcp;
    QUdpSocket silentUdp;
    expect(silentTcp.listen(host, static_cast<quint16>(port(6))) &&
               silentUdp.bind(host, static_cast<quint16>(port(6))),
           utf8("单向回归：静默回程端口就绪"));

    netbus::NetBus receiver;
    netbus::NetBus sender;
    registerNames(receiver);
    registerNames(sender);
    expect(receiver.setLayout(netbus::kNetLayoutSingleA) &&
               sender.setLayout(netbus::kNetLayoutSingleA),
           utf8("单向回归：双端均设为单 A 平面（全平面仅此一条）"));

    netbus::TransportParams rxCfg;
    rxCfg.planes[0] = plane(port(4), port(6));
    rxCfg.heartbeatMs = kHeartbeatMs;
    netbus::TransportParams txCfg;
    txCfg.planes[0] = plane(port(5), port(4));
    txCfg.heartbeatMs = kHeartbeatMs;

    expect(receiver.startTransport(rxCfg) && sender.startTransport(txCfg),
           utf8("单向回归：单向拓扑启动（sender->receiver 通，receiver->silent 断回程）"));
    expect(waitUntil([&]() {
        return sender.transportConnected(netbus::kBusTcp, netbus::kNetA) &&
               receiver.transportConnected(netbus::kBusTcp, netbus::kNetA);
    }, 4000), utf8("单向回归：出站 TCP 套接字已建连"));

    expect(waitUntil([&]() {
        return !sender.planeUp(netbus::kBusTcp, netbus::kNetA) &&
               !sender.planeUp(netbus::kBusUdp, netbus::kNetA);
    }, 4000), utf8("单向回归：收不到回程保活，sender 全平面均判故障"));

    const netbus::NodeEndpoint ep = netbus::NodeEndpoint::fieldNamePlaceholder();
    expect(!sender.send(rtdbName(), calcName(), netbus::kBusTcp, ep, QByteArray("norm-tcp")) &&
               !sender.send(rtdbName(), calcName(), netbus::kBusUdp, ep, QByteArray("norm-udp")),
           utf8("单向回归：全平面保活故障时普通业务报文停发"));

    expect(sender.sendPriority(rtdbName(), calcName(), netbus::kBusTcp, ep, QByteArray("hb-tcp")) &&
               sender.sendPriority(rtdbName(), calcName(), netbus::kBusUdp, ep, QByteArray("hb-udp")),
           utf8("单向回归：全平面保活故障时高优先级心跳允许借未钉住出站链路探测发送"));

    QList<QByteArray> tcpGot;
    QList<QByteArray> udpGot;
    expect(waitUntil([&]() {
        drain(receiver, netbus::kBusTcp, calcName(), &tcpGot);
        drain(receiver, netbus::kBusUdp, calcName(), &udpGot);
        return tcpGot.contains(QByteArray("hb-tcp")) && udpGot.contains(QByteArray("hb-udp"));
    }, 3000), utf8("单向回归：对端成功收到经健康单向链路发来的 TCP/UDP 高优先级心跳"));

    sender.failNet(netbus::kNetA);
    expect(!sender.sendPriority(rtdbName(), calcName(), netbus::kBusTcp, ep, QByteArray("hb-pin")) &&
               !sender.sendPriority(rtdbName(), calcName(), netbus::kBusUdp, ep, QByteArray("hb-pin")),
           utf8("单向回归：人工钉住故障后高优先级报文同样不再发送"));
}

// COMM-16 回归：(1) 接收端双平面均因出站断开被判故障（!linkUp）时，MemoryBus::receive 仍能取出对端发来的防脑裂入站帧；
//               (2) 入站连续闪断超过 8 次占满槽位后，PlaneLink 按 LRU 驱逐旧半开连接，新合法对端仍能正常建连收发。
void runComm16RegressionScenario() {
    netbus::NetBus isolatedRx;
    netbus::NetBus oneWayTx;
    registerNames(isolatedRx);
    registerNames(oneWayTx);

    // isolatedRx 的对端端口指向未监听端口 port(12)/port(13)，因此 isolatedRx 的 A/B 出站均无法连通，
    // 经保活周期后 isolatedRx 的 TCP A/B 双平面均进入 !planeUp（!linkUp(kBusTcp)）。
    expect(isolatedRx.startTransport(params(port(0), port(12), port(1), port(13))),
           utf8("COMM-16：出站受阻接收端双网启动"));

    // 先从本机回环向 isolatedRx 的 A/B TCP 监听口各灌入 10 条静默半开连接（超过上限 8），验证 LRU 驱逐不拒连。
    QList<QTcpSocket*> halfOpenA;
    QList<QTcpSocket*> halfOpenB;
    for (int i = 0; i < 10; ++i) {
        QTcpSocket* sa = new QTcpSocket(&appGuardObject());
        sa->setProxy(QNetworkProxy::NoProxy);
        sa->bind(QHostAddress(QHostAddress::LocalHost), 0);
        sa->connectToHost(QHostAddress::LocalHost, static_cast<quint16>(port(0)));
        halfOpenA.append(sa);

        QTcpSocket* sb = new QTcpSocket(&appGuardObject());
        sb->setProxy(QNetworkProxy::NoProxy);
        sb->bind(QHostAddress(QHostAddress::LocalHost), 0);
        sb->connectToHost(QHostAddress::LocalHost, static_cast<quint16>(port(1)));
        halfOpenB.append(sb);
    }
    waitUntil([&]() {
        return !halfOpenA.isEmpty() &&
               halfOpenA.last()->state() == QAbstractSocket::ConnectedState &&
               !halfOpenB.isEmpty() &&
               halfOpenB.last()->state() == QAbstractSocket::ConnectedState;
    }, 3000);

    // 启动真实发送端连向 isolatedRx 的 port(0)/port(1)（超过 8 条半开连接之后的新连接）。
    expect(oneWayTx.startTransport(params(port(2), port(0), port(3), port(1))),
           utf8("COMM-16：超过 8 条半开连接后合法发送端启动"));
    expect(waitUntil([&]() {
        return oneWayTx.transportConnected(netbus::kBusTcp, netbus::kNetA) &&
               oneWayTx.transportConnected(netbus::kBusTcp, netbus::kNetB);
    }, 4000), utf8("COMM-16：PlaneLink LRU 驱逐旧半开槽位，合法发送端 A/B 均成功建连"));

    // 等待两端均因收不到对方回程心跳而将双平面全部判故障（!linkUp(kBusTcp)）。
    expect(waitUntil([&]() {
        return !isolatedRx.linkUp(netbus::kBusTcp) && !oneWayTx.linkUp(netbus::kBusTcp);
    }, 4000), utf8("COMM-16：单向阻断下接收端与发送端双平面均进入逻辑故障态（!linkUp）"));

    const netbus::NodeEndpoint ep = netbus::NodeEndpoint::fieldNamePlaceholder();
    expect(oneWayTx.sendPriority(rtdbName(), calcName(), netbus::kBusTcp, ep,
                                 QByteArray("comm16-split-brain-tcp")),
           utf8("COMM-16：发送端在 !linkUp 下发出高优先级防脑裂 TCP 心跳"));

    QList<QByteArray> rxGot;
    expect(waitUntil([&]() {
        drain(isolatedRx, netbus::kBusTcp, calcName(), &rxGot);
        return rxGot.contains(QByteArray("comm16-split-brain-tcp"));
    }, 3000), utf8("COMM-16：接收端在双平面 !planeUp 下仍成功由 MemoryBus::receive 消费防脑裂入站帧"));

    for (int i = 0; i < halfOpenA.size(); ++i) {
        halfOpenA.at(i)->abort();
        delete halfOpenA.at(i);
    }
    for (int i = 0; i < halfOpenB.size(); ++i) {
        halfOpenB.at(i)->abort();
        delete halfOpenB.at(i);
    }
}

// 安全防护：未授权对端 IP 被拒绝，异常大缓冲（超 256 KB 未成帧）被断开。
void runSecurityScenario() {
    netbus::NetBus restricted;
    registerNames(restricted);
    expect(restricted.setLayout(netbus::kNetLayoutSingleA), utf8("安全检查：单 A 平面"));
    netbus::TransportParams cfg;
    cfg.planes[0].configured = true;
    cfg.planes[0].localAddress = loopback();
    cfg.planes[0].localPort = port(12);
    // 预期对端是 127.0.0.2，来自 127.0.0.1 的直连应当被拒并断开。
    cfg.planes[0].peerAddress = QStringLiteral("127.0.0.2");
    cfg.planes[0].peerPort = port(13);
    cfg.heartbeatMs = kHeartbeatMs;
    expect(restricted.startTransport(cfg), utf8("安全检查：受限节点启动"));

    QTcpSocket rogue;
    rogue.setProxy(QNetworkProxy::NoProxy);
    expect(rogue.bind(QHostAddress(QHostAddress::LocalHost), 0), utf8("安全检查：未授权套接字绑回环"));
    rogue.connectToHost(QHostAddress::LocalHost, static_cast<quint16>(port(12)));
    expect(waitUntil([&]() {
        return rogue.state() == QAbstractSocket::UnconnectedState
               && rogue.error() != QAbstractSocket::UnknownSocketError;
    }, 3000), utf8("安全检查：非配置对端 IP 入站连接被立即断开"));

    netbus::NetBus guarded;
    registerNames(guarded);
    expect(guarded.setLayout(netbus::kNetLayoutSingleA), utf8("安全检查：缓冲保护节点单 A 平面"));
    netbus::TransportParams guardedCfg;
    guardedCfg.planes[0] = plane(port(14), port(15));
    guardedCfg.heartbeatMs = kHeartbeatMs;
    expect(guarded.startTransport(guardedCfg), utf8("安全检查：缓冲保护节点启动"));

    QTcpSocket flooder;
    flooder.setProxy(QNetworkProxy::NoProxy);
    expect(flooder.bind(QHostAddress(QHostAddress::LocalHost), 0), utf8("安全检查：超限测试套接字绑回环"));
    flooder.connectToHost(QHostAddress::LocalHost, static_cast<quint16>(port(14)));
    expect(waitUntil([&]() { return flooder.state() == QAbstractSocket::ConnectedState; }, 3000),
           utf8("安全检查：同源测试套接字建连"));
    // 发送超过 256 KB 且不构成合法帧头的字节，服务端应主动断开保护内存。
    const QByteArray garbage(300 * 1024, 'X');
    flooder.write(garbage);
    flooder.flush();
    expect(waitUntil([&]() { return flooder.state() == QAbstractSocket::UnconnectedState; }, 3000),
           utf8("安全检查：入站未成帧缓冲超 256 KB 时连接被主动断开"));

    // P2-6 回归：HMAC-SHA256 认证帧开启时，同密钥 TCP/UDP 正常收发；未认证 v1 帧与篡改 v2 帧均被拒，
    // 密钥不一致的两端无法建通平面。
    const QByteArray secret("netbus-hmac-test-secret-key");
    netbus::NetBus authX;
    netbus::NetBus authY;
    registerNames(authX);
    registerNames(authY);
    netbus::TransportParams authCfgX = params(port(0), port(2), port(1), port(3));
    netbus::TransportParams authCfgY = params(port(2), port(0), port(3), port(1));
    authCfgX.authSecret = secret;
    authCfgY.authSecret = secret;
    expect(authX.startTransport(authCfgX) && authY.startTransport(authCfgY),
           utf8("HMAC 认证：同密钥双节点传输启动"));
    expect(waitUntil([&]() { return allConnected(authX) && allConnected(authY); }, 6000),
           utf8("HMAC 认证：同密钥双平面 TCP/UDP 建连并保活通过"));
    const int authCount = 10;
    expect(sendBatch(authX, netbus::kBusTcp, rtdbName(), calcName(), "ht", authCount) == authCount
               && sendBatch(authX, netbus::kBusUdp, rtdbName(), calcName(), "hu", authCount)
                      == authCount,
           utf8("HMAC 认证：同密钥 TCP/UDP 发送受理"));
    expect(receiveExact(authY, netbus::kBusTcp, "ht", authCount)
               && receiveExact(authY, netbus::kBusUdp, "hu", authCount),
           utf8("HMAC 认证：同密钥 TCP/UDP 报文 100% 校验通过并交付"));

    // 构造未认证 v1 帧（魔数 ARNP + ver=1）与篡改 HMAC 的 v2 帧（ver=2 + 32 字节错签名），
    // 直发到 authY 的 A 平面端口，验证 TCP 被立即断开且 UDP 静默丢弃。
    auto makeRawFrame = [](quint16 version, bool appendBadHmac) {
        QByteArray body;
        body.append(static_cast<char>(4)).append("rtdb");
        body.append(static_cast<char>(4)).append("calc");
        body.append(static_cast<char>(0));
        // 4 字节载荷长度 + "evil"
        body.append('\0').append('\0').append('\0').append(static_cast<char>(4)).append("evil");
        QByteArray f;
        f.append("ARNP", 4);
        f.append(static_cast<char>((version >> 8) & 0xFF)).append(static_cast<char>(version & 0xFF));
        f.append(static_cast<char>(0));  // plane A
        f.append(static_cast<char>(0));  // data frame
        const quint32 bodyLen = static_cast<quint32>(body.size());
        f.append(static_cast<char>((bodyLen >> 24) & 0xFF));
        f.append(static_cast<char>((bodyLen >> 16) & 0xFF));
        f.append(static_cast<char>((bodyLen >> 8) & 0xFF));
        f.append(static_cast<char>(bodyLen & 0xFF));
        for (int i = 0; i < 7; ++i) {
            f.append('\0');
        }
        f.append(static_cast<char>(99));
        f.append(body);
        if (appendBadHmac) {
            f.append(QByteArray(32, static_cast<char>(0xAA)));
        }
        return f;
    };

    // 发送未认证 v1 TCP 帧 -> authY 断开连接。
    QTcpSocket v1Sock;
    v1Sock.setProxy(QNetworkProxy::NoProxy);
    v1Sock.bind(QHostAddress(QHostAddress::LocalHost), 0);
    v1Sock.connectToHost(QHostAddress::LocalHost, static_cast<quint16>(port(2)));
    expect(waitUntil([&]() { return v1Sock.state() == QAbstractSocket::ConnectedState; }, 3000),
           utf8("HMAC 认证：v1 测试套接字建连"));
    v1Sock.write(makeRawFrame(1, false));
    v1Sock.flush();
    expect(waitUntil([&]() { return v1Sock.state() == QAbstractSocket::UnconnectedState; }, 3000),
           utf8("HMAC 认证：开启密钥时未认证 v1 TCP 帧被拒并断开连接"));

    // 发送篡改签名 v2 TCP 帧 -> authY 断开连接。
    QTcpSocket v2Sock;
    v2Sock.setProxy(QNetworkProxy::NoProxy);
    v2Sock.bind(QHostAddress(QHostAddress::LocalHost), 0);
    v2Sock.connectToHost(QHostAddress::LocalHost, static_cast<quint16>(port(2)));
    expect(waitUntil([&]() { return v2Sock.state() == QAbstractSocket::ConnectedState; }, 3000),
           utf8("HMAC 认证：篡改 v2 测试套接字建连"));
    v2Sock.write(makeRawFrame(2, true));
    v2Sock.flush();
    expect(waitUntil([&]() { return v2Sock.state() == QAbstractSocket::UnconnectedState; }, 3000),
           utf8("HMAC 认证：篡改 HMAC 的 v2 TCP 帧被拒并断开连接"));

    // 发送未认证 v1 与篡改 v2 UDP 帧 -> 不得交付给上层。
    QUdpSocket rogueUdp;
    rogueUdp.bind(QHostAddress(QHostAddress::LocalHost), 0);
    rogueUdp.writeDatagram(makeRawFrame(1, false), QHostAddress::LocalHost,
                           static_cast<quint16>(port(2)));
    rogueUdp.writeDatagram(makeRawFrame(2, true), QHostAddress::LocalHost,
                           static_cast<quint16>(port(2)));
    QList<QByteArray> leaked;
    waitUntil([&]() {
        drain(authY, netbus::kBusUdp, calcName(), &leaked);
        drain(authY, netbus::kBusTcp, calcName(), &leaked);
        return !leaked.isEmpty();
    }, 250);
    expect(leaked.isEmpty(), utf8("HMAC 认证：伪造/未认证 TCP 与 UDP 帧均未泄漏到上层业务"));

    // 密钥不匹配的两端：心跳全部验签失败导致保活超时判故障，业务数据零交付。
    netbus::NetBus wrongA;
    netbus::NetBus wrongB;
    registerNames(wrongA);
    registerNames(wrongB);
    netbus::TransportParams wrongCfgA = params(port(4), port(6), port(5), port(7));
    netbus::TransportParams wrongCfgB = params(port(6), port(4), port(7), port(5));
    wrongCfgA.authSecret = QByteArray("secret-alpha");
    wrongCfgB.authSecret = QByteArray("secret-beta");
    expect(wrongA.startTransport(wrongCfgA) && wrongB.startTransport(wrongCfgB),
           utf8("HMAC 认证：异密钥双节点启动"));
    sendBatch(wrongA, netbus::kBusTcp, rtdbName(), calcName(), "bad", 5);
    sendBatch(wrongA, netbus::kBusUdp, rtdbName(), calcName(), "bad", 5);
    const bool mismatchedDown = waitUntil([&]() {
        return !wrongA.planeUp(netbus::kBusTcp, netbus::kNetA)
               && !wrongA.planeUp(netbus::kBusUdp, netbus::kNetA)
               && !wrongB.planeUp(netbus::kBusTcp, netbus::kNetA)
               && !wrongB.planeUp(netbus::kBusUdp, netbus::kNetA);
    }, 4000);
    QList<QByteArray> mismatchedGot;
    drain(wrongB, netbus::kBusTcp, calcName(), &mismatchedGot);
    drain(wrongB, netbus::kBusUdp, calcName(), &mismatchedGot);
    expect(mismatchedDown && mismatchedGot.isEmpty(),
           utf8("HMAC 认证：异密钥双节点心跳被拒触发保活故障且业务报文零交付"));
}

// 第 7 项：大流量突发（> 512 KB 连续合法帧）不断链、故障平面入站不污染去重窗、跨线程并发安全。
void runBurstAndFaultIsolationScenario() {
    netbus::NetBus sender;
    netbus::NetBus receiver;
    registerNames(sender);
    registerNames(receiver);
    expect(sender.startTransport(params(port(0), port(2), port(1), port(3))),
           utf8("回归场景：发送端双网启动"));
    expect(receiver.startTransport(params(port(2), port(0), port(3), port(1))),
           utf8("回归场景：接收端双网启动"));
    expect(waitUntil([&]() { return allConnected(sender) && allConnected(receiver); }, 6000),
           utf8("回归场景：双网建连成功"));

    // 7a. 连续发送 48 帧 * 16 KB = 768 KB（远超旧 256 KB 阈值），流式拆帧不得断链且 100% 完整送达。
    const int burstCount = 48;
    const QByteArray filler(16 * 1024 - 16, 'M');
    const netbus::NodeEndpoint endpoint = netbus::NodeEndpoint::fieldNamePlaceholder();
    int burstAccepted = 0;
    for (int i = 0; i < burstCount; ++i) {
        const QByteArray tag = QByteArray("BURST:") + QByteArray::number(i) + QByteArray(":");
        if (sender.send(rtdbName(), calcName(), netbus::kBusTcp, endpoint, tag + filler)) {
            ++burstAccepted;
        }
    }
    expect(burstAccepted == burstCount, utf8("大流量突发：768 KB 连续帧全部受理"));
    QSet<int> gotBurst;
    const bool burstOk = waitUntil([&]() {
        netbus::Message msg;
        while (receiver.receive(calcName(), netbus::kBusTcp, &msg)) {
            if (msg.payload.startsWith("BURST:")) {
                const int secondColon = msg.payload.indexOf(':', 6);
                if (secondColon > 6) {
                    gotBurst.insert(msg.payload.mid(6, secondColon - 6).toInt());
                }
            }
        }
        return gotBurst.size() == burstCount;
    }, 6000);
    expect(burstOk, utf8("大流量突发：接收端完整收到 768 KB 全部 48 帧"));
    expect(allConnected(sender) && allConnected(receiver),
           utf8("大流量突发：超过 256 KB 合法流式突发不触发误断链"));

    // 7b. failNet(kNetA) 故障注入期间 A 平面即使持续有入站帧，也不得提前写入去重窗导致 B 平面黑洞。
    expect(receiver.failNet(netbus::kNetA), utf8("故障隔离：接收端注入 A 平面逻辑故障"));
    const int isoCount = 24;
    const int isoAccepted =
        sendBatch(sender, netbus::kBusTcp, rtdbName(), calcName(), "iso", isoCount);
    expect(isoAccepted == isoCount, utf8("故障隔离：发送端向双网发出 24 条测试报文"));
    expect(receiveExact(receiver, netbus::kBusTcp, "iso", isoCount),
           utf8("故障隔离：A 平面入站未污染去重窗，B 平面 100% 交付全部 24 条"));
    expect(receiver.recoverNet(netbus::kNetA), utf8("故障隔离：恢复接收端 A 平面"));
    expect(waitUntil([&]() { return allConnected(sender) && allConnected(receiver); }, 4000),
           utf8("故障隔离：A 平面恢复双网"));

    // 7c. 跨线程并发调用 send() + sendPriority()，验证传输线程派发与内部锁无竞争崩溃。
    class SenderThread : public QThread {
    public:
        SenderThread(netbus::NetBus* bus, int id, int count)
            : m_bus(bus), m_id(id), m_count(count), m_sent(0) {}
        int sent() const { return m_sent; }
    protected:
        void run() override {
            const netbus::NodeEndpoint ep = netbus::NodeEndpoint::fieldNamePlaceholder();
            for (int i = 0; i < m_count; ++i) {
                const QByteArray payload = QByteArray("MT:") + QByteArray::number(m_id) +
                                           QByteArray(":") + QByteArray::number(i);
                const bool ok = (i % 4 == 0)
                                    ? m_bus->sendPriority(rtdbName(), calcName(), netbus::kBusTcp,
                                                          ep, payload)
                                    : m_bus->send(rtdbName(), calcName(), netbus::kBusTcp,
                                                  ep, payload);
                if (ok) {
                    ++m_sent;
                }
                if ((i % 8) == 0) {
                    QThread::msleep(2);
                }
            }
        }
    private:
        netbus::NetBus* m_bus;
        int m_id;
        int m_count;
        int m_sent;
    };

    const int perThread = 25;
    SenderThread t1(&sender, 1, perThread);
    SenderThread t2(&sender, 2, perThread);
    t1.start();
    t2.start();
    QSet<QByteArray> mtGot;
    const bool mtDone = waitUntil([&]() {
        netbus::Message msg;
        while (receiver.receive(calcName(), netbus::kBusTcp, &msg)) {
            if (msg.payload.startsWith("MT:")) {
                mtGot.insert(msg.payload);
            }
        }
        return !t1.isRunning() && !t2.isRunning() && mtGot.size() >= 2 * perThread;
    }, 6000);
    t1.wait(3000);
    t2.wait(3000);
    expect(t1.sent() == perThread && t2.sent() == perThread,
           utf8("并发线程安全：双后台工作线程 send/sendPriority 全部受理"));
    expect(mtDone && mtGot.size() == 2 * perThread,
           utf8("并发线程安全：跨线程并发发送的全部 50 条报文无丢失无损坏"));
}

// 子进程主体：收齐父进程的 20 条 TCP 与 20 条 UDP，回 20 条 TCP，等父进程的 done 再退出。
int runChild() {
    netbus::NetBus node;
    registerNames(node);
    const QString prefix = utf8("子进程: ");
    if (!node.startTransport(params(port(10), port(8), port(11), port(9)))) {
        say(stderr, ascii(kProgramName) + utf8(": ") + prefix + utf8("传输启动失败"));
        return 1;
    }
    if (!waitUntil([&]() { return allConnected(node); }, 8000)) {
        say(stderr, ascii(kProgramName) + utf8(": ") + prefix + utf8("双平面建连超时"));
        return 1;
    }

    QList<QByteArray> tcpIn;
    QList<QByteArray> udpIn;
    waitUntil([&]() {
        drain(node, netbus::kBusTcp, calcName(), &tcpIn);
        drain(node, netbus::kBusUdp, calcName(), &udpIn);
        return tcpIn.size() >= kMessageCount && udpIn.size() >= kMessageCount;
    }, 8000);
    drain(node, netbus::kBusTcp, calcName(), &tcpIn);
    drain(node, netbus::kBusUdp, calcName(), &udpIn);
    if (!isExactSet(tcpIn, "p", kMessageCount) || !isExactSet(udpIn, "p", kMessageCount)) {
        say(stderr, ascii(kProgramName) + utf8(": ") + prefix + utf8("父进程的报文不完整或有重复"));
        return 1;
    }
    const int replied =
        sendBatch(node, netbus::kBusTcp, calcName(), rtdbName(), "c", kMessageCount);
    if (replied != kMessageCount) {
        say(stderr, ascii(kProgramName) + utf8(": ") + prefix + utf8("回送报文被拒绝"));
        return 1;
    }
    const bool done = waitUntil([&]() {
        drain(node, netbus::kBusTcp, calcName(), &tcpIn);
        return tcpIn.contains(QByteArray("done"));
    }, 8000);
    if (!done) {
        say(stderr, ascii(kProgramName) + utf8(": ") + prefix + utf8("等待父进程确认超时"));
        return 1;
    }
    return 0;
}

// 第 6 项：父进程与自身的子进程跨进程收发。
void runCrossProcessScenario() {
    netbus::NetBus parent;
    registerNames(parent);
    expect(parent.startTransport(params(port(8), port(10), port(9), port(11))),
           utf8("父进程节点传输启动"));

    QProcess child;
    child.setProcessChannelMode(QProcess::ForwardedChannels);
    QStringList childArgs;
    childArgs << ascii(kChildFlag) << QStringLiteral("--base-port") << QString::number(g_basePort);
    child.start(QCoreApplication::applicationFilePath(), childArgs);
    expect(child.waitForStarted(5000), utf8("子进程已启动"));
    expect(waitUntil([&]() { return allConnected(parent); }, 8000), utf8("父子两侧双平面建连"));

    const int tcpAccepted =
        sendBatch(parent, netbus::kBusTcp, rtdbName(), calcName(), "p", kMessageCount);
    const int udpAccepted =
        sendBatch(parent, netbus::kBusUdp, rtdbName(), calcName(), "p", kMessageCount);
    expect(tcpAccepted == kMessageCount && udpAccepted == kMessageCount,
           utf8("父进程向子进程发送 TCP、UDP 各 20 条均被接受"));

    QList<QByteArray> replies;
    waitUntil([&]() {
        drain(parent, netbus::kBusTcp, rtdbName(), &replies);
        return replies.size() >= kMessageCount;
    }, 8000);
    drain(parent, netbus::kBusTcp, rtdbName(), &replies);
    expect(isExactSet(replies, "c", kMessageCount), utf8("父进程收到子进程回送的 20 条，恰好一份"));

    parent.send(rtdbName(), calcName(), netbus::kBusTcp,
                netbus::NodeEndpoint::fieldNamePlaceholder(), QByteArray("done"));
    expect(waitUntil([&]() { return child.state() == QProcess::NotRunning; }, 8000),
           utf8("子进程按时退出"));
    expect(child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0,
           utf8("子进程的收发核对通过（退出码 0）"));
    if (child.state() != QProcess::NotRunning) {
        child.kill();
        child.waitForFinished(1000);
    }
}

void printUsage() {
    say(stdout, utf8("用法: arp_netbus_tcp_check [选项]"));
    say(stdout, utf8("无选项时运行全部自检：双平面建连与收发、去重、断开与恢复、"
                     "保活超时、跨进程收发。"));
    say(stdout, utf8("总时限 30 秒，返回 0 表示全部通过。"));
    say(stdout, utf8("  --help       显示本帮助并退出"));
    say(stdout, utf8("  --version    显示版本并退出"));
    say(stdout, utf8("  --child      内部使用：作为跨进程自检的子进程运行"));
}

}  // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    g_clock.start();

    bool childMode = false;
    const QStringList args = QCoreApplication::arguments();
    for (int i = 1; i < args.size(); ++i) {
        const QString arg = args.at(i);
        if (arg == QLatin1String("--help")) {
            printUsage();
            return 0;
        }
        if (arg == QLatin1String("--version")) {
            say(stdout, ascii(kProgramName) + QLatin1Char(' ') + ascii(kProgramVersion));
            return 0;
        }
        if (arg == QLatin1String(kChildFlag)) {
            childMode = true;
            continue;
        }
        if (arg == QLatin1String("--base-port") && i + 1 < args.size()) {
            bool ok = false;
            g_basePort = args.at(++i).toInt(&ok);
            if (!ok || g_basePort <= 0 || g_basePort > 65535 - kPortSpan) {
                say(stderr, ascii(kProgramName) + utf8(": --base-port 需要 1 到 65523 之间的整数"));
                return 2;
            }
            continue;
        }
        say(stderr, ascii(kProgramName) + utf8(": 未知选项: ") + arg);
        say(stderr, utf8("尝试 --help 查看用法。"));
        return 2;
    }

    if (childMode) {
        return g_basePort > 0 ? runChild() : 2;
    }

    // 父进程自己选端口段；子进程从命令行接收父进程选定的段。
    g_basePort = allocateBasePort();
    if (g_basePort < 0) {
        say(stderr, ascii(kProgramName) + utf8(": 找不到可用的回环端口段"));
        return 1;
    }

    runPairScenario();
    if (!overBudget()) {
        runKeepaliveScenario();
    }
    if (!overBudget()) {
        runSecurityScenario();
    }
    if (!overBudget()) {
        runBurstAndFaultIsolationScenario();
    }
    if (!overBudget()) {
        runCrossProcessScenario();
    }
    if (!overBudget()) {
        runOneWayPriorityScenario();
    }
    if (!overBudget()) {
        runComm16RegressionScenario();
    }
    if (overBudget()) {
        say(stderr, ascii(kProgramName) + utf8(": 超过 30 秒总时限，后续项目未完成"));
        return 1;
    }
    if (g_failures != 0) {
        say(stderr, ascii(kProgramName) + utf8(": 共 ") +
                        QString::number(g_failures) + utf8(" 项未通过"));
        return 1;
    }
    say(stdout, utf8("netbus_tcp: 全部通过"));
    return 0;
}
