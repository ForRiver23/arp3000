#ifndef ARP_COMMCFG_COMM_TREE_EDITOR_H
#define ARP_COMMCFG_COMM_TREE_EDITOR_H

#include "arp/commcfg/studio_export.h"

#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>

#include <memory>

class QUndoCommand;
class QUndoStack;

namespace arp {
namespace studio {
class StudioStore;
}  // namespace studio

namespace commcfg {

enum class PortKind { Serial, Network, Can, Other };
enum class PortUse { Acquisition, Monitoring };

/*
 * 通讯组态树的数据操作（不含界面）：板卡、端口的增删，装置、调度通道、主机转发的挂接，端口用途与规约参数。
 * 每个操作是撤销栈上的一条命令，直接写 StudioStore（接库时随即写库），撤销按原值写回。
 * 挂接规则见 qt/src/commcfg/README.md：装置写 PORTLOGICID、NODEALIAID、SECTID、MAINPORTINSECTID，
 * 读时按 arp_config 的 portIndexOfUnit；调度通道写 NODEALIAID、SECTALIAID、SLAVEPORTINSECTID；
 * 主机转发写 NODEALIAID、SECTID、MASTERPORTINSECTID。删端口、删板卡时挂在上面的东西不删，只清挂接列。
 * 规约参数写端口的保留信息列（「键=值」），不认识的内容原样保留，超过列宽（480 字节）拒绝。
 * 失败时返回空或 false，error 是给运行维护人员看的原因。
 */
class ARP_COMMCFG_STUDIO_EXPORT CommTreeEditor {
public:
    CommTreeEditor(arp::studio::StudioStore *store, QUndoStack *undo);

    // 查询：返回主键，按序号排。
    // 通讯节点的逻辑号（NODEALIAID）：只算通讯类节点（arp::studio::isCommNodeType），主备物理机合一。
    QStringList nodeAliases() const;
    // 一个逻辑通讯节点下的物理机（RTNODEINFO.NODEID，只算通讯类节点）。
    QStringList machinesOfNode(const QString &nodeAlias) const;
    // 一个逻辑通讯节点各板卡上的端口（按板卡、板内序号排）。
    QStringList portsOfNode(const QString &nodeAlias) const;
    QStringList boardsOfNode(const QString &nodeAlias) const;
    QStringList portsOfBoard(const QString &sectId) const;
    QStringList portsWithoutBoard() const;
    // 全部采集口（对下可挂装置的端口，按节点、板卡、板内序号及游离端口排）。
    QStringList acquisitionPorts() const;
    // 为 portId 建议下一个未占用的装置通讯地址（从 1 起递增，跳过已挂载同口装置的地址）。
    QString suggestCommAddr(const QString &portId, const QString &excludeUnitId = QString()) const;
    QStringList unitsOfPort(const QString &portId) const;
    QStringList unitsWithoutPort() const;
    QString portOfUnit(int unitRow) const;
    QStringList dispatchesOfPort(const QString &portId) const;
    QStringList hostsOfPort(const QString &portId) const;
    QStringList dispatchesWithoutPort() const;
    QStringList hostsWithoutPort() const;
    PortKind portKind(const QString &portId) const;
    PortUse portUse(const QString &portId) const;
    QString protocolParam(const QString &portId, const QString &key) const;

    // 增删与挂接。
    QString addBoard(const QString &nodeAlias, const QString &sectModelId, QString *error);
    int addDefaultPorts(const QString &sectId, QString *error);
    QString addPort(const QString &sectId, PortKind kind, QString *error);
    bool removePort(const QString &portId, QString *error);
    bool removeBoard(const QString &sectId, QString *error);
    bool mountUnit(const QString &unitId, const QString &portId, QString *error);
    // 一次挂一批装置（一条撤销命令）。返回挂了几台，失败返回 -1。
    int mountUnits(const QStringList &unitIds, const QString &portId, QString *error);
    bool unmountUnit(const QString &unitId, QString *error);
    QString addDispatch(const QString &portId, QString *error);
    bool mountDispatch(const QString &diaoduId, const QString &portId, QString *error);
    QString addHost(const QString &portId, QString *error);
    bool mountHost(const QString &hostId, const QString &portId, QString *error);
    bool setPortUse(const QString &portId, PortUse use, QString *error);
    bool setProtocolParam(const QString &portId, const QString &key, const QString &value,
                          QString *error);

private:
    QString cellOf(const QString &table, const QString &key, const QString &column) const;
    int rowOf(const QString &table, const QString &key) const;
    QString nextValue(const QString &table, const QString &column, const QStringList &taken) const;
    QStringList portsMatching(const QString &column, const QString &value) const;
    QString portOfDispatch(int row) const;
    QString portOfHost(int row) const;
    void addPortDefaults(const QString &sectId, PortKind kind, const QString &portId,
                         const QString &logicId, const QString &inSect, QHash<QString, QString> *values) const;
    void appendMountUnitCommands(const QString &unitId, const QString &portId,
                                 QSet<qlonglong> *usedAddrs,
                                 const std::shared_ptr<QString> &pushError, QUndoCommand *parent);
    void unmountChildren(const QString &portId, const std::shared_ptr<QString> &pushError,
                         QUndoCommand *parent);
    bool push(QUndoCommand *command, std::shared_ptr<QString> *pushError, QString *error);

    arp::studio::StudioStore *m_store;
    QUndoStack *m_undo;
};

}  // namespace commcfg
}  // namespace arp

#endif
