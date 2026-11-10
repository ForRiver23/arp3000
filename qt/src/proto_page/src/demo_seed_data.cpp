#include "arp/proto_page/demo_seed_data.h"

#include "arp/proto_page/record_bridge.h"

#include <QDateTime>

namespace arp {
namespace proto_page {
namespace {

static const unsigned char kSampleYc[] = {0x10, 0x01, 0x03, 0xAA};
static const unsigned char kSampleYx[] = {0x21, 0x00, 0x0F};
static const unsigned char kSampleYm[] = {0x32, 0x44, 0x55, 0x66, 0x77};
static const unsigned char kSampleCmd[] = {0x40, 0x02, 0x01, 0x00, 0x5A};
static const unsigned char kSampleChange[] = {0x51, 0x08, 0x00, 0x01};
static const unsigned char kSampleSoe[] = {0x60, 0x11, 0x22, 0x33, 0x44, 0x55};
static const unsigned char kSampleSelf[] = {0x70, 0x01};
static const unsigned char kSampleProtect[] = {0x81, 0x09, 0xFE, 0xDC};
static const unsigned char kSampleRaw[] = {0x99, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11};

QByteArray bytesFromStatic(const unsigned char* data, int length) {
    QByteArray raw;
    if (data == 0 || length <= 0) {
        return raw;
    }
    raw.resize(length);
    for (int i = 0; i < length; ++i) {
        raw[i] = static_cast<char>(data[i]);
    }
    return raw;
}

MonitorRecord makeDemoRecord(MessageDirection direction,
                             MonitorModule module,
                             MessageCategory category,
                             const DualNetChannel& dualNet,
                             const unsigned char* sample,
                             int sampleLength,
                             int millisOffset) {
    MonitorRecord record = makeEmptyRecord();
    record.direction = direction;
    record.module = module;
    record.category = category;
    record.dualNet = dualNet;
    record.time = QDateTime::currentDateTimeUtc().addMSecs(millisOffset);
    record.raw = bytesFromStatic(sample, sampleLength);
    normalizeRecordForView(&record);
    return record;
}

}  // namespace

MonitorRecordList buildDemoMonitorRecords() {
    DualNetChannel dualA;
    dualA.bDoubleNet = 1;
    dualA.abFlag = 0;
    dualA.card1Status = 1;
    dualA.card2Status = 0;
    dualA.boundNet = 1;
    dualA.ifOpened = 1;

    DualNetChannel dualB;
    dualB.bDoubleNet = 1;
    dualB.abFlag = 1;
    dualB.card1Status = 1;
    dualB.card2Status = 1;
    dualB.boundNet = 2;
    dualB.ifOpened = 1;

    DualNetChannel dualOff;
    dualOff.bDoubleNet = 0;
    dualOff.abFlag = 0;
    dualOff.card1Status = 1;
    dualOff.card2Status = 0;
    dualOff.boundNet = 1;
    dualOff.ifOpened = 1;

    DualNetChannel dualMissing;
    dualMissing.clear();

    MonitorRecordList rows;
    rows.reserve(10);
    rows.append(makeDemoRecord(kDirReceive, kModuleFrontProtocol, kCatYc, dualA,
                               kSampleYc, static_cast<int>(sizeof(kSampleYc)), -800));
    rows.append(makeDemoRecord(kDirSend, kModuleServer, kCatYx, dualB,
                               kSampleYx, static_cast<int>(sizeof(kSampleYx)), -700));
    rows.append(makeDemoRecord(kDirReceive, kModuleRealtimeDb, kCatYm, dualA,
                               kSampleYm, static_cast<int>(sizeof(kSampleYm)), -600));
    rows.append(makeDemoRecord(kDirSend, kModuleClient, kCatCommand, dualB,
                               kSampleCmd, static_cast<int>(sizeof(kSampleCmd)), -500));
    rows.append(makeDemoRecord(kDirReceive, kModuleOnlineDbEdit, kCatYxChange, dualA,
                               kSampleChange, static_cast<int>(sizeof(kSampleChange)), -400));
    rows.append(makeDemoRecord(kDirReceive, kModuleWfKeyComm, kCatSoe, dualB,
                               kSampleSoe, static_cast<int>(sizeof(kSampleSoe)), -300));
    rows.append(makeDemoRecord(kDirReceive, kModuleServer, kCatSelfCheck, dualOff,
                               kSampleSelf, static_cast<int>(sizeof(kSampleSelf)), -250));
    rows.append(makeDemoRecord(kDirReceive, kModuleFrontProtocol, kCatSelfCheck, dualMissing,
                               kSampleSelf, static_cast<int>(sizeof(kSampleSelf)), -200));
    rows.append(makeDemoRecord(kDirReceive, kModuleFrontProtocol, kCatProtectEvent, dualA,
                               kSampleProtect, static_cast<int>(sizeof(kSampleProtect)), -100));
    rows.append(makeDemoRecord(kDirReceive, kModuleFrontProtocol, kCatRaw, dualB,
                               kSampleRaw, static_cast<int>(sizeof(kSampleRaw)), 0));
    return rows;
}

}  // namespace proto_page
}  // namespace arp
