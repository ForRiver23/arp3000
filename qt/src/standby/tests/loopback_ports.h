#ifndef ARP_STANDBY_LOOPBACK_PORTS_H
#define ARP_STANDBY_LOOPBACK_PORTS_H

// 主备自检共用：在回环上找一段 TCP 与 UDP 都能绑的连续端口，和每次运行唯一的标签。
//
// 端口只在 kLoopbackPortFirst..kLoopbackPortLast 里找。Linux 的临时端口缺省从 32768 起，
// Windows 从 49152 起，别的进程主动连出去时系统分给它的临时端口不会落进这一段：
// 节点启动前端口被别人的出站连接占走、或者本节点的出站连接自连到对端还没监听的端口，
// 这两种情况都排除了。剩下的竞争只有别的自检同时随机选中同一段，由调用方重试：
// 节点绑不上端口时以 kNodeExitNetworkUnavailable 退出，自检换一段再起。

#include <QCoreApplication>
#include <QHostAddress>
#include <QLatin1Char>
#include <QRandomGenerator>
#include <QString>
#include <QTcpServer>
#include <QUdpSocket>

namespace arp {
namespace standby {

const int kLoopbackPortFirst = 20000;
const int kLoopbackPortLast = 32000;
// 节点绑不上端口时换一段端口重起的次数。
const int kPortAttempts = 5;

// 返回段首端口，找不到返回 -1。只是检查当时空闲，调用方仍要处理节点绑定失败。
inline int allocateLoopbackPortBlock(int count)
{
    const QHostAddress host(QHostAddress::LocalHost);
    for (int attempt = 0; attempt < 64; ++attempt) {
        const int base
            = QRandomGenerator::global()->bounded(kLoopbackPortFirst, kLoopbackPortLast - count);
        bool allFree = true;
        for (int offset = 0; offset < count && allFree; ++offset) {
            const quint16 candidate = static_cast<quint16>(base + offset);
            QTcpServer tcp;
            QUdpSocket udp;
            allFree = tcp.listen(host, candidate) && udp.bind(host, candidate);
        }
        if (allFree) {
            return base;
        }
    }
    return -1;
}

// 进程号加 32 位随机数：实时库实例名、netbus 进程名都用它，并行的自检之间不会重名。
inline QString uniqueRunTag()
{
    return QStringLiteral("%1_%2")
        .arg(QCoreApplication::applicationPid())
        .arg(QRandomGenerator::global()->generate(), 8, 16, QLatin1Char('0'));
}

}  // namespace standby
}  // namespace arp

#endif
