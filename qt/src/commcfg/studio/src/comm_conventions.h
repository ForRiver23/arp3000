#ifndef ARP_COMMCFG_COMM_CONVENTIONS_H
#define ARP_COMMCFG_COMM_CONVENTIONS_H

/*
 * 通讯组态写库的取值约定，集中在这一处（qt/src/commcfg/README.md 的 Q1、Q2、Q7，用户确认按假定先做）。
 * 导出里没有这些列的行数据，下面都待现场确认；确认后只改这里。
 */

namespace arp {
namespace commcfg {

/* Q1：CFGCOMMPORT.PORTTYPE。1 串口、2 网口与组态工具合成库、前置 ini 的缺省一致；3 CAN 口无证据。 */
const int kPortTypeSerial = 1;
const int kPortTypeNetwork = 2;
const int kPortTypeCan = 3;

/* Q2：CFGCOMMPORT.PORTUSAGE。0 采集（对下，挂装置），1 监控（对上，挂调度通道和主机转发）。 */
const int kPortUsageAcquisition = 0;
const int kPortUsageMonitoring = 1;

/* Q7：CFGCOMMPORT.PARAASYNCHECKBIT。0 无校验、1 奇校验、2 偶校验。 */
const int kParityNone = 0;
const int kParityOdd = 1;
const int kParityEven = 2;

/* 新增端口的缺省参数。 */
const int kDefaultBaud = 9600;
const int kDefaultDataBits = 8;
const int kDefaultStopBits = 1;
const int kDefaultNetPort = 2404;
const int kDefaultCanSpeed = 250000;

}  // namespace commcfg
}  // namespace arp

#endif
