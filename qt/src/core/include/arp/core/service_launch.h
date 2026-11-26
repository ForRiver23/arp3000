// 后台服务插件的启动解析：当目标路径是动态库插件（.dll/.so/.dylib）时，转为由统一宿主
// arp_service --module <插件路径> [--name <逻辑名>] -- <参数> 启动；若是普通可执行文件则原样返回。
// 供 arp_launcher 与各类端到端自检共用。

#ifndef ARP_CORE_SERVICE_LAUNCH_H
#define ARP_CORE_SERVICE_LAUNCH_H

#include "arp/core/export.h"

#include <QString>
#include <QStringList>

namespace arp {
namespace core {

// 按扩展名判断路径是否是服务插件动态库（.dll、.so、.dylib）。
ARP_CORE_RUNTIME_EXPORT bool isServiceModulePath(const QString &path);

// 从插件路径或模块名推导逻辑程序名：去掉目录、扩展名和 lib 前缀，
// 若以 arp_mod_ 开头则替换为 arp_（例如 arp_mod_front.dll -> arp_front）。
ARP_CORE_RUNTIME_EXPORT QString logicalServiceName(const QString &modulePathOrName);

// 根据插件路径查找同级或上一级目录里的 arp_service 可执行文件；找不到时再按当前进程目录与 PATH 找。
ARP_CORE_RUNTIME_EXPORT QString findServiceHostFor(const QString &modulePath);

// 解析启动目标：若 target 是动态插件库，program 填 arp_service 路径，launchArgs 填
// {"--module", target, "--name", logicalName, "--"} + args；否则原样填入 target 与 args。
ARP_CORE_RUNTIME_EXPORT void resolveServiceLaunch(const QString &target, const QStringList &args,
                                                  QString *program, QStringList *launchArgs);

}  // namespace core
}  // namespace arp

#endif  // ARP_CORE_SERVICE_LAUNCH_H
