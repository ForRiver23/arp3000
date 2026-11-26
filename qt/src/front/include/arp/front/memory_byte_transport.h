#ifndef ARP_FRONT_MEMORY_BYTE_TRANSPORT_H
#define ARP_FRONT_MEMORY_BYTE_TRANSPORT_H

#include "arp/front/export.h"

#include "arp/front/byte_transport.h"

namespace arp {
namespace front {

// 进程内的一对字节传输：一端写入的字节，异步（下一轮事件循环）送到另一端的 bytesReceived。
// 没有真的串口或虚拟串口时，自检用它代替串口，覆盖 RTU 与 103 的收发、超时和重发。
// 只有两端都已 open 时字节才送达；写入时对端未打开则丢弃，与真实串口一样。
class ARP_FRONT_TRANSPORT_EXPORT MemoryByteTransport : public ByteTransport {
    Q_OBJECT
public:
    explicit MemoryByteTransport(QObject* parent = nullptr);

    // 把两端连起来。两端的写入互相送到对方。
    static void pair(MemoryByteTransport* first, MemoryByteTransport* second);

    void open() override;
    void close() override;
    bool isOpen() const override;
    qint64 write(const QByteArray& bytes) override;

private:
    MemoryByteTransport* m_peer;
    bool m_open;
};

}  // namespace front
}  // namespace arp

#endif
