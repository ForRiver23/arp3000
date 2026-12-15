#include "arp/commcfg/comm_tree_editor.h"

#include "comm_conventions.h"

#include "arp/config/comm_mount.h"
#include "arp/studio/param_spec.h"
#include "arp/studio/schema.h"
#include "arp/studio/studio_store.h"

#include <QCoreApplication>
#include <QUndoCommand>
#include <QUndoStack>

#include <algorithm>
#include <cstddef>
#include <memory>

namespace arp {
namespace commcfg {

namespace {

using arp::studio::RecordRow;
using arp::studio::StudioStore;

const QString kNodes = QStringLiteral("RTNODEINFO");
const QString kBoards = QStringLiteral("CFGSECTION");
const QString kBoardModels = QStringLiteral("SECTMODEL");
const QString kPortModels = QStringLiteral("PORTMODEL");
const QString kPorts = QStringLiteral("CFGCOMMPORT");
const QString kUnits = QStringLiteral("RTUNITINFO");
const QString kDispatches = QStringLiteral("CFGDIAODU");
const QString kHosts = QStringLiteral("CFGHOST");

QString trEditor(const char *text) {
    return QCoreApplication::translate("arp::commcfg::CommTreeEditor", text);
}

QString keyColumn(const QString &table) {
    const arp::studio::TableDef *def = arp::studio::findTable(table);
    return def == nullptr ? QString() : def->primaryKey;
}

void setError(QString *error, const QString &text) {
    if (error != nullptr) {
        *error = text;
    }
}

/*
 * 撤销栈上的一行改动：新增、删除或改几列。构造时记下原值，redo 写新值，undo 写回原值。
 * 写库失败记进同步 push 期的弱引用错误槽（只记第一个）；push 结束后错误槽立即释放，
 * 避免栈上或临时 CommTreeEditor 析构后撤销/重做遇错写入悬空指针。
 */
class RowCommand : public QUndoCommand {
public:
    enum Kind { Insert, Remove, Update };

    RowCommand(StudioStore *store, Kind kind, const QString &table, const QString &key,
               const QHash<QString, QString> &values, const std::shared_ptr<QString> &error,
               QUndoCommand *parent)
        : QUndoCommand(parent), m_store(store), m_kind(kind), m_table(table), m_key(key),
          m_after(values), m_before(), m_snapshot(), m_error(error) {
        if (store == nullptr) {
            return;
        }
        const int row = store->findRow(table, keyColumn(table), key);
        if (kind == Remove && row >= 0) {
            m_snapshot = store->row(table, row);
        } else if (kind == Update && row >= 0) {
            for (QHash<QString, QString>::const_iterator it = values.constBegin(); it != values.constEnd(); ++it) {
                m_before.insert(it.key(), store->cell(table, row, it.key()));
            }
        } else if (kind == Insert) {
            m_snapshot = store->blankRow(table);
            const arp::studio::TableDef *def = arp::studio::findTable(table);
            for (QHash<QString, QString>::const_iterator it = values.constBegin(); it != values.constEnd(); ++it) {
                const int column = def == nullptr ? -1 : def->indexOf(it.key());
                if (column >= 0) {
                    m_snapshot[column] = it.value();
                }
            }
        }
    }

    void redo() override {
        if (m_kind == Insert) {
            insert();
        } else if (m_kind == Remove) {
            remove();
        } else {
            update(m_after);
        }
    }

    void undo() override {
        if (m_kind == Insert) {
            remove();
        } else if (m_kind == Remove) {
            insert();
        } else {
            update(m_before);
        }
    }

private:
    void note(bool ok, const QString &text) {
        if (ok) {
            return;
        }
        const std::shared_ptr<QString> sink = m_error.lock();
        if (sink && sink->isEmpty()) {
            *sink = text.isEmpty() ? trEditor("写库失败") : text;
        }
    }

    void insert() {
        if (m_store == nullptr) {
            note(false, trEditor("数据存储未初始化"));
            return;
        }
        QString text;
        note(m_store->insertRow(m_table, m_snapshot, &text), text);
    }

    void remove() {
        if (m_store == nullptr) {
            note(false, trEditor("数据存储未初始化"));
            return;
        }
        QString text;
        const int row = m_store->findRow(m_table, keyColumn(m_table), m_key);
        if (row < 0) {
            note(false, trEditor("目标记录不存在"));
            return;
        }
        note(m_store->removeRow(m_table, row, &text), text);
    }

    void update(const QHash<QString, QString> &values) {
        if (m_store == nullptr) {
            note(false, trEditor("数据存储未初始化"));
            return;
        }
        QString text;
        const int row = m_store->findRow(m_table, keyColumn(m_table), m_key);
        if (row < 0) {
            note(false, trEditor("目标记录不存在"));
            return;
        }
        note(m_store->updateCells(m_table, row, values, &text), text);
    }

