#ifndef ARP_PROTO_PAGE_PORT_DIRECTORY_H
#define ARP_PROTO_PAGE_PORT_DIRECTORY_H

#include <QDateTime>
#include <QMap>
#include <QString>
#include <QtGlobal>

namespace arp {
namespace proto_page {

/* 端口的通断。Unknown：没有来源告诉界面，端口树不画状态灯、不写断了多久。 */
enum class PortLink { Unknown, Up, Down };

/* 端口树和报文表要的端口信息。名称取 CFGCOMMPORT.PORTNAME，规约名取 PROTOCOLS.PROTOCOLNAME
 * （按 CFGCOMMPORT.PORTPROTOCOLID 对 PROTOCOLS.PROTOCOLID）。累计计数为 -1 表示发布方没有给，
 * 端口树改用窗口打开以后自己数的条数。 */
struct PortInfo {
    QString name;
    QString protocolName;
    PortLink link = PortLink::Unknown;
    QDateTime downSince;  // link 为 Down 时断开的起始时刻
    qint64 receivedTotal = -1;
    qint64 sentTotal = -1;
};

/*
 * 端口信息的来源（适配层）。报文记录里只有端口编号（CFGCOMMPORT.PORTID）；名称、规约名、
 * 通断和累计计数由宿主给：客户端从配置库读名称；通断和累计计数要前置通讯分道提供
 * （docs/ui/protocol-monitor.md 第 6 节第 2、3 条），在那之前 link 为 Unknown、计数为 -1。
 * 页面不拥有它以外的东西，只在界面线程里调用。
 */
class PortDirectory {
public:
    virtual ~PortDirectory() {}
    /* 查不到这个端口时返回假，info 不变。 */
    virtual bool portInfo(qint64 portId, PortInfo *info) const = 0;
};

/* 放在内存里的端口表：宿主读好名称后一条条放进来，通断和计数来了再改。 */
class PortTable : public PortDirectory {
public:
    void setPort(qint64 portId, const PortInfo &info);
    void clear();
    int size() const;
    bool portInfo(qint64 portId, PortInfo *info) const override;

private:
    QMap<qint64, PortInfo> m_ports;
};

}  // namespace proto_page
}  // namespace arp

#endif
