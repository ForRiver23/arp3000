#ifndef ARP_CLIENT_PROCESS_GUARD_H
#define ARP_CLIENT_PROCESS_GUARD_H

#include "arp/launcher/config.h"

#include <QObject>
#include <QString>
#include <QStringList>

#include <memory>

namespace arp {
namespace launcher {
class Launcher;
class StatusServer;
} // namespace launcher

namespace client {

/*
 * 任务栏负责进程守护：读 launcher.ini，用 arp_launcher 的引擎按依赖拉起后台进程、崩溃后退避重启，
 * 任务栏退出时逆序停止。配置里指向任务栏自己的那一项跳过，别的进程对它的依赖视为已满足。
 * 本机已有守护在同名状态套接字上应答（arp_launcher 或另一个任务栏）时不再拉起，免得重复启动。
 * 自己守护时也在该套接字上应答，供排查和其他守护判重。
 */
class ProcessGuard : public QObject {
    Q_OBJECT

public:
    explicit ProcessGuard(QObject *parent = nullptr);
    ~ProcessGuard() override;

    /* 安装根下的 conf/launcher.ini（程序在 bin/ 里）。 */
    static QString defaultConfigPath();

    /* 配置有问题或拉起失败时返回 false，error 是原因。已有别的守护时返回 true，但不守护。 */
    bool start(const QString &configPath, QString *error);
    /* 逆序停止全部受守护进程，之后不再重启。 */
    void stop();
    bool isGuarding() const;
    /* 受守护的进程名（已去掉任务栏自己）。 */
    QStringList processNames() const;

signals:
    /* 受守护进程出了问题（异常退出正在重启、重启超限、因上游故障未启动），text 给任务栏信息区。 */
    void processFault(const QString &text);

private:
    void onStateChanged();
    QString faultText(const QString &event) const;
    QString reasonOf(const QString &name) const;

    launcher::LauncherConfig m_config;
    QStringList m_searchDirs;
    std::unique_ptr<launcher::Launcher> m_launcher;
    std::unique_ptr<launcher::StatusServer> m_status;
    int m_seenEvents;

    ProcessGuard(const ProcessGuard &) = delete;
    ProcessGuard &operator=(const ProcessGuard &) = delete;
};

} // namespace client
} // namespace arp

#endif