    StudioStore *m_store;
    Kind m_kind;
    QString m_table;
    QString m_key;
    QHash<QString, QString> m_after;
    QHash<QString, QString> m_before;
    RecordRow m_snapshot;
    std::weak_ptr<QString> m_error;
};

qlonglong number(const QString &text, bool *ok = nullptr) {
    return text.trimmed().toLongLong(ok);
}

/* 主键按某一列的数值排序。 */
void sortByColumn(const StudioStore *store, const QString &table, const QString &column, QStringList *keys) {
    const QString key = keyColumn(table);
    std::stable_sort(keys->begin(), keys->end(), [store, &table, &column, &key](const QString &a, const QString &b) {
        return number(store->cell(table, store->findRow(table, key, a), column))
               < number(store->cell(table, store->findRow(table, key, b), column));
    });
}

}  // namespace

CommTreeEditor::CommTreeEditor(arp::studio::StudioStore *store, QUndoStack *undo)
    : m_store(store), m_undo(undo) {}

QString CommTreeEditor::cellOf(const QString &table, const QString &key, const QString &column) const {
    const int row = rowOf(table, key);
    return row < 0 ? QString() : m_store->cell(table, row, column);
}

int CommTreeEditor::rowOf(const QString &table, const QString &key) const {
    return m_store->findRow(table, keyColumn(table), key);
}

QString CommTreeEditor::nextValue(const QString &table, const QString &column, const QStringList &taken) const {
    qlonglong top = 0;
    for (int i = 0; i < m_store->rowCount(table); ++i) {
        top = qMax(top, number(m_store->cell(table, i, column)));
    }
    for (int i = 0; i < taken.size(); ++i) {
        top = qMax(top, number(taken.at(i)));
    }
    return QString::number(top + 1);
}

// 通讯节点：只有承担对上、对下规约的节点类型（arp::studio::isCommNodeType），按逻辑号去重、按数值排；
// 服务器、客户端、工程师站、WEB、五防客户端等不进通讯组态（不做兼容兜底，用户 2026-11-25）。
QStringList CommTreeEditor::nodeAliases() const {
    QStringList aliases;
    for (int i = 0; i < m_store->rowCount(kNodes); ++i) {
        if (!arp::studio::isCommNodeType(m_store->cell(kNodes, i, QStringLiteral("NODETYPE")))) {
            continue;
        }
        const QString alias = m_store->cell(kNodes, i, QStringLiteral("NODEALIAID")).trimmed();
        bool known = alias.isEmpty();
        for (int k = 0; k < aliases.size() && !known; ++k) {
            known = arp::studio::sameKey(aliases.at(k), alias);
        }
        if (!known) {
            aliases.append(alias);
        }
    }
    std::sort(aliases.begin(), aliases.end(),
              [](const QString &a, const QString &b) { return number(a) < number(b); });
    return aliases;
}

QStringList CommTreeEditor::machinesOfNode(const QString &nodeAlias) const {
    QStringList machines;
    for (int i = 0; i < m_store->rowCount(kNodes); ++i) {
        if (arp::studio::isCommNodeType(m_store->cell(kNodes, i, QStringLiteral("NODETYPE"))) &&
            arp::studio::sameKey(m_store->cell(kNodes, i, QStringLiteral("NODEALIAID")),
                                 nodeAlias)) {
            machines.append(m_store->primaryKeyOf(kNodes, i));
        }
    }
    sortByColumn(m_store, kNodes, QStringLiteral("NODEID"), &machines);
    return machines;
}

QStringList CommTreeEditor::portsOfNode(const QString &nodeAlias) const {
    QStringList ports;
    const QStringList boards = boardsOfNode(nodeAlias);
    for (int b = 0; b < boards.size(); ++b) {
        ports.append(portsOfBoard(boards.at(b)));
    }
    return ports;
}

QStringList CommTreeEditor::boardsOfNode(const QString &nodeAlias) const {
    QStringList boards;
    for (int i = 0; i < m_store->rowCount(kBoards); ++i) {
        if (arp::studio::sameKey(m_store->cell(kBoards, i, QStringLiteral("NODEALIAID")), nodeAlias)) {
            boards.append(m_store->primaryKeyOf(kBoards, i));
        }
    }
    sortByColumn(m_store, kBoards, QStringLiteral("SEQINNODE"), &boards);
    return boards;
}

QStringList CommTreeEditor::portsMatching(const QString &column, const QString &value) const {
    QStringList ports;
    for (int i = 0; i < m_store->rowCount(kPorts); ++i) {
        if (arp::studio::sameKey(m_store->cell(kPorts, i, column), value)) {
            ports.append(m_store->primaryKeyOf(kPorts, i));
        }
    }
    sortByColumn(m_store, kPorts, QStringLiteral("PORTINSECTID"), &ports);
    return ports;
}

QStringList CommTreeEditor::portsOfBoard(const QString &sectId) const {
    return portsMatching(QStringLiteral("SECTID"), sectId);
}

QStringList CommTreeEditor::portsWithoutBoard() const {
    QStringList ports;
    for (int i = 0; i < m_store->rowCount(kPorts); ++i) {
        if (rowOf(kBoards, m_store->cell(kPorts, i, QStringLiteral("SECTID"))) < 0) {
            ports.append(m_store->primaryKeyOf(kPorts, i));
        }
    }
    return ports;
}

QStringList CommTreeEditor::acquisitionPorts() const {
    QStringList result;
    const QStringList aliases = nodeAliases();
    for (int n = 0; n < aliases.size(); ++n) {
        const QStringList ports = portsOfNode(aliases.at(n));
        for (int p = 0; p < ports.size(); ++p) {
            if (portUse(ports.at(p)) == PortUse::Acquisition) {
                result.append(ports.at(p));
            }
        }
    }
    const QStringList loose = portsWithoutBoard();
    for (int i = 0; i < loose.size(); ++i) {
        if (portUse(loose.at(i)) == PortUse::Acquisition && !result.contains(loose.at(i))) {
            result.append(loose.at(i));
        }
    }
    return result;
}

QString CommTreeEditor::suggestCommAddr(const QString &portId, const QString &excludeUnitId) const {
    QSet<qlonglong> used;
    const QStringList mounted = unitsOfPort(portId);
    for (int i = 0; i < mounted.size(); ++i) {
        if (!excludeUnitId.isEmpty() && arp::studio::sameKey(mounted.at(i), excludeUnitId)) {
            continue;
        }
        bool ok = false;
        const qlonglong addr = number(cellOf(kUnits, mounted.at(i), QStringLiteral("COMMADDR")), &ok);
        if (ok && addr > 0) {
            used.insert(addr);
        }
    }
    qlonglong next = 1;
    while (used.contains(next)) {
        ++next;
    }
    return QString::number(next);
}

// 装置挂的端口：规则与前置共用（arp_config 的 portIndexOfUnit）。
QString CommTreeEditor::portOfUnit(int unitRow) const {
    QVector<arp::config::PortMount> ports;
    for (int i = 0; i < m_store->rowCount(kPorts); ++i) {
        arp::config::PortMount port;
        port.PORTLOGICID = number(m_store->cell(kPorts, i, QStringLiteral("PORTLOGICID")));
        port.NODEALIAID = number(m_store->cell(kPorts, i, QStringLiteral("NODEALIAID")));
        port.SECTID = number(m_store->cell(kPorts, i, QStringLiteral("SECTID")));
        port.PORTINSECTID = number(m_store->cell(kPorts, i, QStringLiteral("PORTINSECTID")));
        ports.append(port);
    }
    arp::config::UnitMount unit;
    const QString logic = m_store->cell(kUnits, unitRow, QStringLiteral("PORTLOGICID"));
    const QString sect = m_store->cell(kUnits, unitRow, QStringLiteral("SECTID"));
    const QString inSect = m_store->cell(kUnits, unitRow, QStringLiteral("MAINPORTINSECTID"));
    unit.hasPortLogicId = !logic.trimmed().isEmpty();
    unit.PORTLOGICID = number(logic);
    unit.hasSectId = !sect.trimmed().isEmpty();
    unit.SECTID = number(sect);
    unit.NODEALIAID = number(m_store->cell(kUnits, unitRow, QStringLiteral("NODEALIAID")));
    unit.hasMainPortInSectId = !inSect.trimmed().isEmpty();
    unit.MAINPORTINSECTID = number(inSect);
    const int index = arp::config::portIndexOfUnit(unit, ports);
    return index < 0 ? QString() : m_store->primaryKeyOf(kPorts, index);
}

// 调度通道挂的端口：同节点、板卡别名为 SECTALIAID 的板卡上、板内序号为 SLAVEPORTINSECTID 的端口（与前置一致）。
QString CommTreeEditor::portOfDispatch(int row) const {
    const QString node = m_store->cell(kDispatches, row, QStringLiteral("NODEALIAID"));
    const QString alias = m_store->cell(kDispatches, row, QStringLiteral("SECTALIAID"));
    const QString inSect = m_store->cell(kDispatches, row, QStringLiteral("SLAVEPORTINSECTID"));
    if (inSect.trimmed().isEmpty()) {
        return QString();
    }
    for (int i = 0; i < m_store->rowCount(kPorts); ++i) {
        const QString board = m_store->cell(kPorts, i, QStringLiteral("SECTID"));
        if (arp::studio::sameKey(m_store->cell(kPorts, i, QStringLiteral("NODEALIAID")), node)
            && arp::studio::sameKey(m_store->cell(kPorts, i, QStringLiteral("PORTINSECTID")), inSect)
            && arp::studio::sameKey(cellOf(kBoards, board, QStringLiteral("SECTALIAID")), alias)) {
            return m_store->primaryKeyOf(kPorts, i);
        }
    }
    return QString();
}

// 主机转发挂的端口：同节点、同板卡（SECTID）、板内序号为 MASTERPORTINSECTID 的端口。
QString CommTreeEditor::portOfHost(int row) const {
    const QString node = m_store->cell(kHosts, row, QStringLiteral("NODEALIAID"));
    const QString board = m_store->cell(kHosts, row, QStringLiteral("SECTID"));
    const QString inSect = m_store->cell(kHosts, row, QStringLiteral("MASTERPORTINSECTID"));
    if (inSect.trimmed().isEmpty() || board.trimmed().isEmpty()) {
        return QString();
    }
    for (int i = 0; i < m_store->rowCount(kPorts); ++i) {
        if (arp::studio::sameKey(m_store->cell(kPorts, i, QStringLiteral("NODEALIAID")), node)
            && arp::studio::sameKey(m_store->cell(kPorts, i, QStringLiteral("SECTID")), board)
            && arp::studio::sameKey(m_store->cell(kPorts, i, QStringLiteral("PORTINSECTID")), inSect)) {
            return m_store->primaryKeyOf(kPorts, i);
        }
    }
    return QString();
}

QStringList CommTreeEditor::unitsOfPort(const QString &portId) const {
    QStringList units;
    for (int i = 0; i < m_store->rowCount(kUnits); ++i) {
        if (portOfUnit(i) == portId) {
            units.append(m_store->primaryKeyOf(kUnits, i));
        }
    }
    return units;
}

QStringList CommTreeEditor::unitsWithoutPort() const {
    return unitsOfPort(QString());
}

QStringList CommTreeEditor::dispatchesOfPort(const QString &portId) const {
    QStringList rows;
    for (int i = 0; i < m_store->rowCount(kDispatches); ++i) {
        if (portOfDispatch(i) == portId) {
            rows.append(m_store->primaryKeyOf(kDispatches, i));
        }
    }
    return rows;
}

QStringList CommTreeEditor::hostsOfPort(const QString &portId) const {
    QStringList rows;
    for (int i = 0; i < m_store->rowCount(kHosts); ++i) {
        if (portOfHost(i) == portId) {
            rows.append(m_store->primaryKeyOf(kHosts, i));
        }
    }
    return rows;
}

QStringList CommTreeEditor::dispatchesWithoutPort() const {
    return dispatchesOfPort(QString());
}

QStringList CommTreeEditor::hostsWithoutPort() const {
    return hostsOfPort(QString());
}

PortKind CommTreeEditor::portKind(const QString &portId) const {
    const int type = static_cast<int>(number(cellOf(kPorts, portId, QStringLiteral("PORTTYPE"))));
    if (isSerialPortType(type)) {
        return PortKind::Serial;
    }
    if (type == kPortTypeNetwork) {
        return PortKind::Network;
    }
    return type == kPortTypeCan ? PortKind::Can : PortKind::Other;
}

PortUse CommTreeEditor::portUse(const QString &portId) const {
    const QString raw = cellOf(kPorts, portId, QStringLiteral("PORTUSAGE")).trimmed();
    if (raw.isEmpty()) {
        return PortUse::Acquisition;
    }
    return number(raw) == kPortUsageMonitoring ? PortUse::Monitoring : PortUse::Acquisition;
}

QString CommTreeEditor::protocolParam(const QString &portId, const QString &key) const {
    return arp::config::resInfoValues(cellOf(kPorts, portId, QStringLiteral("RESINFO"))).value(key);
}

bool CommTreeEditor::push(QUndoCommand *command, std::shared_ptr<QString> *pushError,
                          QString *error) {
    if (m_undo == nullptr) {
        delete command;
        if (pushError != nullptr) {
            pushError->reset();
        }
        setError(error, trEditor("撤销栈未初始化"));
        return false;
    }
    if (pushError != nullptr && *pushError) {
        (*pushError)->clear();
    }
    m_undo->push(command);
    const QString reason = (pushError != nullptr && *pushError) ? **pushError : QString();
    // 同步 push 结束后立即释放错误槽，后续撤销/重做遇错不会访问已离开作用域的调用方内存。
    if (pushError != nullptr) {
        pushError->reset();
    }
    if (reason.isEmpty()) {
        return true;
    }
    // 写库失败：把这条命令已经做了的部分撤回（命令还在栈上，再撤销时各步按原值写回，结果不变）。
    command->undo();
    setError(error, reason);
    return false;
}

QString CommTreeEditor::addBoard(const QString &nodeAlias, const QString &sectModelId, QString *error) {
    const int node = m_store->findRow(kNodes, QStringLiteral("NODEALIAID"), nodeAlias);
    const int model = rowOf(kBoardModels, sectModelId);
    if (node < 0 || model < 0) {
        setError(error, trEditor("节点或板卡型号不存在"));
        return QString();
    }
    if (m_undo == nullptr) {
        setError(error, trEditor("撤销栈未初始化"));
        return QString();
    }
    const QString sectId = m_store->suggestId(kBoards);
    QStringList taken;
    int seq = 0;
    const QStringList boards = boardsOfNode(nodeAlias);
    for (int i = 0; i < boards.size(); ++i) {
        seq = qMax(seq, static_cast<int>(number(cellOf(kBoards, boards.at(i), QStringLiteral("SEQINNODE")))));
    }
    const QString typeName = m_store->cell(kBoardModels, model, QStringLiteral("SECTTYPENAME"));
    QHash<QString, QString> values;
    values.insert(QStringLiteral("SECTID"), sectId);
    values.insert(QStringLiteral("SECTALIAID"), nextValue(kBoards, QStringLiteral("SECTALIAID"), taken));
    values.insert(QStringLiteral("SECTMODELID"), sectModelId);
    values.insert(QStringLiteral("SECTNAME"),
                  QStringLiteral("%1 %2").arg(typeName.isEmpty() ? trEditor("板卡") : typeName).arg(seq + 1));
    values.insert(QStringLiteral("SITEID"), m_store->cell(kNodes, node, QStringLiteral("SITEID")));
    values.insert(QStringLiteral("NODEALIAID"), nodeAlias);
    values.insert(QStringLiteral("SEQINNODE"), QString::number(seq + 1));
    const QString sectType = m_store->cell(kBoardModels, model, QStringLiteral("SECTTYPE"));
    values.insert(QStringLiteral("SECTTYPE"), sectType.isEmpty() ? QStringLiteral("0") : sectType);
    values.insert(QStringLiteral("SECTPARA"), m_store->cell(kBoardModels, model, QStringLiteral("SECTPARA")));
    // 板卡和按型号补的缺省端口是一步，撤销时一起撤。
    m_undo->beginMacro(trEditor("增加板卡"));
    std::shared_ptr<QString> pushError(new QString);
    QUndoCommand *command = new QUndoCommand(trEditor("增加板卡"));
    new RowCommand(m_store, RowCommand::Insert, kBoards, sectId, values, pushError, command);
    const bool ok = push(command, &pushError, error) && addDefaultPorts(sectId, error) >= 0;
    m_undo->endMacro();
    return ok ? sectId : QString();
}

void CommTreeEditor::addPortDefaults(const QString &sectId, PortKind kind, const QString &portId,
                                     const QString &logicId, const QString &inSect,
                                     QHash<QString, QString> *values) const {
    values->insert(QStringLiteral("PORTID"), portId);
    values->insert(QStringLiteral("PORTLOGICID"), logicId);
    values->insert(QStringLiteral("SECTID"), sectId);
    values->insert(QStringLiteral("NODEALIAID"), cellOf(kBoards, sectId, QStringLiteral("NODEALIAID")));
    values->insert(QStringLiteral("SITEID"), cellOf(kBoards, sectId, QStringLiteral("SITEID")));
    values->insert(QStringLiteral("PORTINSECTID"), inSect);
    values->insert(QStringLiteral("IFOPENED"), QStringLiteral("1"));
    values->insert(QStringLiteral("PORTUSAGE"), QString::number(kPortUsageAcquisition));
    values->insert(QStringLiteral("PORTPROTOCOLID"), QStringLiteral("0"));
    if (kind == PortKind::Serial) {
        values->insert(QStringLiteral("PORTTYPE"), QString::number(kPortTypeSerial));
        values->insert(QStringLiteral("PORTNAME"), QStringLiteral("COM%1").arg(inSect));
        values->insert(QStringLiteral("PARAASYNBAUD"), QString::number(kDefaultBaud));
        values->insert(QStringLiteral("PARAASYNDATABIT"), QString::number(kDefaultDataBits));
        values->insert(QStringLiteral("PARAASYNSTOPBIT"), QString::number(kDefaultStopBits));
        values->insert(QStringLiteral("PARAASYNCHECKBIT"), QString::number(kParityNone));
    } else if (kind == PortKind::Network) {
        values->insert(QStringLiteral("PORTTYPE"), QString::number(kPortTypeNetwork));
        values->insert(QStringLiteral("PORTNAME"), QStringLiteral("ETH%1").arg(inSect));
        values->insert(QStringLiteral("PARANETPORT"), QString::number(kDefaultNetPort));
    } else {
        values->insert(QStringLiteral("PORTTYPE"), QString::number(kPortTypeCan));
        values->insert(QStringLiteral("PORTNAME"), QStringLiteral("CAN%1").arg(inSect));
        values->insert(QStringLiteral("PARACANMODE"), QStringLiteral("0"));
        values->insert(QStringLiteral("PARACANSPEED"), QString::number(kDefaultCanSpeed));
    }
}

int CommTreeEditor::addDefaultPorts(const QString &sectId, QString *error) {
    const QString sectType = cellOf(kBoards, sectId, QStringLiteral("SECTTYPE"));
    QStringList usedInSect;
    const QStringList existing = portsOfBoard(sectId);
    for (int i = 0; i < existing.size(); ++i) {
        usedInSect.append(QString::number(number(cellOf(kPorts, existing.at(i), QStringLiteral("PORTINSECTID")))));
    }
    static const char *const kCopied[] = {"PORTNAME", "PORTTYPE", "PORTPROTOCOLID", "PARAASYNBAUD",
        "PARAASYNDATABIT", "PARAASYNSTOPBIT", "PARAASYNCHECKBIT", "PARAASYNMODE", "PARANETADDR", "PARANETPORT",
        "PARANETMASK", "PARANETGATE", "PARANETSPEED", "PARANETRUNMODE", "PARACANMODE", "PARACANSPEED"};
    std::shared_ptr<QString> pushError(new QString);
    QUndoCommand *command = new QUndoCommand(trEditor("按型号补缺省端口"));
    QStringList ids;
    QStringList logicIds;
    for (int i = 0; i < m_store->rowCount(kPortModels); ++i) {
        const QString inSect = QString::number(number(m_store->cell(kPortModels, i, QStringLiteral("PORTINSECTID"))));
        const int type =
            static_cast<int>(number(m_store->cell(kPortModels, i, QStringLiteral("PORTTYPE"))));
        // PORTTYPE=0 是板卡物理网口模板，仅用于统计板卡网卡数量，不实例化为独立业务端口。
        if (!arp::studio::sameKey(m_store->cell(kPortModels, i, QStringLiteral("SECTTYPE")),
                                  sectType) ||
            type == kPortTypePhysicalNet || usedInSect.contains(inSect)) {
            continue;
        }
        usedInSect.append(inSect);
        const QString portId = m_store->suggestId(kPorts, ids);
        const QString logicId = nextValue(kPorts, QStringLiteral("PORTLOGICID"), logicIds);
        ids.append(portId);
        logicIds.append(logicId);
        const PortKind kind = type == kPortTypeNetwork
                                  ? PortKind::Network
                                  : (type == kPortTypeCan ? PortKind::Can : PortKind::Serial);
        QHash<QString, QString> values;
        addPortDefaults(sectId, kind, portId, logicId, inSect, &values);
        for (std::size_t c = 0; c < sizeof(kCopied) / sizeof(kCopied[0]); ++c) {
            const QString text = m_store->cell(kPortModels, i, QLatin1String(kCopied[c]));
            if (!text.trimmed().isEmpty()) {
                values.insert(QLatin1String(kCopied[c]), text);
            }
        }
        new RowCommand(m_store, RowCommand::Insert, kPorts, portId, values, pushError, command);
    }
    if (command->childCount() == 0) {
        delete command;
        return 0;
    }
    const int added = command->childCount();
    return push(command, &pushError, error) ? added : -1;
}

QString CommTreeEditor::addPort(const QString &sectId, PortKind kind, QString *error) {
    if (rowOf(kBoards, sectId) < 0) {
        setError(error, trEditor("板卡不存在"));
        return QString();
    }
    qlonglong inSect = 0;
    const QStringList ports = portsOfBoard(sectId);
    for (int i = 0; i < ports.size(); ++i) {
        inSect = qMax(inSect, number(cellOf(kPorts, ports.at(i), QStringLiteral("PORTINSECTID"))));
    }
    const QString portId = m_store->suggestId(kPorts);
    QHash<QString, QString> values;
    addPortDefaults(sectId, kind, portId, nextValue(kPorts, QStringLiteral("PORTLOGICID"), QStringList()),
                    QString::number(inSect + 1), &values);
    std::shared_ptr<QString> pushError(new QString);
    QUndoCommand *command = new QUndoCommand(trEditor("增加端口"));
    new RowCommand(m_store, RowCommand::Insert, kPorts, portId, values, pushError, command);
    return push(command, &pushError, error) ? portId : QString();
}

// 端口上挂的装置、调度通道、主机转发：清掉挂接列，东西本身留着。
void CommTreeEditor::unmountChildren(const QString &portId,
                                     const std::shared_ptr<QString> &pushError,
                                     QUndoCommand *parent) {
    QHash<QString, QString> unit;
    unit.insert(QStringLiteral("PORTLOGICID"), QString());
    unit.insert(QStringLiteral("SECTID"), QString());
    unit.insert(QStringLiteral("MAINPORTINSECTID"), QString());
    const QStringList units = unitsOfPort(portId);
    for (int i = 0; i < units.size(); ++i) {
        new RowCommand(m_store, RowCommand::Update, kUnits, units.at(i), unit, pushError, parent);
    }
    QHash<QString, QString> dispatch;
    dispatch.insert(QStringLiteral("SECTALIAID"), QString());
    dispatch.insert(QStringLiteral("SLAVEPORTINSECTID"), QString());
    const QStringList dispatches = dispatchesOfPort(portId);
    for (int i = 0; i < dispatches.size(); ++i) {
        new RowCommand(m_store, RowCommand::Update, kDispatches, dispatches.at(i), dispatch,
                       pushError, parent);
    }
    QHash<QString, QString> host;
    host.insert(QStringLiteral("SECTID"), QString());
    host.insert(QStringLiteral("MASTERPORTINSECTID"), QString());
    const QStringList hosts = hostsOfPort(portId);
    for (int i = 0; i < hosts.size(); ++i) {
        new RowCommand(m_store, RowCommand::Update, kHosts, hosts.at(i), host, pushError, parent);
    }
}

bool CommTreeEditor::removePort(const QString &portId, QString *error) {
    if (rowOf(kPorts, portId) < 0) {
        setError(error, trEditor("端口不存在"));
        return false;
    }
    std::shared_ptr<QString> pushError(new QString);
    QUndoCommand *command = new QUndoCommand(trEditor("删除端口"));
    unmountChildren(portId, pushError, command);
    new RowCommand(m_store, RowCommand::Remove, kPorts, portId, QHash<QString, QString>(),
                   pushError, command);
    return push(command, &pushError, error);
}

bool CommTreeEditor::removeBoard(const QString &sectId, QString *error) {
    if (rowOf(kBoards, sectId) < 0) {
        setError(error, trEditor("板卡不存在"));
        return false;
    }
    std::shared_ptr<QString> pushError(new QString);
    QUndoCommand *command = new QUndoCommand(trEditor("删除板卡"));
    const QStringList ports = portsOfBoard(sectId);
    for (int i = 0; i < ports.size(); ++i) {
        unmountChildren(ports.at(i), pushError, command);
        new RowCommand(m_store, RowCommand::Remove, kPorts, ports.at(i), QHash<QString, QString>(),
                       pushError, command);
    }
    new RowCommand(m_store, RowCommand::Remove, kBoards, sectId, QHash<QString, QString>(),
                   pushError, command);
    return push(command, &pushError, error);
}

void CommTreeEditor::appendMountUnitCommands(const QString &unitId, const QString &portId,
                                             QSet<qlonglong> *usedAddrs,
                                             const std::shared_ptr<QString> &pushError,
                                             QUndoCommand *parent) {
    const QString portLogic = cellOf(kPorts, portId, QStringLiteral("PORTLOGICID"));
    const QString portNode = cellOf(kPorts, portId, QStringLiteral("NODEALIAID"));
    const QString portSect = cellOf(kPorts, portId, QStringLiteral("SECTID"));
    const QString portInSect = cellOf(kPorts, portId, QStringLiteral("PORTINSECTID"));
    const QString portProto = cellOf(kPorts, portId, QStringLiteral("PORTPROTOCOLID")).trimmed();

    const QString oldNode = cellOf(kUnits, unitId, QStringLiteral("NODEALIAID"));
    const QString oldSect = cellOf(kUnits, unitId, QStringLiteral("SECTID"));
    const QString oldProto = cellOf(kUnits, unitId, QStringLiteral("PROTOCOL")).trimmed();
    const QString oldAddrText = cellOf(kUnits, unitId, QStringLiteral("COMMADDR")).trimmed();
    const QString oldSlave = cellOf(kUnits, unitId, QStringLiteral("SLAVEPORTINSECTID")).trimmed();

    QHash<QString, QString> values;
    values.insert(QStringLiteral("PORTLOGICID"), portLogic);
    values.insert(QStringLiteral("NODEALIAID"), portNode);
    values.insert(QStringLiteral("SECTID"), portSect);
    values.insert(QStringLiteral("MAINPORTINSECTID"), portInSect);
    // 装置未配置规约时自动继承目标采集口的规约。
    if ((oldProto.isEmpty() || oldProto == QLatin1String("0")) &&
        !portProto.isEmpty() && portProto != QLatin1String("0")) {
        values.insert(QStringLiteral("PROTOCOL"), portProto);
    }
    // 装置未配通讯地址时，在目标采集口内按未占用地址自动分配，避免多台装置挂同一采集口撞地址。
    bool addrOk = false;
    const qlonglong oldAddr = number(oldAddrText, &addrOk);
    if (!addrOk || oldAddr <= 0) {
        qlonglong next = 1;
        while (usedAddrs->contains(next)) {
            ++next;
        }
        usedAddrs->insert(next);
        values.insert(QStringLiteral("COMMADDR"), QString::number(next));
    } else {
        usedAddrs->insert(oldAddr);
    }
    // 跨节点或跨板卡改挂时清理已失效的备用口板内序号。
    if (!oldSlave.isEmpty() &&
        (!arp::studio::sameKey(oldNode, portNode) || !arp::studio::sameKey(oldSect, portSect))) {
        values.insert(QStringLiteral("SLAVEPORTINSECTID"), QString());
    }
    new RowCommand(m_store, RowCommand::Update, kUnits, unitId, values, pushError, parent);

    // 同步装置名下全部四遥点（RTANALOG/RTDIGITAL/RTCONTROL/RTPOWER/ARPSET）的逻辑节点号，
    // 防止新挂或跨前置节点改挂后前置机按 NODEALIAID 读不到该装置的点表。
    static const char *const kPointTables[] = {"RTANALOG", "RTDIGITAL", "RTCONTROL", "RTPOWER",
                                               "ARPSET"};
    QHash<QString, QString> pointNode;
    pointNode.insert(QStringLiteral("NODEALIAID"), portNode);
    for (std::size_t t = 0; t < sizeof(kPointTables) / sizeof(kPointTables[0]); ++t) {
        const QString table = QLatin1String(kPointTables[t]);
        for (int r = 0; r < m_store->rowCount(table); ++r) {
            if (!arp::studio::sameKey(m_store->cell(table, r, QStringLiteral("UNITID")), unitId)) {
                continue;
            }
            if (!arp::studio::sameKey(m_store->cell(table, r, QStringLiteral("NODEALIAID")),
                                      portNode)) {
                new RowCommand(m_store, RowCommand::Update, table, m_store->primaryKeyOf(table, r),
                               pointNode, pushError, parent);
            }
        }
    }
}

bool CommTreeEditor::mountUnit(const QString &unitId, const QString &portId, QString *error) {
    if (rowOf(kUnits, unitId) < 0 || rowOf(kPorts, portId) < 0) {
        setError(error, trEditor("装置或端口不存在"));
        return false;
    }
    if (portUse(portId) != PortUse::Acquisition) {
        setError(error, trEditor("监控口只挂调度通道和主机转发，装置要挂在采集口上"));
        return false;
    }
    QSet<qlonglong> usedAddrs;
    const QStringList mounted = unitsOfPort(portId);
    for (int i = 0; i < mounted.size(); ++i) {
        if (arp::studio::sameKey(mounted.at(i), unitId)) {
            continue;
        }
        bool ok = false;
        const qlonglong addr = number(cellOf(kUnits, mounted.at(i), QStringLiteral("COMMADDR")), &ok);
        if (ok && addr > 0) {
            usedAddrs.insert(addr);
        }
    }
    std::shared_ptr<QString> pushError(new QString);
    QUndoCommand *command = new QUndoCommand(trEditor("挂装置"));
    appendMountUnitCommands(unitId, portId, &usedAddrs, pushError, command);
    return push(command, &pushError, error);
}

int CommTreeEditor::mountUnits(const QStringList &unitIds, const QString &portId, QString *error) {
    if (rowOf(kPorts, portId) < 0) {
        setError(error, trEditor("端口不存在"));
        return -1;
    }
    if (portUse(portId) != PortUse::Acquisition) {
        setError(error, trEditor("监控口只挂调度通道和主机转发，装置要挂在采集口上"));
        return -1;
    }
    QSet<qlonglong> usedAddrs;
    const QStringList mounted = unitsOfPort(portId);
    for (int i = 0; i < mounted.size(); ++i) {
        if (unitIds.contains(mounted.at(i))) {
            continue;
        }
        bool ok = false;
        const qlonglong addr = number(cellOf(kUnits, mounted.at(i), QStringLiteral("COMMADDR")), &ok);
        if (ok && addr > 0) {
            usedAddrs.insert(addr);
        }
    }
    std::shared_ptr<QString> pushError(new QString);
    QUndoCommand *command = new QUndoCommand(trEditor("挂 %1 台装置").arg(unitIds.size()));
    int mountedCount = 0;
    for (int i = 0; i < unitIds.size(); ++i) {
        if (rowOf(kUnits, unitIds.at(i)) >= 0) {
            appendMountUnitCommands(unitIds.at(i), portId, &usedAddrs, pushError, command);
            ++mountedCount;
        }
    }
    if (mountedCount == 0) {
        delete command;
        return 0;
    }
    return push(command, &pushError, error) ? mountedCount : -1;
}

bool CommTreeEditor::unmountUnit(const QString &unitId, QString *error) {
    if (rowOf(kUnits, unitId) < 0) {
        setError(error, trEditor("装置不存在"));
        return false;
    }
    QHash<QString, QString> values;
    values.insert(QStringLiteral("PORTLOGICID"), QString());
    values.insert(QStringLiteral("SECTID"), QString());
    values.insert(QStringLiteral("MAINPORTINSECTID"), QString());
    if (!cellOf(kUnits, unitId, QStringLiteral("SLAVEPORTINSECTID")).trimmed().isEmpty()) {
        values.insert(QStringLiteral("SLAVEPORTINSECTID"), QString());
    }
    std::shared_ptr<QString> pushError(new QString);
    QUndoCommand *command = new QUndoCommand(trEditor("卸下装置"));
    new RowCommand(m_store, RowCommand::Update, kUnits, unitId, values, pushError, command);
    return push(command, &pushError, error);
}

QString CommTreeEditor::addDispatch(const QString &portId, QString *error) {
    if (rowOf(kPorts, portId) < 0) {
        setError(error, trEditor("端口不存在"));
        return QString();
    }
    if (m_undo == nullptr) {
        setError(error, trEditor("撤销栈未初始化"));
        return QString();
    }
    const QString id = m_store->suggestId(kDispatches);
    QHash<QString, QString> values;
    values.insert(QStringLiteral("DIAODUID"), id);
    values.insert(QStringLiteral("DDNO"), nextValue(kDispatches, QStringLiteral("DDNO"), QStringList()));
    values.insert(QStringLiteral("SITEID"), cellOf(kPorts, portId, QStringLiteral("SITEID")));
    values.insert(QStringLiteral("ISUSED"), QStringLiteral("1"));
    values.insert(QStringLiteral("PROTOCOLID"), cellOf(kPorts, portId, QStringLiteral("PORTPROTOCOLID")));
    values.insert(QStringLiteral("RES"), trEditor("调度 %1").arg(id));
    m_undo->beginMacro(trEditor("新建调度通道"));
    std::shared_ptr<QString> pushError(new QString);
    QUndoCommand *command = new QUndoCommand(trEditor("新建调度通道"));
    new RowCommand(m_store, RowCommand::Insert, kDispatches, id, values, pushError, command);
    const bool ok = push(command, &pushError, error) && mountDispatch(id, portId, error);
    m_undo->endMacro();
    return ok ? id : QString();
}

bool CommTreeEditor::mountDispatch(const QString &diaoduId, const QString &portId, QString *error) {
    if (rowOf(kDispatches, diaoduId) < 0 || rowOf(kPorts, portId) < 0) {
        setError(error, trEditor("调度通道或端口不存在"));
        return false;
    }
    const QString board = cellOf(kPorts, portId, QStringLiteral("SECTID"));
    if (rowOf(kBoards, board) < 0) {
        setError(error, trEditor("端口不在板卡上，调度通道挂不上去"));
        return false;
    }
    QHash<QString, QString> values;
    values.insert(QStringLiteral("NODEALIAID"), cellOf(kPorts, portId, QStringLiteral("NODEALIAID")));
    values.insert(QStringLiteral("SECTALIAID"), cellOf(kBoards, board, QStringLiteral("SECTALIAID")));
    values.insert(QStringLiteral("SLAVEPORTINSECTID"), cellOf(kPorts, portId, QStringLiteral("PORTINSECTID")));
    std::shared_ptr<QString> pushError(new QString);
    QUndoCommand *command = new QUndoCommand(trEditor("挂调度通道"));
    new RowCommand(m_store, RowCommand::Update, kDispatches, diaoduId, values, pushError, command);
    if (portUse(portId) != PortUse::Monitoring) {
        QHash<QString, QString> use;
        use.insert(QStringLiteral("PORTUSAGE"), QString::number(kPortUsageMonitoring));
        new RowCommand(m_store, RowCommand::Update, kPorts, portId, use, pushError, command);
    }
    return push(command, &pushError, error);
}

QString CommTreeEditor::addHost(const QString &portId, QString *error) {
    if (rowOf(kPorts, portId) < 0) {
        setError(error, trEditor("端口不存在"));
        return QString();
    }
    if (m_undo == nullptr) {
        setError(error, trEditor("撤销栈未初始化"));
        return QString();
    }
    const QString id = m_store->suggestId(kHosts);
    QHash<QString, QString> values;
    values.insert(QStringLiteral("ID"), id);
    values.insert(QStringLiteral("HOSTNO"), nextValue(kHosts, QStringLiteral("HOSTNO"), QStringList()));
    values.insert(QStringLiteral("SITEID"), cellOf(kPorts, portId, QStringLiteral("SITEID")));
    values.insert(QStringLiteral("ISUSED"), QStringLiteral("1"));
    values.insert(QStringLiteral("FULLSCALE"), QStringLiteral("32767"));
    values.insert(QStringLiteral("PROTOCOLID"), cellOf(kPorts, portId, QStringLiteral("PORTPROTOCOLID")));
    values.insert(QStringLiteral("HOSTPORTDESCRIPTION"), trEditor("主机转发 %1").arg(id));
    m_undo->beginMacro(trEditor("新建主机转发"));
    std::shared_ptr<QString> pushError(new QString);
    QUndoCommand *command = new QUndoCommand(trEditor("新建主机转发"));
    new RowCommand(m_store, RowCommand::Insert, kHosts, id, values, pushError, command);
    const bool ok = push(command, &pushError, error) && mountHost(id, portId, error);
    m_undo->endMacro();
    return ok ? id : QString();
}

bool CommTreeEditor::mountHost(const QString &hostId, const QString &portId, QString *error) {
    if (rowOf(kHosts, hostId) < 0 || rowOf(kPorts, portId) < 0) {
        setError(error, trEditor("主机转发或端口不存在"));
        return false;
    }
    QHash<QString, QString> values;
    values.insert(QStringLiteral("NODEALIAID"), cellOf(kPorts, portId, QStringLiteral("NODEALIAID")));
    values.insert(QStringLiteral("SECTID"), cellOf(kPorts, portId, QStringLiteral("SECTID")));
    values.insert(QStringLiteral("MASTERPORTINSECTID"), cellOf(kPorts, portId, QStringLiteral("PORTINSECTID")));
    std::shared_ptr<QString> pushError(new QString);
    QUndoCommand *command = new QUndoCommand(trEditor("挂主机转发"));
    new RowCommand(m_store, RowCommand::Update, kHosts, hostId, values, pushError, command);
    if (portUse(portId) != PortUse::Monitoring) {
        QHash<QString, QString> use;
        use.insert(QStringLiteral("PORTUSAGE"), QString::number(kPortUsageMonitoring));
        new RowCommand(m_store, RowCommand::Update, kPorts, portId, use, pushError, command);
    }
    return push(command, &pushError, error);
}

bool CommTreeEditor::setPortUse(const QString &portId, PortUse use, QString *error) {
    if (rowOf(kPorts, portId) < 0) {
        setError(error, trEditor("端口不存在"));
        return false;
    }
    const bool busy = use == PortUse::Monitoring
                          ? !unitsOfPort(portId).isEmpty()
                          : !(dispatchesOfPort(portId).isEmpty() && hostsOfPort(portId).isEmpty());
    if (busy) {
        setError(error, trEditor("端口上还挂着东西，先卸下再改用途"));
        return false;
    }
    QHash<QString, QString> values;
    values.insert(QStringLiteral("PORTUSAGE"),
                  QString::number(use == PortUse::Monitoring ? kPortUsageMonitoring : kPortUsageAcquisition));
    std::shared_ptr<QString> pushError(new QString);
    QUndoCommand *command = new QUndoCommand(trEditor("改端口用途"));
    new RowCommand(m_store, RowCommand::Update, kPorts, portId, values, pushError, command);
    return push(command, &pushError, error);
}

bool CommTreeEditor::setProtocolParam(const QString &portId, const QString &key, const QString &value,
                                      QString *error) {
    if (rowOf(kPorts, portId) < 0) {
        setError(error, trEditor("端口不存在"));
        return false;
    }
    const QString text = arp::config::setResInfoValue(cellOf(kPorts, portId, QStringLiteral("RESINFO")), key, value);
    if (!arp::config::resInfoFits(text)) {
        setError(error, trEditor("规约参数加上端口已有的附加信息超过 %1 字节，没有保存").arg(arp::config::kResInfoMaxBytes));
        return false;
    }
    QHash<QString, QString> values;
    values.insert(QStringLiteral("RESINFO"), text);
    std::shared_ptr<QString> pushError(new QString);
    QUndoCommand *command = new QUndoCommand(trEditor("改规约参数"));
    new RowCommand(m_store, RowCommand::Update, kPorts, portId, values, pushError, command);
    return push(command, &pushError, error);
}

}  // namespace commcfg
}  // namespace arp
