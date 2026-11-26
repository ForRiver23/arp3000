#ifndef ARP_FRONT_BYTE_TRANSPORT_H
#define ARP_FRONT_BYTE_TRANSPORT_H

#include "arp/front/export.h"

#include <QtCore/QByteArray>
#include <QtCore/QObject>
#include <QtCore/QString>

namespace arp {
namespace front {

// 字节传输抽象。规约会话只认字节，底下是 TCP 还是串口由实现决定。
// open() 可以是异步的：连上或打开后发 opened()；失败发 errorOccurred()；
// 已打开的链路断开（对端关闭、设备拔出、本地 close）发 disconnected()。
class ARP_FRONT_TRANSPORT_EXPORT ByteTransport : public QObject {
    Q_OBJECT
public:
    explicit ByteTransport(QObject* parent = nullptr);
    virtual ~ByteTransport();

    ByteTransport(const ByteTransport&) = delete;
    ByteTransport& operator=(const ByteTransport&) = delete;

    virtual void open() = 0;
    virtual void close() = 0;
    virtual bool isOpen() const = 0;
    // 返回本次写入的字节数，失败返回 -1，原因见 errorText()。
    virtual qint64 write(const QByteArray& bytes) = 0;

    // 最近一次错误的文本（系统错误串或中文说明）。
    QString errorText() const;

signals:
    void opened();
    void disconnected();
    void bytesReceived(const QByteArray& bytes);
    void errorOccurred(const QString& text);

protected:
    void setErrorText(const QString& text);

private:
    QString m_errorText;
};

}  // namespace front
}  // namespace arp

#endif
