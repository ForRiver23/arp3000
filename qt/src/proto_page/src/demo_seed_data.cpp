#include "arp/proto_page/demo_seed_data.h"

#include "arp/proto_debug/frame_fields.h"
#include "arp/proto_page/port_directory.h"
#include "arp/proto_page/record_bridge.h"

#include <QDateTime>

namespace arp {
namespace proto_page {
namespace {

/* 一条演示报文：端口编号（-1 为没有端口的模块）、方向、类别、十六进制原文、解析（空为解析失败）。
 * 原文是规约帧的样子，助记写法同前置进程（front 的 frame_note）。 */
struct DemoSample {
    qint64 port;
    MonitorModule module;
    bool sent;
    MessageCategory category;
    const char *hex;
    const char *brief;
};

const DemoSample kSamples[] = {
    {1, kModuleFrontProtocol, true, kCatCommand, "680407000000", "104 U STARTDT act"},
    {1, kModuleFrontProtocol, false, kCatCommand, "68040b000000", "104 U STARTDT con"},
    {1, kModuleFrontProtocol, true, kCatCommand, "680e00000000640106000100000014",
     "104 I N(S)=0 N(R)=0 C_IC_NA_1 COT=6 CA=1 N=1 IOA=0"},
    {1, kModuleFrontProtocol, false, kCatYc,
     "681a020002000d020300010001400000a0de420001400000dc42c400",
     "104 I N(S)=1 N(R)=1 M_ME_NC_1 COT=3 CA=1 N=2 IOA=16385"},
    {1, kModuleFrontProtocol, false, kCatYx, "68100400020001010300010001000001",
     "104 I N(S)=2 N(R)=1 M_SP_NA_1 COT=3 CA=1 N=1 IOA=1"},
    {1, kModuleFrontProtocol, true, kCatCommand, "680401000600", "104 S N(R)=3"},
    {2, kModuleFrontProtocol, true, kCatYc, "000100000006010300000002",
     "Modbus TCP TID=1 UID=1 FC=3 REG=0 QTY=2"},
    {2, kModuleFrontProtocol, false, kCatYc, "00010000000701030400640000",
     "Modbus TCP TID=1 UID=1 FC=3 BYTES=4"},
    {2, kModuleFrontProtocol, false, kCatRaw, "0001000000", nullptr},
    {3, kModuleFrontProtocol, false, kCatSelfCheck, "e5", "103 E5"},
    {-1, kModuleRealtimeDb, true, kCatYxChange, "5108000100", "遥信变位 1 个"},
    {-1, kModuleServer, false, kCatSoe, "601122334455", "SOE 1 条"},
};

MonitorRecord makeDemoRecord(const DemoSample &sample, const QDateTime &time) {
    MonitorRecord record = makeEmptyRecord();
    record.time = time;
    record.direction = sample.sent ? kDirSend : kDirReceive;
    record.module = sample.module;
    record.category = sample.category;
    record.endpoint.portId = sample.port;
    // 规约编号（CFGCOMMPORT.PORTPROTOCOLID）：1 号口 104、2 号口 Modbus TCP、3 号口 103，
    // 解析树据此逐字段解析。
    const qint64 protocols[] = {-1, proto_debug::kProtocolIdIec104,
                                proto_debug::kProtocolIdModbusTcp, proto_debug::kProtocolIdIec103};
    record.endpoint.protocolId = sample.port >= 1 && sample.port <= 3 ? protocols[sample.port] : -1;
    record.raw = QByteArray::fromHex(QByteArray(sample.hex));
    record.parseOk = sample.brief != nullptr;
    record.briefParse = sample.brief != nullptr ? QString::fromUtf8(sample.brief)
                                                : QString::fromUtf8("长度与报文头不符");
    if (sample.port >= 0) {
        record.dualNet.bDoubleNet = sample.port == 1 ? 1 : 0;
        record.dualNet.abFlag = 0;
        record.dualNet.card1Status = 1;
        record.dualNet.card2Status = sample.port == 1 ? 1 : -1;
        record.dualNet.boundNet = 1;
        record.dualNet.ifOpened = 1;
    }
    normalizeRecordForView(&record);
    return record;
}

}  // namespace

MonitorRecordList buildDemoMonitorRecords() {
    const int count = static_cast<int>(sizeof(kSamples) / sizeof(kSamples[0]));
    const QDateTime start = QDateTime::currentDateTimeUtc().addMSecs(-count * 137);
    MonitorRecordList rows;
    rows.reserve(count);
    for (int i = 0; i < count; ++i) {
        rows.append(makeDemoRecord(kSamples[i], start.addMSecs(i * 137)));
    }
    return rows;
}

/* 演示的组态：一个前置节点，网口板上 ETH1（104）、ETH2（Modbus TCP），串口板上 COM1（103，断开）
 * 和没启用的 COM2。 */
std::unique_ptr<PortDirectory> buildDemoPortDirectory() {
    std::unique_ptr<PortTable> table(new PortTable);
    const char *const names[] = {"ETH1", "ETH2", "COM1", "COM2"};
    const char *const protocols[] = {"IEC 104", "Modbus TCP", "IEC 103", "IEC 103"};
    const char *const boards[] = {"网口板", "串口板"};
    for (int i = 0; i < 4; ++i) {
        PortInfo info;
        info.name = QString::fromUtf8(names[i]);
        info.protocolName = QString::fromUtf8(protocols[i]);
        info.usage = QString::fromUtf8("采集");
        info.node = 1;
        info.nodeName = QString::fromUtf8("前置机");
        info.board = i < 2 ? 1 : 2;
        info.boardName = QString::fromUtf8(boards[info.board - 1]);
        info.boardOrder = info.board;
        info.order = i % 2 + 1;
        info.opened = i != 3;
        info.link = i == 2 ? PortLink::Down : (i == 3 ? PortLink::Unknown : PortLink::Up);
        if (i == 2) {
            info.downSince = QDateTime::currentDateTime().addSecs(-130);
        }
        table->setPort(i + 1, info);
    }
    return std::unique_ptr<PortDirectory>(table.release());
}

}  // namespace proto_page
}  // namespace arp
