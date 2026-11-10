#ifndef ARP_PROTO_PAGE_DEMO_SEED_DATA_H
#define ARP_PROTO_PAGE_DEMO_SEED_DATA_H

#include "arp/proto_page/aligned_record.h"

namespace arp {
namespace proto_page {

// 演示用只读样本。字节来自静态缓冲区，不构造或发送链路报文。
MonitorRecordList buildDemoMonitorRecords();

}  // namespace proto_page
}  // namespace arp

#endif
