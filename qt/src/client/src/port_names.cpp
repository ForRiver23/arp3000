#include "port_names.h"

#include "arp/config/comm_mount.h"
#include "arp/db/database.h"
#include "arp/proto_debug/frame_fields.h"
#include "arp/proto_page/port_directory.h"

#include <QCoreApplication>
#include <QHash>
#include <QList>
#include <QSet>
#include <QStringList>
#include <QVector>

namespace arp {
namespace {

// CFGUNITMODEL.UNITTYPE 为 6 的是 61850 装置（同前置的 config_port_source.cpp）。
const qint64 kUnitType61850 = 6;

struct Board {
    QString name;  // CFGSECTION.SECTNAME
    qint64 node;   // CFGSECTION.NODEALIAID
    qint64 order;  // CFGSECTION.SEQINNODE
};

QString trPorts(const char *text) { return QCoreApplication::translate("arp::PortNames", text); }

bool queryAll(db::Database *db, const char *sql, QList<DbRow> *rows, QString *error) {
    return db->queryRows(QString::fromLatin1(sql), QList<DbParam>(), rows, error);
}

/* 头两列是编号、文字的结果按编号放好（规约名）。 */
QHash<qint64, QString> textById(const QList<DbRow> &rows) {
    QHash<qint64, QString> texts;
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() >= 2 && !rows.at(i).at(0).isNull()) {
            texts.insert(rows.at(i).at(0).toInteger(0), rows.at(i).at(1).text().trimmed());
        }
    }
    return texts;
}

/* 头两列是编号、整数的结果按编号放好（装置型号的 UNITTYPE）。 */
QHash<qint64, qint64> integerById(const QList<DbRow> &rows) {
    QHash<qint64, qint64> values;
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() >= 2 && !rows.at(i).at(0).isNull()) {
            values.insert(rows.at(i).at(0).toInteger(0), rows.at(i).at(1).toInteger(-1));
        }
    }
    return values;
}

QHash<qint64, Board> boardsOf(const QList<DbRow> &sections) {
    QHash<qint64, Board> boards;
    for (int i = 0; i < sections.size(); ++i) {
        const DbRow &row = sections.at(i);
        if (row.size() >= 4 && !row.at(0).isNull()) {
            const Board board = {row.at(1).text().trimmed(), row.at(2).toInteger(0),
                                 row.at(3).toInteger(0)};
            boards.insert(row.at(0).toInteger(0), board);
        }
    }
    return boards;
}

/* 端口的种类，同组态树（用户 2026-11-25「统一使用 CAN COM ETH」）。 */
QString portKindName(int portType) {
    if (config::isSerialPortType(portType)) {
        return QStringLiteral("COM");
    }
    if (config::isNetworkPortType(portType)) {
        return QStringLiteral("ETH");
    }
    return config::isCanPortType(portType) ? QStringLiteral("CAN") : trPorts("端口");
}

/*
 * 通讯节点的名字，同组态树：一个逻辑号（NODEALIAID）下各台物理机写的别名都一样时用别名，否则把
 * 各台的名称用「/」连起来。不按节点类型筛：端口只挂在通讯节点上，它的逻辑号下没有服务器、客户端。
 */
QHash<qint64, QString> nodeCaptions(const QList<DbRow> &nodes) {
    QHash<qint64, QStringList> names;
    QHash<qint64, QStringList> aliasNames;
    for (int i = 0; i < nodes.size(); ++i) {
        const DbRow &row = nodes.at(i);
        if (row.size() < 3 || row.at(0).isNull()) {
            continue;
        }
        const qint64 alias = row.at(0).toInteger(0);
        const QString name = row.at(1).text().trimmed();
        const QString aliasName = row.at(2).text().trimmed();
        if (!name.isEmpty()) {
            names[alias].append(name);
        }
        if (!aliasName.isEmpty() && !aliasNames.value(alias).contains(aliasName)) {
            aliasNames[alias].append(aliasName);
        }
    }
    QHash<qint64, QString> captions;
    for (QHash<qint64, QStringList>::const_iterator it = names.constBegin(); it != names.constEnd();
         ++it) {
        captions.insert(it.key(), it.value().join(QStringLiteral(" / ")));
    }
    for (QHash<qint64, QStringList>::const_iterator it = aliasNames.constBegin();
         it != aliasNames.constEnd(); ++it) {
        if (it.value().size() == 1) {
            captions.insert(it.key(), it.value().first());
        }
    }
    return captions;
}

