#ifndef ARP_PROTOCOL_RECEIVE_BUFFER_H
#define ARP_PROTOCOL_RECEIVE_BUFFER_H

#include <QtCore/QByteArray>
#include <QtCore/QVector>

namespace arp {
namespace protocol {

// 收帧的公共做法：按读位置一次扫描整段缓冲，最后一次移走已处理的字节，不逐字节删除；
// 缓冲里只剩一帧的前半截，不设总长上限，一次交来再多字节也不丢有效帧。
inline void consumeFront(QByteArray* rx, int pos)
{
    if (pos >= rx->size()) {
        rx->clear();
    } else if (pos > 0) {
        rx->remove(0, pos);
    }
}

// 输出队列按读位置取，读空时清空，不逐个从队首删除，也不因为调用方取得慢而丢。
template <typename T>
bool takeQueued(QVector<T>* queue, int* head, T* out)
{
    if (out == 0 || *head >= queue->size()) {
        return false;
    }
    *out = queue->at(*head);
    ++*head;
    if (*head >= queue->size()) {
        queue->clear();
        *head = 0;
    }
    return true;
}

}  // namespace protocol
}  // namespace arp

#endif
