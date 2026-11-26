// 产品程序的运行支撑：崩溃报告（crash_report.h）和运行日志。
//
// 产品程序链接 arp_build_stamp（qt/cmake/products.cmake），它在静态初始化时登记编译时间后调
// startProductRuntime()，所以各程序的 main 不用改。自检和演示程序不链它，需要时自己调。
//
// 日志目录：
//   1. 环境变量 ARP_LOG_DIR（arp_launcher 给子进程设成自己的日志目录）；
//   2. 可执行文件的上一级有 conf/ 时（安装布局），用 conf/logs；
//   3. 都没有（在构建树里运行）时不写文件：运行日志只走原来的输出，崩溃说明只写 stderr。
// 运行日志是日志目录下的 <程序>.run.log，按大小轮换；崩溃报告在日志目录下的 dumps/，
// 每个程序只留最近几份。

#ifndef ARP_CORE_PRODUCT_RUNTIME_H
#define ARP_CORE_PRODUCT_RUNTIME_H

#include "arp/core/export.h"

#include <QString>
#include <QtGlobal>

class QDateTime;

namespace arp {
namespace core {

const qint64 kRunLogMaxBytes = 5 * 1024 * 1024;  // 运行日志单份上限。
const int kRunLogFiles = 5;                      // 运行日志份数（含正在写的一份）。
const int kCrashReportsKept = 5;                 // 每个程序保留的崩溃报告份数。

// 程序在报告文件名里用的名字：可执行文件名去掉扩展名，字母、数字、下划线、短横线以外的字符换成 _。
// 崩溃报告和 arp_launcher 找报告都按它，两边一致。
ARP_CORE_RUNTIME_EXPORT QString reportNameFor(const QString &executablePath);

// 本进程的 reportNameFor。若设置了环境变量 ARP_PROGRAM_NAME（统一宿主 arp_service 加载插件时设），
// 优先使用它，保证各后台插件分别写各自的 <模块>.run.log 与 dumps/<模块>-*。
ARP_CORE_RUNTIME_EXPORT QString productName();

// 按上面的规则得到的日志目录；不写文件时是空串。
ARP_CORE_RUNTIME_EXPORT QString productLogDir();

// 日志目录下的崩溃报告目录 <logDir>/dumps；logDir 为空时返回空串。
ARP_CORE_RUNTIME_EXPORT QString crashReportDir(const QString &logDir);

// 运行日志：接管 Qt 的消息输出，逐行写进 <dir>/<program>.run.log（时间、级别、进程号、内容），
// 写完仍交给原来的处理器（控制台，或 arp_launcher 记录的 stderr）。文件在第一条消息时才打开；
// dir 为空时不写文件。致命消息（qFatal）写完后调 abort，由崩溃处理写报告。
// 再次调用只换目录和上限，不重复接管。
ARP_CORE_RUNTIME_EXPORT void installRunLog(const QString &dir, const QString &program,
                                           qint64 maxBytes, int files);

// 只留 program 最近 keep 份崩溃报告（按修改时间），返回删掉的份数。别的程序的报告不动。
ARP_CORE_RUNTIME_EXPORT int pruneCrashReports(const QString &dir, const QString &program, int keep);

// program 在 since 之后（含）生成的最新一份崩溃报告的文件名（不含目录）；没有时返回空串。
ARP_CORE_RUNTIME_EXPORT QString latestCrashReport(const QString &dir, const QString &program,
                                                  const QDateTime &since);

// 按日志目录规则装上崩溃报告和运行日志，并清理旧报告。只给 arp_build_stamp、arp_service 和自检调。
ARP_CORE_RUNTIME_EXPORT void startProductRuntime();

}  // namespace core
}  // namespace arp

#endif  // ARP_CORE_PRODUCT_RUNTIME_H
