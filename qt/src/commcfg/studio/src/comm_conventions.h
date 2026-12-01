#ifndef ARP_COMMCFG_COMM_CONVENTIONS_H
#define ARP_COMMCFG_COMM_CONVENTIONS_H

#include "arp/config/comm_mount.h"

/*
 * 通讯组态写库的权威编码（统一引自 arp/config/comm_mount.h，与 arp_protocol / arp_front
 * 保持编译期一致）。
 */

namespace arp {
namespace commcfg {

/* Q1：CFGCOMMPORT.PORTTYPE：0 物理网口模板、1 CAN、2 串口（3..5 RS232/422/485 归入 COM）、6 ETH。
 */
const int kPortTypePhysicalNet = arp::config::kCommPortTypePhysicalNet;
const int kPortTypeCan = arp::config::kCommPortTypeCan;
const int kPortTypeSerial = arp::config::kCommPortTypeSerial;
const int kPortTypeNetwork = arp::config::kCommPortTypeNetwork;
// CFGCOMMPORT.PORTPROTOCOLID 的 IEC 61850（同前置的 kProtocolIdIec61850）：每台装置各建一个 MMS
// 关联，用装置自己的 A/B 网 IP；其它规约一个口只连端口参数里的一个对端。
const qint64 kProtocolIdIec61850 = 61850;

inline bool isSerialPortType(int portType) { return arp::config::isSerialPortType(portType); }

/* Q2：CFGCOMMPORT.PORTUSAGE：0 监控（对上，挂主机转发），1 采集（对下，挂装置）。 */
const int kPortUsageMonitoring = arp::config::kCommPortUsageMonitoring;
const int kPortUsageAcquisition = arp::config::kCommPortUsageAcquisition;

/* Q7：CFGCOMMPORT.PARAASYNCHECKBIT：0 无校验、1 奇校验、2 偶校验。 */
const int kParityNone = arp::config::kSerialParityNone;
const int kParityOdd = arp::config::kSerialParityOdd;
const int kParityEven = arp::config::kSerialParityEven;

/* 新增端口的缺省参数（停止位编码 0=1 位，CAN 速率单位 Kbps）。 */
const int kDefaultBaud = 9600;
const int kDefaultDataBits = 8;
const int kDefaultStopBits = arp::config::kSerialStopBitsOne;
const int kDefaultNetPort = 2404;
const int kDefaultCanSpeed = 250;

}  // namespace commcfg
}  // namespace arp

#endif
