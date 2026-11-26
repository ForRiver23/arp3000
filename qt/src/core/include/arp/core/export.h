// 公共库 arp_core 与 arp_core_runtime 的符号导出宏。
// 共享构建（ARP_CORE_SHARED / ARP_CORE_RUNTIME_SHARED）下在 Windows 走 dllexport/dllimport，
// 在 GCC/Clang 走 default 可见性；静态构建下展开为空。

#ifndef ARP_CORE_EXPORT_H
#define ARP_CORE_EXPORT_H

#if defined(_WIN32)
#  if defined(ARP_CORE_BUILD)
#    define ARP_CORE_EXPORT __declspec(dllexport)
#  elif defined(ARP_CORE_SHARED)
#    define ARP_CORE_EXPORT __declspec(dllimport)
#  else
#    define ARP_CORE_EXPORT
#  endif
#elif defined(__GNUC__) || defined(__clang__)
#  if defined(ARP_CORE_BUILD)
#    define ARP_CORE_EXPORT __attribute__((visibility("default")))
#  else
#    define ARP_CORE_EXPORT
#  endif
#else
#  define ARP_CORE_EXPORT
#endif

#if defined(_WIN32)
#  if defined(ARP_CORE_RUNTIME_BUILD)
#    define ARP_CORE_RUNTIME_EXPORT __declspec(dllexport)
#  elif defined(ARP_CORE_RUNTIME_SHARED)
#    define ARP_CORE_RUNTIME_EXPORT __declspec(dllimport)
#  else
#    define ARP_CORE_RUNTIME_EXPORT
#  endif
#elif defined(__GNUC__) || defined(__clang__)
#  if defined(ARP_CORE_RUNTIME_BUILD)
#    define ARP_CORE_RUNTIME_EXPORT __attribute__((visibility("default")))
#  else
#    define ARP_CORE_RUNTIME_EXPORT
#  endif
#else
#  define ARP_CORE_RUNTIME_EXPORT
#endif

#endif  // ARP_CORE_EXPORT_H
