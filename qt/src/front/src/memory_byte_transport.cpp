#include "arp/front/memory_byte_transport.h"

#include <QtCore/QTimer>

namespace arp {
namespace front {

MemoryByteTransport::MemoryByteTransport(QObject* parent)
    : ByteTransport(parent)
    , m_peer(nullptr)
    , m_open(false)
{
}

void MemoryByteTransport::pair(MemoryByteTransport* first, MemoryByteTransport* second)
{
    first->m_peer = second;
    second->m_peer = first;
}

void MemoryByteTransport::open()
{
    if (m_open) {
        return;
    }
    m_open = true;
    emit opened();
}

void MemoryByteTransport::close()
{
    if (!m_open) {
        return;
    }
    m_open = false;
    emit disconnected();
}

bool MemoryByteTransport::isOpen() const
{
    return m_open;
}

qint64 MemoryByteTransport::write(const QByteArray& bytes)
{
    if (!m_open) {
        setErrorText(tr("内存传输未打开，无法发送"));
        return -1;
    }
    if (m_peer == nullptr) {
        return bytes.size();
    }
    // 异步送达，避免在写入的调用栈里直接回调对端的驱动。对端此时若已关闭，字节丢弃。
    MemoryByteTransport* peer = m_peer;
    const QByteArray copy = bytes;
    QTimer::singleShot(0, peer, [peer, copy]() {
        if (peer->m_open) {
            emit peer->bytesReceived(copy);
        }
    });
    return bytes.size();
}

}  // namespace front
}  // namespace arp
