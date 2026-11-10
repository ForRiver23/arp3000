#ifndef ARP_FRONT_CONTROL_CODES_H
#define ARP_FRONT_CONTROL_CODES_H

namespace arp {
namespace front {

// 遥控命令队列（RTCONTROL）里 OPERTYPE、CONTROLTYPE 的取值。仓库里还没有这两列的字典表，
// 这里先按前置进程的约定取值，L2 的 scada 和 L3 的配置要用同一套，定稿后再对齐。
// OPERTYPE：操作。选择、执行、撤销三步，IEC 104 的 SBO（选择-执行）和 Modbus 的直接写都由此映射。
const int kControlSelect = 1;
const int kControlExecute = 2;
const int kControlCancel = 3;

// CONTROLTYPE：控制类型，决定下发哪种命令。
const int kControlTypeSingle = 1;    // IEC 104 单点命令 C_SC_NA_1
const int kControlTypeDouble = 2;    // IEC 104 双点命令 C_DC_NA_1
const int kControlTypeCoil = 3;      // Modbus 写单线圈（功能码 5）
const int kControlTypeRegister = 4;  // Modbus 写单寄存器（功能码 6）

// 操作结果。通过 PortChannel::controlFinished 发出，前置进程写日志。
const int kControlResultOk = 0;
const int kControlResultRejected = 1;
const int kControlResultTimeout = 2;
const int kControlResultNotSelected = 3;

}  // namespace front
}  // namespace arp

#endif