QString nodeCaption(const QHash<qint64, QString> &captions, qint64 node) {
    return captions.value(node, trPorts("逻辑节点 %1").arg(node));
}

/*
 * 通讯口，写法同组态树：COM1；起了别的名字时 ETH2 110kV保护（名字去掉空白后就是 COM1 这样的短名时
 * 不重复写）。归板卡的挂在板卡所在的节点下。物理网口模板（PORTTYPE 为 0）不是业务端口，前置不起，
 * 不列。全部端口的挂接位置记进 mounts，给 61850 装置判断挂没挂端口。
 */
void addCommPorts(const QList<DbRow> &ports, const QHash<qint64, QString> &protocolNames,
                  const QHash<qint64, QString> &captions, const QHash<qint64, Board> &boards,
                  QVector<config::PortMount> *mounts, QVector<qint64> *portProtos,
                  proto_page::PortTable *table) {
    for (int i = 0; i < ports.size(); ++i) {
        const DbRow &row = ports.at(i);
        if (row.size() < 10 || row.at(0).isNull()) {
            continue;
        }
        config::PortMount mount;
        mount.NODEALIAID = row.at(3).toInteger(0);
        mount.SECTID = row.at(4).toInteger(0);
        mount.PORTINSECTID = row.at(5).toInteger(0);
        mount.PORTLOGICID = row.at(9).toInteger(0);
        mounts->append(mount);
        portProtos->append(row.at(2).toInteger(0));
        const int portType = static_cast<int>(row.at(6).toInteger(-1));
        if (portType == config::kCommPortTypePhysicalNet) {
            continue;
        }
        proto_page::PortInfo info;
        const QString shortName = portKindName(portType) + QString::number(mount.PORTINSECTID);
        const QString custom = row.at(1).text().trimmed();
        QString compact = custom;
        compact.remove(QLatin1Char(' '));
        const bool plain = compact.compare(shortName, Qt::CaseInsensitive) == 0;
        info.name = custom.isEmpty() || plain ? shortName : shortName + QLatin1Char(' ') + custom;
        info.protocolName = protocolNames.value(row.at(2).toInteger(0), trPorts("未选规约"));
        // PORTUSAGE 空时同组态树按采集。
        const bool monitoring =
            !row.at(7).isNull() && row.at(7).toInteger(0) == config::kCommPortUsageMonitoring;
        info.usage = monitoring ? trPorts("监控") : trPorts("采集");
        info.order = mount.PORTINSECTID;
        info.node = mount.NODEALIAID;
        QHash<qint64, Board>::const_iterator board =
            row.at(4).isNull() ? boards.constEnd() : boards.constFind(mount.SECTID);
        if (board != boards.constEnd()) {
            info.board = mount.SECTID;
            info.boardName = board.value().name;
            info.boardOrder = board.value().order;
            info.node = board.value().node;
        }
        info.nodeName = nodeCaption(captions, info.node);
        // IFOPENED 为空和 0 前置都不起（读成 0）。
        info.opened = row.at(8).toInteger(0) != 0;
        table->setPort(row.at(0).toInteger(0), info);
    }
}

/*
 * 没挂通讯口的 61850 装置：前置给它单独起通道，端口号编成 -(UNITID + 1)（前置的
 * config_port_source.cpp，型号 UNITTYPE 为 6 或规约 PROTOCOL 为 61850），从 -2 起，不和报文记录的
 * 「没有端口」-1 撞，装置 1 也列（2026-12-01 与前置一起改的约定，原来编 -UNITID、装置 1 不列）。
 * 挂没挂口用前置和组态工具共用的规则（portIndexOfUnit）。
 */
