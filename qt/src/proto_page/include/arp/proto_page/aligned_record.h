#ifndef ARP_PROTO_PAGE_ALIGNED_RECORD_H
#define ARP_PROTO_PAGE_ALIGNED_RECORD_H

#include <QByteArray>
#include <QString>
#include <QVector>

#include "arp/proto_debug/monitor_types.h"

namespace arp {
namespace proto_page {

// 页面直接用 proto_debug 的记录，不另起一套字段。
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
using proto_debug::kModuleCount;
using proto_debug::kCatYc;
using proto_debug::kCatYx;
using proto_debug::kCatYm;
using proto_debug::kCatCommand;
using proto_debug::kCatYxChange;
using proto_debug::kCatSoe;
using proto_debug::kCatSelfCheck;
using proto_debug::kCatProtectEvent;
using proto_debug::kCatRaw;
using proto_debug::kCatDirectAChannelTest;
using proto_debug::kCatDirectBChannelTest;
using proto_debug::kCatDirectGeneral;
using proto_debug::kDirReceive;
using proto_debug::kDirSend;

QString formatHexText(const QByteArray& raw);
MonitorRecord makeEmptyRecord();

typedef QVector<MonitorRecord> MonitorRecordList;

}  // namespace proto_page
}  // namespace arp

#endif
