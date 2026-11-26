// 开机自启：Windows 服务（服务控制管理器）与 Linux systemd 单元。
//
// 纯字符串部分（服务命令行、单元文件渲染）在所有平台可用，自检覆盖它们。
// 注册服务需要管理员权限，只在 Windows 上调用，不在自检里做。
// 服务模式的停止走 launcher 现有的逆序优雅停止：SCM 发 STOP 时，主线程的事件循环调用 stopAll。

#ifndef ARP_LAUNCHER_SERVICE_H
#define ARP_LAUNCHER_SERVICE_H

#include "arp/launcher/export.h"

#include <QString>

namespace arp {
namespace launcher {

// 缺省服务名（Windows 服务名，也是 systemd 单元名的前缀）。--service-name 可以改。
ARP_LAUNCHER_ENGINE_EXPORT QString defaultServiceName();

// 注册到服务控制管理器的 ImagePath：「"<exe>" --config "<cfg>" --service」。
// 路径里有空格时整段带引号，路径里的双引号去掉（路径里不该有）。
ARP_LAUNCHER_ENGINE_EXPORT QString serviceImagePath(const QString &exePath,
                                                    const QString &configPath);

// 渲染 systemd 单元模板：替换 @PREFIX@（安装根，绝对路径）和 @SERVICE_NAME@。
// 模板里没有替换到的占位符原样保留，调用方可以检查。
ARP_LAUNCHER_ENGINE_EXPORT QString renderServiceUnit(const QString &templateText,
                                                     const QString &prefix,
                                                     const QString &serviceName);

// Windows 服务注册与注销。其他平台返回 false，error 说明应当用 systemd 单元。
ARP_LAUNCHER_ENGINE_EXPORT bool installWindowsService(const QString &serviceName,
                                                      const QString &imagePath,
                                                      const QString &displayName, QString *error);
ARP_LAUNCHER_ENGINE_EXPORT bool uninstallWindowsService(const QString &serviceName, QString *error);

// 作为 Windows 服务运行：阻塞在服务控制分派里，直到服务停止（ServiceMain 返回）。
// 必须在工作线程里调用，主线程跑 launcher 的事件循环。没有被 SCM 启动时返回 false。
ARP_LAUNCHER_ENGINE_EXPORT bool runServiceDispatcher(const QString &serviceName, QString *error);

// 服务模式下：SCM 是否请求了停止。主线程的事件循环周期性调用。
ARP_LAUNCHER_ENGINE_EXPORT bool serviceStopRequested();

// 服务模式下：主线程的 launcher 已经全部停止，ServiceMain 可以报告 SERVICE_STOPPED 并返回。
ARP_LAUNCHER_ENGINE_EXPORT void serviceMarkFinished();

}  // namespace launcher
}  // namespace arp

#endif  // ARP_LAUNCHER_SERVICE_H
