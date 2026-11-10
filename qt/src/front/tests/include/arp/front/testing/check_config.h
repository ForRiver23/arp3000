#ifndef ARP_FRONT_CHECK_CONFIG_H
#define ARP_FRONT_CHECK_CONFIG_H

#include <QtCore/QString>
#include <QtGlobal>

#include "arp/protocol/port_link.h"
#include "arp/protocol/types.h"

namespace arp {
namespace front {

// 回环自检的共用参数。端口不写死：服务端在运行时取得随机端口，地址取回环地址。
const char kCheckProgramName[] = "arp_front_loopback_check";
const char kCheckVersion[] = "0.1";
// 整个自检的超时，超过即判失败。
const int kCheckTotalTimeoutMs = 30000;
// IEC 104 公共地址，主站与仿真对端一致。
const int kCheckCommonAddress = 7;
// 总召唤限定词 20，表示站总召唤。
const int kCheckGiQualifier = 20;
const int kCheckModbusSlave = 1;
// CFGCOMMPORT.PORTPROTOCOLID 的取值：IEC 104 为 104，Modbus TCP 为 502。
const int kCheckIec104ProtocolId = 104;
const int kCheckModbusProtocolId = 502;

protocol::ProtocolName iec104CheckName();
protocol::ProtocolName modbusTcpCheckName();

// 主站与对端共用的网口配置。地址取回环地址，PARANETPORT 取服务端实际监听的端口。
protocol::CommPortLink checkPortFor(quint16 serverPort, qint64 protocolId);

// 自检程序的命令行：--help、--version、未知选项都由 arp_core 的 Cli 处理。返回 true 表示可以继续运行。
bool parseCheckArguments(const char *program, const char *usage, int *exitCode);

// 控制台输出统一按 UTF-8 写出（QTextStream 必须设编码，见 CLAUDE.md 字符编码）。
void writeStdout(const QString& text);
// 错误信息写到 stderr，格式为「程序名: 内容」。
void writeStderrLine(const QString& text);
// 同上，程序名由调用方给。
void writeErrorLine(const char* program, const QString& text);

}  // namespace front
}  // namespace arp

#endif
