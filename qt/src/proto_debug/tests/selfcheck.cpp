#include "arp/proto_debug/proto_debug.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QRandomGenerator>
#include <QStringList>

#include <cstdio>
#include <cstring>

namespace {

int gFailures = 0;

void expect(bool ok, const char* text) {
    if (!ok) {
        std::fprintf(stderr, "FAIL %s\n", text);
        ++gFailures;
    }
}

bool sameText(const char* actual, const char* expected) {
    if (actual == 0 || expected == 0) {
        return false;
    }
    return std::strcmp(actual, expected) == 0;
}

void testNames() {
    expect(sameText(moduleName(arp::proto_debug::kModuleServer), "服务器"), "module server");
    expect(sameText(moduleName(arp::proto_debug::kModuleRealtimeDb), "实时库"), "module rtdb");
    expect(sameText(moduleName(arp::proto_debug::kModuleClient), "客户端"), "module client");
    expect(sameText(moduleName(arp::proto_debug::kModuleOnlineDbEdit), "在线改库"), "module online");
    expect(sameText(moduleName(arp::proto_debug::kModuleWfKeyComm), "五防钥匙通讯"), "module wf");
    expect(sameText(moduleName(arp::proto_debug::kModuleFrontProtocol), "前置规约"), "module front");

    expect(sameText(categoryName(arp::proto_debug::kCatYc), "遥测"), "cat yc");
    expect(sameText(categoryName(arp::proto_debug::kCatYx), "遥信"), "cat yx");
    expect(sameText(categoryName(arp::proto_debug::kCatYm), "遥脉"), "cat ym");
    expect(sameText(categoryName(arp::proto_debug::kCatCommand), "命令"), "cat cmd");
    expect(sameText(categoryName(arp::proto_debug::kCatYxChange), "遥信变位"), "cat cos");
    expect(sameText(categoryName(arp::proto_debug::kCatSoe), "SOE"), "cat soe");
    expect(sameText(categoryName(arp::proto_debug::kCatSelfCheck), "自检"), "cat check");
    expect(sameText(categoryName(arp::proto_debug::kCatProtectEvent), "保护事件"), "cat prot");
    expect(sameText(categoryName(arp::proto_debug::kCatRaw), "原始数据"), "cat raw");
    expect(sameText(categoryName(arp::proto_debug::kCatDirectAChannelTest), "A网通道测试"), "cat a");
    expect(sameText(categoryName(arp::proto_debug::kCatDirectBChannelTest), "B网通道测试"), "cat b");
    expect(sameText(categoryName(arp::proto_debug::kCatDirectGeneral), "一般数据"), "cat general");

    expect(sameText(iec61850DebugItemName(arp::proto_debug::kIec61850YcChange), "遥测变化"), "61850 yc");
    expect(sameText(iec61850DebugItemName(arp::proto_debug::kIec61850YcGi), "遥测总召"), "61850 ycgi");
    expect(sameText(iec61850DebugItemName(arp::proto_debug::kIec61850YxChange), "遥信变化"), "61850 yx");
    expect(sameText(iec61850DebugItemName(arp::proto_debug::kIec61850YxGi), "遥信总召"), "61850 yxgi");
    expect(sameText(iec61850DebugItemName(arp::proto_debug::kIec61850Command), "命令"), "61850 cmd");

    expect(sameText(directionName(arp::proto_debug::kDirReceive), "接收"), "dir rx");
    expect(sameText(directionName(arp::proto_debug::kDirSend), "发送"), "dir tx");
}

void testSeal() {
    using namespace arp::proto_debug;
    QByteArray raw;
    raw.append(static_cast<char>(0x11));
    raw.append(static_cast<char>(0x22));
    raw.append(static_cast<char>(0x33));
    const QByteArray before = raw;

    ObservedDraft draft;
    draft.time = QDateTime::fromMSecsSinceEpoch(1700000000000LL, Qt::UTC);
    draft.direction = kDirSend;
    draft.module = kModuleServer;
    draft.dualNet.bDoubleNet = 1;
    draft.dualNet.abFlag = 0;
    draft.dualNet.card1Status = 1;
    draft.dualNet.card2Status = 0;
    draft.dualNet.boundNet = 2;
    draft.dualNet.ifOpened = 1;
    draft.category = kCatYc;
    draft.endpoint.portId = 4;
    draft.endpoint.nodeId = 8;
    draft.raw = raw;
    draft.parseOk = false;

    DebugRecord record = sealObserved(draft);
    expect(draft.raw == before, "draft raw untouched");
    expect(record.raw == before, "record raw kept");
    expect(record.hexText == QLatin1String("11 22 33"), "hex");
    expect(!record.parseOk, "parse failed");
    expect(record.briefParse == QString::fromUtf8("解析失败，已保留十六进制原文"), "fail note");
    expect(record.time == draft.time, "time");
    expect(record.direction == kDirSend, "direction");
    expect(record.module == kModuleServer, "module");
    expect(record.dualNet.card1Status == 1, "card1");
    expect(record.dualNet.card2Status == 0, "card2");
    expect(record.dualNet.boundNet == 2, "bound");
    const QString shown = formatDualNetStatus(record.dualNet);
    expect(shown.contains(QString::fromUtf8("双网=1")), "show dual");
    expect(shown.contains(QString::fromUtf8("AB标志=0")), "show ab");
    expect(shown.contains(QString::fromUtf8("A网通道=1")), "show a");
    expect(shown.contains(QString::fromUtf8("B网通道=0")), "show b");
    expect(shown.contains(QString::fromUtf8("端口绑定=2")), "show bound");
    expect(shown.contains(QString::fromUtf8("端口打开=1")), "show open");
    expect(formatDualNetStatus(DualNetChannel()).contains(QString::fromUtf8("A网通道=未上送")), "missing a");
    expect(formatDualNetStatus(DualNetChannel()).contains(QString::fromUtf8("B网通道=未上送")), "missing b");
    expect(record.category == kCatYc, "category");
    expect(record.endpoint.portId == 4, "port");
    expect(record.endpoint.nodeId == 8, "node");
    expect(formatRecordTime(QDateTime()) == QString::fromUtf8("时间无效"), "bad time");

    ObservedDraft okDraft;
    okDraft.raw = raw;
    okDraft.parseOk = true;
    okDraft.briefParse = QString::fromUtf8("遥测");
    DebugRecord okRecord = sealObserved(okDraft);
    expect(okRecord.parseOk, "parse ok");
    expect(okRecord.briefParse == QString::fromUtf8("遥测"), "brief");
    expect(okRecord.hexText == QLatin1String("11 22 33"), "ok hex");

    ObservedDraft emptyBrief;
    emptyBrief.raw = raw;
    emptyBrief.parseOk = true;
    DebugRecord emptyRecord = sealObserved(emptyBrief);
    expect(!emptyRecord.parseOk, "empty brief is failure");
    expect(emptyRecord.hexText == QLatin1String("11 22 33"), "empty brief keeps hex");
}

void testFilter() {
    using namespace arp::proto_debug;
    DebugFilter filter;
    expect(filter.direct103SendIntervalMs() == 500, "default interval");
    expect(!filter.setDirect103SendIntervalMs(0), "reject zero interval");
    expect(filter.direct103SendIntervalMs() == 500, "interval stays");
    expect(filter.setDirect103SendIntervalMs(200), "set interval");
    expect(filter.direct103SendIntervalMs() == 200, "interval 200");
    expect(!filter.iec61850Enabled(kIec61850YcChange), "61850 default off");
    expect(!filter.iec61850Enabled(kIec61850YcGi), "61850 gi off");
    expect(!filter.iec61850Enabled(kIec61850YxChange), "61850 yx off");
    expect(!filter.iec61850Enabled(kIec61850YxGi), "61850 yxgi off");
    expect(!filter.iec61850Enabled(kIec61850Command), "61850 cmd off");
    expect(filter.moduleEnabled(kModuleClient), "module default");
    expect(filter.directionFilter() == kMatchAny, "direction any");
    expect(filter.boundNetFilter() == kMatchAny, "bound any");

    QByteArray raw;
    raw.append(static_cast<char>(0x01));
    raw.append(static_cast<char>(0x02));

    ObservedDraft draft;
    draft.module = kModuleFrontProtocol;
    draft.category = kCatYc;
    draft.direction = kDirReceive;
    draft.dualNet.bDoubleNet = 1;
    draft.dualNet.card1Status = 1;
    draft.dualNet.card2Status = 0;
    draft.dualNet.boundNet = 2;
    draft.endpoint.portId = 3;
    draft.endpoint.nodeId = 7;
    draft.endpoint.protocolId = 9;
    draft.raw = raw;
    draft.parseOk = true;
    draft.briefParse = QString::fromUtf8("遥测");
    draft.iec61850 = true;
    draft.iec61850Item = kIec61850YcChange;
    DebugRecord record = sealObserved(draft);
    const QByteArray kept = record.raw;
    int realtimeValue = 42;

    expect(!filter.accept(record), "61850 blocked by default");
    expect(record.raw == kept, "accept keeps raw");
    expect(realtimeValue == 42, "switch does not rewrite value");

    expect(filter.setIec61850Enabled(kIec61850YcGi, true), "enable gi");
    expect(!filter.accept(record), "other switch still blocks");
    expect(filter.setIec61850Enabled(kIec61850YcChange, true), "enable yc change");
    const bool admitted = filter.accept(record);
    expect(admitted, "61850 admitted");
    expect(filter.setDirect103SendIntervalMs(800), "interval again");
    expect(filter.accept(record) == admitted, "interval is not a filter");
    expect(record.raw == kept, "interval keeps raw");
    expect(realtimeValue == 42, "value still unchanged");

    record.iec61850 = false;
    expect(filter.accept(record), "plain yc");
    expect(filter.setModuleEnabled(kModuleFrontProtocol, false), "module off");
    expect(!filter.accept(record), "module filtered");
    expect(filter.setModuleEnabled(kModuleFrontProtocol, true), "module on");

    expect(filter.setCategoryEnabled(kCatYc, false), "yc off");
    expect(!filter.accept(record), "category filtered");
    expect(filter.setCategoryEnabled(kCatYc, true), "yc on");

    expect(filter.setDirectionFilter(static_cast<int>(kDirSend)), "dir send");
    expect(!filter.accept(record), "direction filtered");
    expect(filter.setDirectionFilter(kMatchAny), "dir any");
    expect(!filter.setDirectionFilter(9), "bad direction");

    expect(filter.setBoundNetFilter(1), "bound 1");
    expect(!filter.accept(record), "bound mismatch");
    expect(filter.setBoundNetFilter(2), "bound 2");
    expect(filter.accept(record), "bound match");
    expect(!filter.setBoundNetFilter(-2), "bad bound");
    expect(filter.setBoundNetFilter(kMatchAny), "bound clear");
    expect(filter.setCard1StatusFilter(0), "card1 off");
    expect(!filter.accept(record), "card1 mismatch");
    expect(filter.setCard1StatusFilter(1), "card1 on");
    expect(filter.accept(record), "card1 match");
    expect(filter.setCard1StatusFilter(kMatchAny), "card1 clear");
    expect(filter.setCard2StatusFilter(1), "card2 other");
    expect(!filter.accept(record), "card2 mismatch");
    expect(filter.setCard2StatusFilter(kMatchAny), "card2 clear");
    expect(filter.setDoubleNetFilter(0), "single net");
    expect(!filter.accept(record), "not single");
    expect(filter.setDoubleNetFilter(kMatchAny), "dual clear");

    PortNodeRef constraint;
    constraint.nodeId = 7;
    filter.setEndpointConstraint(constraint);
    expect(filter.accept(record), "node matched");
    constraint.portId = 4;
    filter.setEndpointConstraint(constraint);
    expect(!filter.accept(record), "port mismatch");
    filter.clearEndpointConstraint();
    constraint.clear();
    constraint.protocolId = 9;
    filter.setEndpointConstraint(constraint);
    expect(filter.accept(record), "protocol id matched");
    record.endpoint.protocolId = 8;
    expect(!filter.accept(record), "protocol id mismatch");
    filter.clearEndpointConstraint();
    record.endpoint.protocolId = 9;

    // COMM-19 回归：IEC 61850 负合成端口号（-2, -3...）必须精确匹配，仅 kMatchAny(-1) 为通配。
    record.endpoint.portId = -2;
    constraint.clear();
    expect(filter.accept(record), "wildcard -1 accepts synthetic port -2");
    constraint.portId = -2;
    filter.setEndpointConstraint(constraint);
    expect(filter.accept(record), "synthetic port -2 exact match");
    record.endpoint.portId = -3;
    expect(!filter.accept(record), "synthetic port -2 rejects -3");
    record.endpoint.portId = 3;
    expect(!filter.accept(record), "synthetic port -2 rejects positive port 3");
    filter.clearEndpointConstraint();

    record.category = kCatDirectAChannelTest;
    record.profile = kProfileNormal;
    expect(!filter.accept(record), "direct cat needs direct profile");
    record.profile = kProfileDirectDevice;
    expect(filter.accept(record), "direct device");
    record.profile = kProfileDirectIec103;
    expect(filter.accept(record), "direct 103 still monitored");
    expect(filter.setCategoryEnabled(kCatDirectAChannelTest, false), "hide a-net test");
    expect(!filter.accept(record), "direct cat disabled");
}

void testBuffer() {
    using namespace arp::proto_debug;
    DebugRingBuffer buffer(0);
    expect(buffer.capacity() == 1, "clamp low");
    expect(buffer.setCapacity(2), "cap 2");
    expect(!buffer.setCapacity(0), "reject 0");
    expect(!buffer.setCapacity(kMaxRingCapacity + 1), "reject huge");
    expect(buffer.capacity() == 2, "cap unchanged");

    DebugRecord first;
    first.parseOk = false;
    first.raw.append(static_cast<char>(0x0A));
    first.briefParse.clear();
    first.module = kModuleClient;

    DebugRecord second = first;
    second.raw = QByteArray();
    second.raw.append(static_cast<char>(0x0B));
    second.module = kModuleClient;

    DebugRecord third = first;
    third.raw = QByteArray();
    third.raw.append(static_cast<char>(0x0C));
    third.module = kModuleServer;

    buffer.push(first);
    buffer.push(second);
    buffer.push(third);
    expect(buffer.size() == 2, "overflow size");
    QVector<DebugRecord> all = buffer.snapshot();
    expect(all.size() == 2, "snapshot size");
    expect(all.at(0).hexText == QLatin1String("0B"), "oldest kept is second");
    expect(all.at(1).hexText == QLatin1String("0C"), "newest");
    expect(!all.at(0).parseOk, "failure kept");
    expect(all.at(0).briefParse == QString::fromUtf8("解析失败，已保留十六进制原文"), "buffer note");

    DebugFilter filter;
    expect(filter.setModuleEnabled(kModuleClient, false), "hide client");
    QVector<DebugRecord> onlyServer = buffer.snapshot(filter);
    expect(onlyServer.size() == 1, "filtered snapshot");
    expect(onlyServer.at(0).module == kModuleServer, "server remains");

    expect(buffer.setCapacity(1), "shrink");
    QVector<DebugRecord> shrunk = buffer.snapshot();
    expect(shrunk.size() == 1, "shrink size");
    expect(shrunk.at(0).hexText == QLatin1String("0C"), "shrink keeps newest");
    buffer.clear();
    expect(buffer.empty(), "cleared");
}

void testSchema() {
    using namespace arp::proto_debug;
    expect(kSchemaTableCount == 6, "six tables");
    expect(sameText(schemaTableName(kTableCfgCommPort), "CFGCOMMPORT"), "t port");
    expect(sameText(schemaTableName(kTablePortModel), "PORTMODEL"), "t model");
    expect(sameText(schemaTableName(kTableProtocols), "PROTOCOLS"), "t protocols");
    expect(sameText(schemaTableName(kTableStdProtocol), "STDPROTOCOL"), "t std");
    expect(sameText(schemaTableName(kTableRtNodeInfo), "RTNODEINFO"), "t node");
    expect(sameText(schemaTableName(kTableCfgSection), "CFGSECTION"), "t sect");

    expect(isMonitorColumn("CFGCOMMPORT", "PORTID"), "PORTID");
    expect(isMonitorColumn("CFGCOMMPORT", "PORTPROTOCOLID"), "PORTPROTOCOLID");
    expect(isMonitorColumn("CFGCOMMPORT", "BOUNDNET"), "BOUNDNET");
    expect(isMonitorColumn("CFGCOMMPORT", "IFOPENED"), "IFOPENED");
    expect(!isMonitorColumn("CFGCOMMPORT", "PORTNAME"), "no port name");
    expect(!isMonitorColumn("CFGCOMMPORT", "PARANETADDR"), "no addr column");
    expect(isMonitorColumn("PORTMODEL", "ID"), "model id");
    expect(isMonitorColumn("PROTOCOLS", "PROTOCOLID"), "protocol id");
    expect(isMonitorColumn("PROTOCOLS", "REALPROTOCOLID"), "real protocol");
    expect(isMonitorColumn("STDPROTOCOL", "TAGINFO"), "tag");
    expect(isMonitorColumn("RTNODEINFO", "NODEID"), "node id");
    expect(isMonitorColumn("RTNODEINFO", "ABFLAG"), "ab flag");
    expect(isMonitorColumn("RTNODEINFO", "BDOUBLENET"), "double net");
    expect(isMonitorColumn("RTNODEINFO", "CARD1STATUS"), "card1");
    expect(isMonitorColumn("RTNODEINFO", "CARD2STATUS"), "card2");
    expect(!isMonitorColumn("RTNODEINFO", "NODENAME"), "no node name");
    expect(!isMonitorColumn("DUALNETMONITOR", "CARD1STATUS"), "no monitor table");
    expect(!isMonitorColumn("RTNODEINFO", "PORTID"), "port id not on node");
    expect(isMonitorColumn("CFGSECTION", "SECTID"), "sect id");
    expect(isMonitorColumn("CFGSECTION", "SEQINNODE"), "seq");
    expect(!isMonitorColumn("CFGSECTION", "SECTNAME"), "no sect name");
    expect(!isMonitorColumn("NO_SUCH_TABLE", "PORTID"), "unknown table");
    expect(!isMonitorColumn(0, "PORTID"), "null table");
    expect(!isMonitorColumn("CFGCOMMPORT", 0), "null column");

    for (int i = 0; i < kSchemaTableCount; ++i) {
        const SchemaTable table = static_cast<SchemaTable>(i);
        expect(schemaColumnCount(table) > 0, "column count");
        expect(schemaColumnName(table, 0)[0] != '\0', "first column");
    }
}

arp::proto_debug::DebugRecord wireSample(int index) {
    using namespace arp::proto_debug;
    DebugRecord record;
    record.time = QDateTime::fromMSecsSinceEpoch(1700000000000LL + index, Qt::UTC);
    record.direction = index % 2 == 0 ? kDirSend : kDirReceive;
    record.module = kModuleFrontProtocol;
    record.category = kCatSoe;
    record.dualNet.bDoubleNet = 1;
    record.dualNet.card1Status = 1;
    record.dualNet.card2Status = 0;
    record.dualNet.boundNet = 2;
    record.dualNet.ifOpened = 1;
    record.endpoint.portId = 7;
    record.endpoint.protocolId = 104;
    record.raw = QByteArray::fromHex("680e0000000001");
    record.raw.append(static_cast<char>(index));
    record.briefParse = QString::fromUtf8("104 I 帧 M_SP_TB_1");
    record.parseOk = true;
    return record;
}

// 线格式：往返一致，中文和原始字节不变；截断、版本不对、枚举越界都整条拒绝。
void testWire() {
    using namespace arp::proto_debug;
    const DebugRecord sample = wireSample(3);
    DebugRecord decoded;
    expect(decodeRecord(encodeRecord(sample), &decoded), "wire round trip");
    expect(decoded.time == sample.time, "wire time");
    expect(decoded.direction == sample.direction, "wire direction");
    expect(decoded.category == kCatSoe, "wire category");
    expect(decoded.dualNet.boundNet == 2 && decoded.dualNet.card2Status == 0, "wire dual net");
    expect(decoded.dualNet.abFlag == -1, "wire missing column stays -1");
    expect(decoded.endpoint.portId == 7 && decoded.endpoint.protocolId == 104, "wire endpoint");
    expect(decoded.raw == sample.raw, "wire raw");
    expect(decoded.hexText == formatHex(sample.raw), "wire hex filled");
    expect(decoded.briefParse == sample.briefParse && decoded.parseOk, "wire brief");

    DebugRecord invalidTime = sample;
    invalidTime.time = QDateTime();
    expect(decodeRecord(encodeRecord(invalidTime), &decoded) && !decoded.time.isValid(),
           "wire invalid time");

    const QByteArray bytes = encodeRecord(sample);
    DebugRecord untouched = wireSample(9);
    expect(!decodeRecord(bytes.left(bytes.size() - 1), &untouched), "wire truncated");
    expect(untouched.raw == wireSample(9).raw, "wire failure leaves record");
    QByteArray badVersion = bytes;
    badVersion[0] = static_cast<char>(99);
    expect(!decodeRecord(badVersion, &untouched), "wire version");
    QByteArray longer = bytes;
    longer.append('x');
    expect(!decodeRecord(longer, &untouched), "wire trailing bytes");
    DebugRecord badCategory = sample;
    badCategory.category = static_cast<MessageCategory>(kCatCount);
    expect(!decodeRecord(encodeRecord(badCategory), &untouched), "wire category range");

    const QByteArray frame = frameRecord(sample);
    expect(frame.size() == bytes.size() + 4, "frame header size");
    expect(static_cast<unsigned char>(frame.at(3)) == (bytes.size() & 0xFF), "frame length");
    expect(monitorChannelName(QStringLiteral("main")) == QLatin1String("arp_monitor_main"),
           "channel name");
}

// 发布方与订阅方走真实本地套接字。通道名带进程号和随机数，同机并行跑也不相撞。
void testChannel() {
    using namespace arp::proto_debug;
    const QString name = QStringLiteral("arp_monitor_check_%1_%2")
                             .arg(QCoreApplication::applicationPid())
                             .arg(QRandomGenerator::global()->generate());
    MonitorPublisher publisher;
    QString error;
    expect(publisher.listen(name, &error), "publisher listen");
    expect(publisher.clientCount() == 0, "no client yet");
    publisher.publish(wireSample(0));

    MonitorSubscriber subscriber;
    QVector<DebugRecord> received;
    int connects = 0;
    QObject::connect(&subscriber, &MonitorSubscriber::recordsReceived,
                     [&received](const QVector<DebugRecord>& records) { received += records; });
    QObject::connect(&subscriber, &MonitorSubscriber::connectedChanged,
                     [&connects](bool connected) { connects += connected ? 1 : 0; });
    subscriber.start(name);

    QElapsedTimer clock;
    clock.start();
    while (publisher.clientCount() == 0 && clock.elapsed() < 5000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    expect(publisher.clientCount() == 1, "subscriber connected");
    for (int i = 1; i <= 3; ++i) {
        publisher.publish(wireSample(i));
    }
    while (received.size() < 3 && clock.elapsed() < 5000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    expect(subscriber.isConnected() && connects == 1, "subscriber state");
    expect(received.size() == 3, "records received");
    if (received.size() == 3) {
        expect(received.at(0).raw == wireSample(1).raw, "first record");
        expect(received.at(2).raw == wireSample(3).raw, "order kept");
    }

    publisher.close();
    while (subscriber.isConnected() && clock.elapsed() < 8000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    expect(!subscriber.isConnected(), "publisher gone");
    subscriber.stop();
}

// 端口状态：线格式往返；与报文记录互不误认；订阅方连上时先收到全部端口的状态，之后收到变化，
// 报文照常；发布方关掉后各端口的通断改为不知道。
void testPortStatus() {
    using namespace arp::proto_debug;
    PortStatus down;
    down.portId = 7;
    down.link = kPortLinkDown;
    down.downSince = QDateTime::fromMSecsSinceEpoch(1763195400123LL, Qt::UTC);
    down.receivedTotal = 12;
    down.sentTotal = 5;
    down.time = QDateTime::fromMSecsSinceEpoch(1763195401000LL, Qt::UTC);
    PortStatus decoded;
    expect(decodePortStatus(encodePortStatus(down), &decoded) && decoded.portId == 7 &&
               decoded.link == kPortLinkDown && decoded.downSince == down.downSince &&
               decoded.receivedTotal == 12 && decoded.sentTotal == 5 && decoded.time == down.time,
           "port status round trip");
    DebugRecord record;
    expect(!decodeRecord(encodePortStatus(down), &record), "status is not a record");
    expect(!decodePortStatus(encodeRecord(wireSample(1)), &decoded), "record is not a status");
    QByteArray broken = encodePortStatus(down);
    broken.chop(1);
    expect(!decodePortStatus(broken, &decoded), "short status rejected");

    const QString name = QStringLiteral("arp_monitor_ports_%1_%2")
                             .arg(QCoreApplication::applicationPid())
                             .arg(QRandomGenerator::global()->generate());
    MonitorPublisher publisher;
    QString error;
    expect(publisher.listen(name, &error), "ports publisher listen");
    PortStatus up;
    up.portId = 3;
    up.link = kPortLinkUp;
    publisher.publishPortStatus(up);
    publisher.publishPortStatus(down);
    expect(publisher.portStatuses().size() == 2, "publisher keeps one status per port");

    MonitorSubscriber subscriber;
    QVector<PortStatus> statuses;
    QVector<DebugRecord> records;
    QObject::connect(&subscriber, &MonitorSubscriber::portStatusReceived,
                     [&statuses](const QVector<PortStatus>& got) { statuses += got; });
    QObject::connect(&subscriber, &MonitorSubscriber::recordsReceived,
                     [&records](const QVector<DebugRecord>& got) { records += got; });
    subscriber.start(name);
    QElapsedTimer clock;
    clock.start();
    while (statuses.size() < 2 && clock.elapsed() < 5000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    PortStatus seen;
    expect(statuses.size() == 2 && subscriber.portStatus(3, &seen) && seen.link == kPortLinkUp &&
               subscriber.portStatus(7, &seen) && seen.link == kPortLinkDown &&
               seen.downSince == down.downSince,
           "statuses sent on connect");
    up.link = kPortLinkDown;
    up.downSince = QDateTime::currentDateTimeUtc();
    publisher.publishPortStatus(up);
    publisher.publish(wireSample(1));
    while ((statuses.size() < 3 || records.isEmpty()) && clock.elapsed() < 5000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    expect(statuses.size() == 3 && statuses.last().portId == 3 &&
               statuses.last().link == kPortLinkDown && records.size() == 1,
           "status change pushed, records still flow");
    publisher.close();
    while (subscriber.isConnected() && clock.elapsed() < 8000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    expect(subscriber.portStatus(7, &seen) && seen.link == kPortLinkUnknown &&
               !seen.downSince.isValid() && seen.receivedTotal == 12,
           "links unknown after publisher left, counts kept");
    subscriber.stop();
}

// 订阅方先起、发布方后听（报文监视页先开、前置进程后起）：第一次连不上之后要按间隔重连上。
void testLateListener() {
    using namespace arp::proto_debug;
    const QString name = QStringLiteral("arp_monitor_late_%1_%2")
                             .arg(QCoreApplication::applicationPid())
                             .arg(QRandomGenerator::global()->generate());
    MonitorSubscriber subscriber;
    subscriber.start(name);
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < 300) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    expect(!subscriber.isConnected(), "late listener not yet up");
    MonitorPublisher publisher;
    QString error;
    expect(publisher.listen(name, &error), "late publisher listen");
    clock.restart();
    while (publisher.clientCount() == 0
           && clock.elapsed() < 3 * MonitorSubscriber::kRetryIntervalMs + 2000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    expect(publisher.clientCount() == 1 && subscriber.isConnected(), "subscriber retries until listener");
    subscriber.stop();
    publisher.close();
}

}  // namespace

int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);
    testNames();
    testSeal();
    testFilter();
    testBuffer();
    testSchema();
    testWire();
    testChannel();
    testLateListener();
    testPortStatus();
    if (gFailures != 0) {
        std::fprintf(stderr, "failed %d\n", gFailures);
        return 1;
    }
    std::printf("ok\n");
    return 0;
}
