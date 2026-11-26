// arp_launcher 的配置：受管进程清单、依赖、自启动与重启参数。
//
// 导出 oracle_structure.sql 里没有进程或自启动相关的表与列，所以配置放在 conf/launcher.ini，
// 仓库里只有 .example。格式见 qt/src/launcher/README.md。

#ifndef ARP_LAUNCHER_CONFIG_H
#define ARP_LAUNCHER_CONFIG_H

#include "arp/launcher/export.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace arp {
namespace launcher {

// 一个受管进程的声明。
struct ProcessSpec {
    QString name;           // 段名，唯一，只允许字母、数字、下划线。
    QString program;        // 可执行文件名或路径；与 module 二选一；autostart=false 的占位项可以为空。
    QString module;         // 后台服务插件名或路径（如 arp_mod_front），由统一宿主 arp_service 加载。
    QStringList args;       // 命令行参数，配置里用空格分隔。相对路径相对 workdir 解析。
    QStringList dependsOn;  // 依赖的进程名：这些进程就绪后才启动本进程。
    bool autostart;         // 由 launcher 自动拉起。
    bool optional;          // 可选：程序或插件没有安装时不报错，只标为 blocked，依赖它的进程也不启动。
    int restartLimit;       // restart_window_ms 之内允许的重启次数，超过就标记失败。
    int readyMs;            // 存活这么久也算就绪（子进程没有打印就绪行时用）。
    QString readyText;      // 子进程 stdout 里出现这一行即算就绪，缺省 ARP_READY。
};

// 整个 launcher 的配置。
struct LauncherConfig {
    QString logDir;       // 绝对路径（读配置时相对配置文件目录解析）。
    QString workDir;      // 子进程的工作目录，绝对路径。缺省是配置文件目录的上一级（安装根）。
    int stopTimeoutMs;    // 逆序停止时，terminate 之后等这么久再 kill。
    int backoffBaseMs;    // 崩溃重启的第一次退避。
    int backoffMaxMs;     // 退避上限。
    int restartWindowMs;  // 统计重启次数的时间窗口。
    QString statusName;   // 状态查询用的本地套接字名。
    QList<ProcessSpec> processes;  // 按配置文件里的段顺序排列。
};

// 读取 ini 文件。文件打不开、数字写错、段名不合法等问题写进 errors，每条带「文件: 段: 内容」。
// 返回 true 表示文件能读出来（不代表配置正确，正确性由 checkConfig 判断）。
ARP_LAUNCHER_ENGINE_EXPORT bool loadConfig(const QString &path, LauncherConfig *config,
                                           QStringList *errors);

// 配置检查：段名唯一且合法；依赖存在、不能依赖自己、依赖不能有环；
// 自启动进程只能依赖自启动进程；数值在合理范围内。
// checkPrograms 为真时，自启动进程的 program（或 module 与统一宿主 arp_service）必须能找到。
// 返回错误列表，空表示通过。
ARP_LAUNCHER_ENGINE_EXPORT QStringList checkConfig(const LauncherConfig &config,
                                                   const QStringList &searchDirs,
                                                   bool checkPrograms);

// 自启动进程的启动顺序：依赖在前。有环时返回 false，cycle 里列出排不出来的进程（环上的，
// 以及依赖环上进程的下游），用逗号分隔。
ARP_LAUNCHER_ENGINE_EXPORT bool startOrder(const LauncherConfig &config, QStringList *order,
                                           QString *cycle);

// 把 program 解析成绝对路径：先找绝对路径本身，再在 searchDirs 里找，最后按 PATH 找。
// 找不到返回空串。
ARP_LAUNCHER_ENGINE_EXPORT QString resolveProgram(const QString &program,
                                                  const QStringList &searchDirs);

// 把后台服务插件 module（模块名或路径）解析成绝对文件路径：
// 先查绝对路径或直接存在的文件，再依次查 searchDirs 下的 modules/ 与自身目录。找不到返回空串。
ARP_LAUNCHER_ENGINE_EXPORT QString resolveModule(const QString &module,
                                                 const QStringList &searchDirs);

// 统一后台服务宿主程序名（arp_service）。
ARP_LAUNCHER_ENGINE_EXPORT QString serviceHostProgram();

}  // namespace launcher
}  // namespace arp

#endif  // ARP_LAUNCHER_CONFIG_H
