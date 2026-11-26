#ifndef ARP_CORE_SERVICE_PLUGIN_API_H
#define ARP_CORE_SERVICE_PLUGIN_API_H

/*
 * 后台服务插件与统一宿主（arp_service）之间的 C ABI。
 *
 * 规则：
 *   1. 宿主按模块名（如 arp_mod_front）从 bin/modules/（或显式路径）加载动态库，
 *      解析导出符号 arp_service_run 并调用。
 *   2. argv[0..argc-1] 一律为 UTF-8 编码（Windows 上已由宿主通过宽字符命令行转换），
 *      argv[0] 为模块逻辑名（如 "arp_front"），argv[1..argc-1] 为传给模块的命令行参数。
 *   3. 不让 C++ 异常跨过这个边界；返回值为进程退出码（0 成功，1 失败，2 用法错误）。
 *   4. 插件内若构造 QCoreApplication，应直接从本入口收到的 argc/argv（UTF-8）解析参数，
 *      不要调 QCoreApplication::arguments()（Windows 上后者会读回宿主自己的完整命令行）。
 */

#if defined(_WIN32)
#  if defined(ARP_SERVICE_PLUGIN_BUILD)
#    define ARP_SERVICE_PLUGIN_EXPORT __declspec(dllexport)
#  else
#    define ARP_SERVICE_PLUGIN_EXPORT
#  endif
#elif defined(__GNUC__) || defined(__clang__)
#  if defined(ARP_SERVICE_PLUGIN_BUILD)
#    define ARP_SERVICE_PLUGIN_EXPORT __attribute__((visibility("default")))
#  else
#    define ARP_SERVICE_PLUGIN_EXPORT
#  endif
#else
#  define ARP_SERVICE_PLUGIN_EXPORT
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define ARP_SERVICE_API_VERSION 1
#define ARP_SERVICE_ENTRY_SYMBOL "arp_service_run"

typedef int (*ArpServiceRunFn)(int argc, char **argv);

#ifdef __cplusplus
}
#endif

#endif  /* ARP_CORE_SERVICE_PLUGIN_API_H */
