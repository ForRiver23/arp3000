// 进程状态查询：本地套接字（Linux 上是 Unix 域套接字，Windows 上是命名管道）。
//
// 只读：客户端连上来，服务端写一份快照然后断开，客户端不能发命令。
// 协议版本 2（UTF-8 文本，LF 换行）：
//   arp_launcher_status 2
//   <Launcher::statusLines() 的每一行：name state pid restarts uptime_ms last_exit reason>
//   end
// readStatus 同时接受版本 1（没有 pid 字段），读出来统一成版本 2 的字段，pid 为 "-"。
// 套接字名由调用方决定。正式运行用配置里的 status_name；自检必须用每次运行唯一的名字，
// 见 CLAUDE.md「自检隔离」。

#ifndef ARP_LAUNCHER_STATUS_SERVER_H
#define ARP_LAUNCHER_STATUS_SERVER_H

#include "arp/launcher/export.h"

#include <QObject>
#include <QString>
#include <QStringList>

class QLocalServer;

namespace arp {
namespace launcher {

class Launcher;

class ARP_LAUNCHER_ENGINE_EXPORT StatusServer : public QObject {
    Q_OBJECT

public:
    // source 必须比本对象活得久。
    explicit StatusServer(const Launcher *source, QObject *parent = nullptr);

    // 在本地套接字 name 上监听。之前残留的同名套接字会先被清掉。
    bool listen(const QString &name, QString *error);

    // 停止监听，已连接的客户端不受影响。
    void close();

private slots:
    void onConnection();

private:
    const Launcher *m_source;
    QLocalServer *m_server;
};

// 客户端：连接 name，读取一份快照。成功时 lines 里是每个进程一行（与 statusLines 相同），
// 不含协议头和 end。
ARP_LAUNCHER_ENGINE_EXPORT bool readStatus(const QString &name, int timeoutMs, QStringList *lines,
                                           QString *error);

}  // namespace launcher
}  // namespace arp

#endif  // ARP_LAUNCHER_STATUS_SERVER_H
