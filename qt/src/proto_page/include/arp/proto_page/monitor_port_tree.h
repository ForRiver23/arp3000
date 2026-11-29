#ifndef ARP_PROTO_PAGE_MONITOR_PORT_TREE_H
#define ARP_PROTO_PAGE_MONITOR_PORT_TREE_H

#include "arp/proto_page/aligned_record.h"
#include "arp/proto_page/port_directory.h"

#include <QIcon>
#include <QList>
#include <QMap>
#include <QSet>
#include <QStringList>
#include <QWidget>

class QLabel;
class QTreeWidget;
class QTreeWidgetItem;

namespace arp {
namespace proto_page {

/*
 * 报文监视左栏（docs/ui/protocol-monitor.md 第 2 节）：按模块分组的端口树。前置规约下照组态树分
 * 通讯节点、板卡，端口一行写状态灯、端口名和收发条数（断开时写断了多久）；组态里的端口全部列出，
 * 没在跑的灰显并写原因（未启用、前置未报）。组态里没有的端口（只见于报文或前置报的状态）直接挂在
 * 前置规约下。下面是收、发、解析失败的合计。条数是窗口打开以后收到的（含被过滤掉的）；端口信息给了
 * 发布方的累计计数时改写累计数。单击端口、板卡、节点或模块只看它，Ctrl 多选；选择变了发
 * selectionChanged。
 */
class MonitorPortTree : public QWidget {
    Q_OBJECT

public:
    struct Counts {
        qint64 received = 0;
        qint64 sent = 0;
        qint64 errors = 0;
    };

    explicit MonitorPortTree(QWidget *parent = nullptr);

    /* 端口名、所属节点和板卡、通断的来源，不拥有，可以为空。换了来源时前置规约下重新排。 */
    void setPortDirectory(const PortDirectory *directory);
    void noteRecords(const MonitorRecordList &records);
    /* 发布方报来状态的端口也列出来（还没有报文时）。 */
    void addPorts(const QList<qint64> &portIds);
    void clearCounts();
    /* 重写通断、断开时长和没在跑的原因（页面每秒调一次，前置连上、断开时也调）。 */
    void refreshLinks();

    /* 选中的端口；选中节点、板卡时是它下面的全部端口。 */
    QSet<qint64> selectedPorts() const;
    QSet<int> selectedModules() const;
    /* 自检和宿主用：选中这些端口（同单击、Ctrl 单击）。 */
    void selectPorts(const QList<qint64> &portIds);
    QList<qint64> ports() const;
    /* 端口那一行第二列写的字。 */
    QString portStatusText(qint64 portId) const;
    /* 端口挂在哪里：从模块往下各级的字（前置规约、节点、板卡），不含端口自己。 */
    QStringList portPath(qint64 portId) const;
    /* 端口那一行是不是灰显（没在跑）。 */
    bool portIdle(qint64 portId) const;
    /* 端口那一行状态灯画的通断。 */
    PortLink portLink(qint64 portId) const;
    Counts totals() const;

signals:
    void selectionChanged();

private:
    void rebuildPorts();
    QTreeWidgetItem *portItem(qint64 portId);
    QTreeWidgetItem *nodeItem(const PortInfo &info);
    QTreeWidgetItem *boardItem(const PortInfo &info);
    QIcon lampIcon(PortLink link);
    void refreshPortItem(QTreeWidgetItem *item);
    void refreshModuleItem(int module);
    void refreshTotals();

    QTreeWidget *m_tree;
    QLabel *m_totals;
    QList<QTreeWidgetItem *> m_moduleItems;
    QMap<qint64, QTreeWidgetItem *> m_portItems;
    QMap<qint64, QTreeWidgetItem *> m_nodeItems;   // 按 NODEALIAID
    QMap<qint64, QTreeWidgetItem *> m_boardItems;  // 按 SECTID
    QIcon m_lamps[3];                              // 按 PortLink 画好的状态灯，字高变了再画
    int m_lampSide;
    QMap<qint64, Counts> m_portCounts;
    QList<Counts> m_moduleCounts;
    Counts m_total;
    const PortDirectory *m_directory;
};

}  // namespace proto_page
}  // namespace arp

#endif
