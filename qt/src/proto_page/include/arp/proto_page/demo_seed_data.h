#ifndef ARP_PROTO_PAGE_DEMO_SEED_DATA_H
#define ARP_PROTO_PAGE_DEMO_SEED_DATA_H

#include "arp/proto_page/aligned_record.h"

#include <memory>

namespace arp {
namespace proto_page {

class PortDirectory;

// 演示和自检用的只读样本：三个前置端口（104、Modbus TCP、103 串口）和两个没有端口的模块，
// 其中一条解析失败。字节来自静态串，不构造或发送链路报文。
MonitorRecordList buildDemoMonitorRecords();
// 演示用的端口名：1、2 号口通，3 号口断开两分多钟。
std::unique_ptr<PortDirectory> buildDemoPortDirectory();

}  // namespace proto_page
}  // namespace arp

#endif
