// 进程拉起与守护：按依赖顺序启动自启动进程，崩溃后指数退避重启，超限后停掉下游，逆序停止。
//
// 启动顺序由 config.h 的 startOrder 决定：依赖在前。下游只在上游就绪后才启动。
// 就绪判定：子进程 stdout 出现 ready_text（缺省 ARP_READY），或存活 ready_ms 毫秒。
// 停止：逆序，先 terminate，等 stop_timeout_ms，超时 kill。Windows 上控制台程序的 terminate
// 可能无效，此时靠超时后的 kill 结束，所以 stop_timeout_ms 不宜太大。
// 崩溃：子进程的环境变量 ARP_LOG_DIR 设成日志目录，产品程序崩溃时把报告写进 <日志目录>/dumps
// （arp/core/product_runtime.h）。崩溃退出与正常退出分开记事件，崩溃事件带报告文件名。
// 日志按大小轮换（arp/core/rotating_file.h）。

#ifndef ARP_LAUNCHER_LAUNCHER_H
#define ARP_LAUNCHER_LAUNCHER_H

#include <QByteArray>
#include <QElapsedTimer>
#include <QMap>
#include <QObject>
#include <QStringList>

#include <memory>

#include "arp/launcher/config.h"

namespace arp {
namespace core {
class RotatingFile;
}  // namespace core

namespace launcher {

// 进程状态。状态名（stateName）用于状态查询输出，全部是小写英文。
enum class ProcessState {
    Pending,     // 还没启动：非自启动，或者依赖还没就绪。
    Starting,    // 已拉起，还没就绪。
    Ready,       // 就绪。
    Restarting,  // 崩溃后等退避时间，之后再拉起。
    Failed,      // 窗口内重启次数超过 restart_limit，不再拉起。
    Stopped,     // 被 stopAll 停止。
    Blocked      // 上游失败，本进程不启动，或被停掉。
};

ARP_LAUNCHER_ENGINE_EXPORT QString stateName(ProcessState state);

class ARP_LAUNCHER_ENGINE_EXPORT Launcher : public QObject {
    Q_OBJECT

public:
    // searchDirs 用来找程序（通常是 arp_launcher 所在目录）。config 在构造时拷贝。
    Launcher(const LauncherConfig &config, const QStringList &searchDirs,
             QObject *parent = nullptr);
    ~Launcher() override;

    // 检查依赖有没有环，打开日志，然后启动依赖已满足的自启动进程。
    // 启动之后的推进由事件循环完成，所以调用方要进入事件循环。
    bool start(QString *error);

    // 逆序停止所有在运行的进程。同步返回，之后不会再重启任何进程。
    void stopAll();

    // 状态快照，每个进程一行，字段用制表符分隔：
    //   name  state  restarts  uptime_ms  last_exit  reason
    // 进程顺序与配置文件里的段名顺序一致。last_exit 为 - 表示还没有退出过。
    QStringList statusLines() const;

    // 事件记录，按发生顺序。格式为「动作 进程名 [其他]」，动作有：
    //   start、ready、exit、crash、restart、failed、blocked、stopped。
    // exit 是正常退出（带退出码）；crash 是崩溃退出：Linux 带 signal=<信号号>，Windows 带
    // code=<异常码>，找到崩溃报告时再带 report=<文件名>（在 <日志目录>/dumps 下）。
    QStringList events() const;

    ProcessState state(const QString &name) const;

signals:
    // 任何状态或事件变化都会发出，状态查询服务可以借它刷新缓存。
    void stateChanged();

private:
    struct JobGuard;
    struct Runtime;

    Runtime *runtime(const QString &name) const;
    qint64 nowMs() const;
    void addEvent(const QString &text);
    void writeLauncherLog(const QString &text);
    void scheduleStart();
    void startProcess(Runtime *rt);
    void readOutput(Runtime *rt, bool fromStderr);
    void drainOutput(Runtime *rt);
    void writeProcessLine(Runtime *rt, const QByteArray &line);
    void markReady(Runtime *rt, const QString &why);
    void onExited(Runtime *rt, int exitCode, bool crashed, bool failedToStart);
    void handleFailure(Runtime *rt, const QString &reason);
    void stopDependents(const QString &name, const QString &reason);
    void terminateProcess(Runtime *rt);
    void haltProcess(Runtime *rt, ProcessState next, const QString &reason);

    LauncherConfig m_config;
    QStringList m_searchDirs;
    QStringList m_names;  // 配置里的顺序，状态输出用。
    QStringList m_order;  // 自启动进程的启动顺序。
    QMap<QString, Runtime *> m_runtimes;
    QStringList m_events;
    std::unique_ptr<arp::core::RotatingFile> m_launcherLog;
    std::unique_ptr<JobGuard> m_job;
    QElapsedTimer m_clock;
    bool m_started;
    bool m_stopping;

    Launcher(const Launcher &) = delete;
    Launcher &operator=(const Launcher &) = delete;
};

}  // namespace launcher
}  // namespace arp

#endif  // ARP_LAUNCHER_LAUNCHER_H
