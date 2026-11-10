#ifndef ARP_PROTOCOL_TEST_LOOPBACK_PIPE_H
#define ARP_PROTOCOL_TEST_LOOPBACK_PIPE_H

#include "arp/protocol/types.h"

#include <QtCore/QByteArray>
#include <QtCore/QVector>

namespace arp {
namespace protocol {
namespace test {

// 进程内双向字节队列。可选 netSide（A/B/None），不打开套接字，不依赖真网卡。
struct PipedFrame {
    QByteArray bytes;
    int netSide;

    PipedFrame()
        : netSide(NetSideNone)
    {
    }

    PipedFrame(const QByteArray& frame, int side)
        : bytes(frame)
        , netSide(side)
    {
    }
};

class LoopbackPipe {
public:
    void sendToPeer(const QByteArray& frame, int netSide = NetSideNone)
    {
        m_toPeer.append(PipedFrame(frame, netSide));
    }

    void sendToPeer(const QVector<QByteArray>& frames, const QVector<int>& netSides)
    {
        for (int i = 0; i < frames.size(); ++i) {
            const int side = (i < netSides.size()) ? netSides.at(i) : NetSideNone;
            sendToPeer(frames.at(i), side);
        }
    }

    bool recvForPeer(QByteArray* out, int* netSide = 0)
    {
        return popFront(&m_toPeer, out, netSide);
    }

    void sendToMaster(const QByteArray& frame, int netSide = NetSideNone)
    {
        m_toMaster.append(PipedFrame(frame, netSide));
    }

    void sendToMaster(const QVector<QByteArray>& frames, int netSide = NetSideNone)
    {
        for (int i = 0; i < frames.size(); ++i) {
            sendToMaster(frames.at(i), netSide);
        }
    }

    bool recvForMaster(QByteArray* out, int* netSide = 0)
    {
        return popFront(&m_toMaster, out, netSide);
    }

    int pendingToPeer() const
    {
        return m_toPeer.size();
    }

    int pendingToMaster() const
    {
        return m_toMaster.size();
    }

    void clear()
    {
        m_toPeer.clear();
        m_toMaster.clear();
    }

private:
    static bool popFront(QVector<PipedFrame>* queue, QByteArray* out, int* netSide)
    {
        if (queue == 0 || queue->isEmpty()) {
            return false;
        }
        const PipedFrame frame = queue->takeFirst();
        if (out != 0) {
            *out = frame.bytes;
        }
        if (netSide != 0) {
            *netSide = frame.netSide;
        }
        return true;
    }

    QVector<PipedFrame> m_toPeer;
    QVector<PipedFrame> m_toMaster;
};

}  // namespace test
}  // namespace protocol
}  // namespace arp

#endif
