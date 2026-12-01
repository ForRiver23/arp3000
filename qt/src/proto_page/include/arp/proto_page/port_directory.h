#ifndef ARP_PROTO_PAGE_PORT_DIRECTORY_H
#define ARP_PROTO_PAGE_PORT_DIRECTORY_H

#include <QDateTime>
#include <QList>
#include <QMap>
#include <QString>
#include <QtGlobal>

namespace arp {
namespace proto_page {

/* 报文记录没带端口（proto_debug::DebugRecord 的缺省，服务器、实时库等模块的报文）。
 * 别的负数也是端口：前置给没挂通讯口的 61850 装置编的通道号 -(UNITID + 1)（装置 1 是 -2、装置 100 是
 * -101），从 -2 起编，不和这里的 -1 撞（2026-12-01 与前置一起改，原来是 -UNITID，装置 1 撞 -1）。 */
const qint64 kNoPortId = -1;

inline bool hasPort(qint64 portId) { return portId != kNoPortId; }

/* 端口的通断。Unknown：没有来源告诉界面，端口树不画状态灯、不写断了多久。 */
enum class PortLink { Unknown, Up, Down };

/* 前置报没报这个端口的状态。Unknown：没连上前置，不知道；NotReported：连上了，前置没有报这个口
 * （口不归本机、规约前置不支持，或前置没把这类口接进监视）。 */
enum class PortRun { Unknown, Reported, NotReported };

/*
 * 端口树和报文表要的端口信息，写法同组态工具的通讯组态树（docs/ui/studio-frame.md：通讯节点 →
 * 板卡 → 通讯口，端口写「COM1 · IEC 103 · 采集」）。组态里的由宿主读库填好；node 为 -1 的端口
 * 不知道归哪个节点，直接挂在前置规约下。累计计数为 -1 表示发布方没有给，端口树改用窗口打开以后
 * 自己数的条数。
 */
struct PortInfo {
    QString name;          // 端口名：COM1，起了别的名字时 ETH2 110kV保护；61850 装置写装置名
    QString protocolName;  // PROTOCOLS.PROTOCOLNAME（按 CFGCOMMPORT.PORTPROTOCOLID）
    QString usage;         // 用途：采集、监控（CFGCOMMPORT.PORTUSAGE）；空为不写
    // 所属通讯节点的逻辑号：归板卡时取 CFGSECTION.NODEALIAID，否则取 CFGCOMMPORT 的。
    qint64 node = -1;
    // 节点名，同组态树：各台物理机的别名都一样时用别名，否则名称用「/」连起来。
    QString nodeName;
    qint64 board = -1;      // 所属板卡 CFGSECTION.SECTID；-1 为不归板卡
    QString boardName;      // CFGSECTION.SECTNAME
    qint64 boardOrder = 0;  // 板卡在节点里的次序 CFGSECTION.SEQINNODE
    qint64 order = 0;       // 板内序号 CFGCOMMPORT.PORTINSECTID（61850 装置为 UNITID）
    bool opened = true;     // CFGCOMMPORT.IFOPENED 为 1（61850 装置看 RTUNITINFO.POWERON）
    PortRun run = PortRun::Unknown;
    PortLink link = PortLink::Unknown;
    QDateTime downSince;  // link 为 Down 时断开的起始时刻
    qint64 receivedTotal = -1;
    qint64 sentTotal = -1;
};

/*
 * 端口信息的来源（适配层）。报文记录里只有端口编号（CFGCOMMPORT.PORTID）；名称、所属节点和板卡由
 * 宿主从配置库读，通断和累计计数由前置经监视通道报来（页面叠上去）。页面不拥有它以外的东西，只在
 * 界面线程里调用。
 */
class PortDirectory {
public:
    virtual ~PortDirectory() {}
    /* 查不到这个端口时返回假，info 不变。 */
    virtual bool portInfo(qint64 portId, PortInfo *info) const = 0;
    /* 组态里的全部端口，端口树没有报文、前置也没报的也列出来。 */
    virtual QList<qint64> portIds() const = 0;
};

/* 放在内存里的端口表：宿主读好名称后一条条放进来，通断和计数来了再改。 */
class PortTable : public PortDirectory {
public:
    void setPort(qint64 portId, const PortInfo &info);
    void clear();
    int size() const;
    bool portInfo(qint64 portId, PortInfo *info) const override;
    QList<qint64> portIds() const override;

private:
    QMap<qint64, PortInfo> m_ports;
};

}  // namespace proto_page
}  // namespace arp

#endif
