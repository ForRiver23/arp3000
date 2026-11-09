#ifndef ARP_PROTO_PAGE_ALIGNED_RECORD_H
#define ARP_PROTO_PAGE_ALIGNED_RECORD_H

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QtGlobal>
#include <QVector>

#if defined(ARP_PROTO_PAGE_USE_PROTO_DEBUG)
#include "monitor_types.h"
#endif

namespace arp {
namespace proto_page {

#if defined(ARP_PROTO_PAGE_USE_PROTO_DEBUG)

typedef proto_debug::MonitorModule MonitorModule;
typedef proto_debug::MessageCategory MessageCategory;
typedef proto_debug::MessageDirection MessageDirection;
typedef proto_debug::DualNetChannel DualNetChannel;
typedef proto_debug::DebugRecord MonitorRecord;

using proto_debug::kModuleServer;
using proto_debug::kModuleRealtimeDb;
using proto_debug::kModuleClient;
using proto_debug::kModuleOnlineDbEdit;
using proto_debug::kModuleWfKeyComm;
using proto_debug::kModuleFrontProtocol;
using proto_debug::kCatYc;
using proto_debug::kCatYx;
using proto_debug::kCatYm;
using proto_debug::kCatCommand;
using proto_debug::kCatYxChange;
using proto_debug::kCatSoe;
using proto_debug::kCatSelfCheck;
using proto_debug::kCatProtectEvent;
using proto_debug::kCatRaw;
using proto_debug::kDirReceive;
using proto_debug::kDirSend;

const char* monitorModuleLabel(MonitorModule module);
const char* messageCategoryLabel(MessageCategory category);
const char* messageDirectionLabel(MessageDirection direction);

QString formatRecordTime(const QDateTime& time);
QString formatHexText(const QByteArray& raw);
QString formatDualNetColumn(const DualNetChannel& channel);
QString formatDualNetSummary(const DualNetChannel& channel);

MonitorRecord makeEmptyRecord();

#else

enum MonitorModule {
    kModuleServer = 0,
    kModuleRealtimeDb = 1,
    kModuleClient = 2,
    kModuleOnlineDbEdit = 3,
    kModuleWfKeyComm = 4,
    kModuleFrontProtocol = 5,
    kModuleCount = 6
};

enum MessageCategory {
    kCatYc = 0,
    kCatYx = 1,
    kCatYm = 2,
    kCatCommand = 3,
    kCatYxChange = 4,
    kCatSoe = 5,
    kCatSelfCheck = 6,
    kCatProtectEvent = 7,
    kCatRaw = 8,
    kCatCount = 9
};

enum MessageDirection {
    kDirReceive = 0,
    kDirSend = 1
};

struct DualNetChannel {
    qint64 bDoubleNet;
    qint64 abFlag;
    qint64 card1Status;
    qint64 card2Status;
    qint64 boundNet;
    qint64 ifOpened;

    DualNetChannel();
    void clear();
};

struct MonitorRecord {
    QDateTime time;
    MessageDirection direction;
    MonitorModule module;
    DualNetChannel dualNet;
    MessageCategory category;
    QByteArray raw;
    QString hexText;

    MonitorRecord();
};

const char* monitorModuleLabel(MonitorModule module);
const char* messageCategoryLabel(MessageCategory category);
const char* messageDirectionLabel(MessageDirection direction);

QString formatRecordTime(const QDateTime& time);
QString formatHexText(const QByteArray& raw);
QString formatDualNetColumn(const DualNetChannel& channel);
QString formatDualNetSummary(const DualNetChannel& channel);

MonitorRecord makeEmptyRecord();

#endif

typedef QVector<MonitorRecord> MonitorRecordList;

}  // namespace proto_page
}  // namespace arp

#endif