void addIec61850Units(const QList<DbRow> &units, const QHash<qint64, qint64> &unitTypes,
                      const QVector<config::PortMount> &mounts,
                      const QVector<qint64> &portProtos,
                      const QHash<qint64, QString> &protocolNames,
                      const QHash<qint64, QString> &captions, proto_page::PortTable *table) {
    QSet<int> primaryUnitPortIndices;
    for (int i = 0; i < units.size(); ++i) {
        const DbRow &row = units.at(i);
        if (row.size() < 9 || row.at(0).isNull()) {
            continue;
        }
        const qint64 unitId = row.at(0).toInteger(0);
        config::UnitMount mount;
        mount.hasPortLogicId = !row.at(3).isNull();
        mount.PORTLOGICID = row.at(3).toInteger(0);
        mount.hasSectId = !row.at(4).isNull();
        mount.NODEALIAID = row.at(2).toInteger(0);
        mount.SECTID = row.at(4).toInteger(0);
        mount.hasMainPortInSectId = !row.at(5).isNull();
        mount.MAINPORTINSECTID = row.at(5).toInteger(0);
        const bool is61850 = unitTypes.value(row.at(6).toInteger(0), -1) == kUnitType61850 ||
                             row.at(7).toInteger(0) == proto_debug::kProtocolIdIec61850;
        if (unitId <= 0 || !is61850) {
            continue;
        }
        const int portIdx = config::portIndexOfUnit(mount, mounts);
        if (portIdx >= 0) {
            // 同一 61850 端口挂多台装置时：第 1 台沿用原端口号，第 2 台起前置拆为 -(UNITID + 1)。
            if (portIdx >= portProtos.size() ||
                portProtos.at(portIdx) != proto_debug::kProtocolIdIec61850 ||
                !primaryUnitPortIndices.contains(portIdx)) {
                primaryUnitPortIndices.insert(portIdx);
                continue;
            }
        }
        proto_page::PortInfo info;
        const QString name = row.at(1).text().trimmed();
        info.name = name.isEmpty() ? trPorts("装置 %1").arg(unitId) : name;
        info.protocolName = protocolNames.value(proto_debug::kProtocolIdIec61850);
        info.order = unitId;
        if (!row.at(2).isNull()) {
            info.node = mount.NODEALIAID;
            info.nodeName = nodeCaption(captions, info.node);
        }
        // 同前置：POWERON 为 0 的不起，空的照起。
        info.opened = row.at(8).isNull() || row.at(8).toInteger(0) != 0;
        table->setPort(-(unitId + 1), info);
    }
}

}  // namespace

bool loadPortNames(db::Database *db, proto_page::PortTable *table, QString *error) {
    if (table == nullptr) {
        if (error != nullptr) {
            *error = trPorts("端口表指针为空");
        }
        return false;
    }
    if (db == nullptr || !db->isOpen()) {
        if (error != nullptr) {
            *error = trPorts("配置库没有打开");
        }
        return false;
    }
    QList<DbRow> protocols;
    QList<DbRow> nodes;
    QList<DbRow> sections;
    QList<DbRow> ports;
    QList<DbRow> models;
    QList<DbRow> units;
    if (!queryAll(db, "SELECT \"PROTOCOLID\", \"PROTOCOLNAME\" FROM \"PROTOCOLS\"", &protocols,
                  error) ||
        !queryAll(db,
                  "SELECT \"NODEALIAID\", \"NODENAME\", \"NODEALIANAME\" FROM \"RTNODEINFO\" "
                  "ORDER BY \"NODEID\"",
                  &nodes, error) ||
        !queryAll(db,
                  "SELECT \"SECTID\", \"SECTNAME\", \"NODEALIAID\", \"SEQINNODE\" "
                  "FROM \"CFGSECTION\"",
                  &sections, error) ||
        !queryAll(db,
                  "SELECT \"PORTID\", \"PORTNAME\", \"PORTPROTOCOLID\", \"NODEALIAID\", "
                  "\"SECTID\", \"PORTINSECTID\", \"PORTTYPE\", \"PORTUSAGE\", \"IFOPENED\", "
                  "\"PORTLOGICID\" FROM \"CFGCOMMPORT\" ORDER BY \"PORTID\"",
                  &ports, error) ||
        !queryAll(db, "SELECT \"UNITMODELID\", \"UNITTYPE\" FROM \"CFGUNITMODEL\"", &models,
                  error) ||
        !queryAll(db,
                  "SELECT \"UNITID\", \"UNITNAME\", \"NODEALIAID\", \"PORTLOGICID\", "
                  "\"SECTID\", \"MAINPORTINSECTID\", \"UNITMODELID\", \"PROTOCOL\", "
                  "\"POWERON\" FROM \"RTUNITINFO\" ORDER BY \"UNITID\"",
                  &units, error)) {
        return false;
    }
    const QHash<qint64, QString> protocolNames = textById(protocols);
    const QHash<qint64, QString> captions = nodeCaptions(nodes);
    QVector<config::PortMount> mounts;
    QVector<qint64> portProtos;
    table->clear();
    addCommPorts(ports, protocolNames, captions, boardsOf(sections), &mounts, &portProtos, table);
    addIec61850Units(units, integerById(models), mounts, portProtos, protocolNames, captions, table);
    return true;
}

}  // namespace arp
