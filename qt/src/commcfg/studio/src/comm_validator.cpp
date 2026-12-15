#include "arp/commcfg/comm_validator.h"

#include "arp/commcfg/comm_tree_editor.h"
#include "arp/protocol/modbus_model.h"
#include "arp/studio/param_spec.h"
#include "arp/studio/schema.h"
#include "arp/studio/studio_store.h"
#include "comm_conventions.h"

#include <QCoreApplication>
#include <QHash>
#include <QSet>

namespace arp {
namespace commcfg {

namespace {

QString trCommVal(const char *text) {
    return QCoreApplication::translate("arp::commcfg::CommValidator", text);
}

QString commModule() { return trCommVal("通讯组态"); }

bool parseInt(const QString &text, qint64 *out) {
    bool ok = false;
    const QString canon = arp::studio::canonicalInteger(text, &ok);
    if (!ok || canon.isEmpty()) {
        return false;
    }
    const qint64 val = canon.toLongLong(&ok);
    if (ok && out != nullptr) {
        *out = val;
    }
    return ok;
}

bool parseDouble(const QString &text, double *out) {
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) {
        return false;
    }
    bool ok = false;
    const double val = trimmed.toDouble(&ok);
    if (ok && out != nullptr) {
        *out = val;
    }
    return ok;
}

qint64 intCell(const arp::studio::StudioStore *store, const QString &table, int row,
               const QString &col, qint64 fallback = 0) {
    qint64 val = fallback;
    if (parseInt(store->cell(table, row, col), &val)) {
        return val;
    }
    return fallback;
}

QString normKey(const QString &raw) {
    const QString trimmed = raw.trimmed();
    bool ok = false;
    const QString canon = arp::studio::canonicalInteger(trimmed, &ok);
    return ok ? canon : trimmed;
}

bool isValidIpv4(const QString &text) {
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) {
        return true;
    }
    const QStringList parts = trimmed.split(QLatin1Char('.'));
    if (parts.size() != 4) {
        return false;
    }
    for (int i = 0; i < parts.size(); ++i) {
        bool ok = false;
        const int v = parts.at(i).toInt(&ok);
        if (!ok || parts.at(i).isEmpty() || parts.at(i).size() > 3 || v < 0 || v > 255) {
            return false;
        }
    }
    return true;
}

QString clipUtf8(const QString &text, int maxBytes) {
    if (maxBytes <= 0 || text.isEmpty()) {
        return QString();
    }
    const QByteArray utf8 = text.toUtf8();
    if (utf8.size() <= maxBytes) {
        return text;
    }
    int len = maxBytes;
    while (len > 0 && (static_cast<unsigned char>(utf8.at(len)) & 0xC0u) == 0x80u) {
        --len;
    }
    return QString::fromUtf8(utf8.constData(), len);
}

void pushIssue(QVector<arp::studio::ValidationIssue> *out, arp::studio::MessageLevel level,
               const char *ruleId, const QString &text, const QString &pageKey,
               const QString &objectKey) {
    arp::studio::ValidationIssue issue;
    issue.level = level;
    issue.ruleId = QLatin1String(ruleId);
    issue.module = commModule();
    issue.text = text;
    issue.pageKey = pageKey;
    issue.objectKey = objectKey;
    out->append(issue);
}

struct PointTarget {
    QString table;
    QString primaryKey;
    QString unitId;
    QString unitLogicId;
    QString seqInNode;
    QString name;
    QString mmsVar;
};

struct PointLookupIndex {
    // key: sigType + ":" + normUnitId + ":" + normSeq -> PointTarget
    QHash<QString, PointTarget> byUnitSeq;
    // key: sigType + ":" + normUnitId + ":" + mmsVar -> PointTarget
    QHash<QString, PointTarget> byUnitMms;
    // key: sigType + ":" + normUnitId + ":" + name -> PointTarget
    QHash<QString, PointTarget> byUnitName;
    // unitId -> UNITNAME
    QHash<QString, QString> unitNames;

    static QString seqKey(int sigType, const QString &unitId, const QString &seq) {
        return QString::number(sigType) + QLatin1Char(':') + normKey(unitId) + QLatin1Char(':') +
               normKey(seq);
    }

    static QString textKey(int sigType, const QString &unitId, const QString &text) {
        return QString::number(sigType) + QLatin1Char(':') + normKey(unitId) + QLatin1Char(':') +
               text.trimmed();
    }
};

PointLookupIndex buildPointLookup(const arp::studio::StudioStore *store) {
    PointLookupIndex idx;
    const QString uTable = QStringLiteral("RTUNITINFO");
    for (int r = 0; r < store->rowCount(uTable); ++r) {
        idx.unitNames.insert(normKey(store->primaryKeyOf(uTable, r)),
                             store->cell(uTable, r, QStringLiteral("UNITNAME")).trimmed());
    }

    struct SourceSpec {
        int sigType;
        const char *table;
        const char *seqCol;
        const char *nameCol;
    };
    static const SourceSpec kSources[] = {
        {1, "RTANALOG", "SEQINNODE", "YCSIGNALNAME"},
        {2, "RTDIGITAL", "SEQINNODE", "YXSIGNALNAME"},
        {3, "RTPOWER", "SEQINNODE", "YMSIGNALNAME"},
        {4, "RTCONTROL", "CLOSESEQINNODE", "CTRLSIGNALNAME"},
        {5, "ARPSET", "SEQINNODE", "YSSIGNALNAME"},
    };
    for (size_t k = 0; k < sizeof(kSources) / sizeof(kSources[0]); ++k) {
        const QString t = QLatin1String(kSources[k].table);
        const QString seqCol = QLatin1String(kSources[k].seqCol);
        const QString nameCol = QLatin1String(kSources[k].nameCol);
        for (int r = 0; r < store->rowCount(t); ++r) {
            PointTarget pt;
            pt.table = t;
            pt.primaryKey = store->primaryKeyOf(t, r);
            pt.unitId = store->cell(t, r, QStringLiteral("UNITID")).trimmed();
            pt.unitLogicId = store->cell(t, r, QStringLiteral("UNITLOGICID")).trimmed();
            pt.seqInNode = store->cell(t, r, seqCol).trimmed();
            pt.name = store->cell(t, r, nameCol).trimmed();
            pt.mmsVar = store->cell(t, r, QStringLiteral("MMSVARNAME")).trimmed();
            if (pt.unitId.isEmpty()) {
                continue;
            }
            if (!pt.seqInNode.isEmpty()) {
                const QString sk = PointLookupIndex::seqKey(kSources[k].sigType, pt.unitId, pt.seqInNode);
                if (!idx.byUnitSeq.contains(sk)) {
                    idx.byUnitSeq.insert(sk, pt);
                }
            }
            if (!pt.mmsVar.isEmpty()) {
                const QString mk = PointLookupIndex::textKey(kSources[k].sigType, pt.unitId, pt.mmsVar);
                if (!idx.byUnitMms.contains(mk)) {
                    idx.byUnitMms.insert(mk, pt);
                }
            }
            if (!pt.name.isEmpty()) {
                const QString nk = PointLookupIndex::textKey(kSources[k].sigType, pt.unitId, pt.name);
                if (!idx.byUnitName.contains(nk)) {
                    idx.byUnitName.insert(nk, pt);
                }
            }
        }
    }
    return idx;
}

}  // namespace

QVector<arp::studio::ValidationIssue> validateCommConfig(const arp::studio::StudioStore *store) {
    QVector<arp::studio::ValidationIssue> issues;
    if (store == nullptr) {
        return issues;
    }

    using arp::studio::MessageLevel;

    // 收集通讯类逻辑节点集合。
    QSet<QString> commNodeAliases;
    const QString nodeTable = QStringLiteral("RTNODEINFO");
    for (int r = 0; r < store->rowCount(nodeTable); ++r) {
        if (arp::studio::isCommNodeType(store->cell(nodeTable, r, QStringLiteral("NODETYPE")))) {
            commNodeAliases.insert(normKey(store->cell(nodeTable, r, QStringLiteral("NODEALIAID"))));
        }
    }

    // 收集规约目录（检测是否采用 NS3000-S 分段 ID）。
    QHash<qint64, qint64> protocolIdToRowId;
    bool hasMonProtoRange = false;
    bool hasAcqProtoRange = false;
    const QString protoTable = QStringLiteral("PROTOCOLS");
    for (int r = 0; r < store->rowCount(protoTable); ++r) {
        const qint64 pid = intCell(store, protoTable, r, QStringLiteral("PROTOCOLID"), -1);
        const qint64 rid = intCell(store, protoTable, r, QStringLiteral("ID"), -1);
        if (pid >= 0) {
            protocolIdToRowId.insert(pid, rid);
        }
        if ((rid >= 1 && rid <= 31) || (rid >= 224 && rid <= 255)) {
            hasMonProtoRange = true;
        } else if (rid >= 32 && rid <= 223) {
            hasAcqProtoRange = true;
        }
    }
    const bool segmentedProtocols = hasMonProtoRange && hasAcqProtoRange;

    // ---------------- 1. 通讯拓扑：板卡与逻辑节点（COMM.TOPO） ----------------
    QHash<QString, QString> boardNodeAlias;  // norm SECTID -> norm NODEALIAID
    QHash<QString, int> boardCountPerNode;
    QSet<QString> boardSeqSeen;
    const QString sectTable = QStringLiteral("CFGSECTION");
    for (int r = 0; r < store->rowCount(sectTable); ++r) {
        const QString sectId = store->primaryKeyOf(sectTable, r);
        const QString alias = normKey(store->cell(sectTable, r, QStringLiteral("NODEALIAID")));
        const qint64 seq = intCell(store, sectTable, r, QStringLiteral("SEQINNODE"), 0);
        const QString pageKey = QStringLiteral("comm.board:") + sectId;
        boardNodeAlias.insert(normKey(sectId), alias);

        if (!commNodeAliases.contains(alias)) {
            pushIssue(&issues, MessageLevel::Error, "COMM.TOPO",
                      trCommVal("通讯板卡 %1 所属逻辑节点 %2 不是已配置的通讯类节点")
                          .arg(sectId, alias),
                      pageKey, QStringLiteral("CFGSECTION#NODEALIAID"));
        }
        boardCountPerNode[alias] = boardCountPerNode.value(alias, 0) + 1;
        if (boardCountPerNode.value(alias) > 2) {
            pushIssue(&issues, MessageLevel::Error, "COMM.TOPO",
                      trCommVal("逻辑通讯节点 %1 挂接的通讯板卡超过 2 块上限（板卡 %2）")
                          .arg(alias, sectId),
                      pageKey, QStringLiteral("CFGSECTION#SEQINNODE"));
        }
        if (seq < 1 || seq > 2) {
            pushIssue(&issues, MessageLevel::Warning, "COMM.TOPO",
                      trCommVal("通讯板卡 %1 的节点内序号 SEQINNODE=%2 超出常规范围 1..2")
                          .arg(sectId)
                          .arg(seq),
                      pageKey, QStringLiteral("CFGSECTION#SEQINNODE"));
        }
        const QString seqKey = alias + QLatin1Char(':') + QString::number(seq);
        if (boardSeqSeen.contains(seqKey)) {
            pushIssue(&issues, MessageLevel::Error, "COMM.TOPO",
                      trCommVal("逻辑通讯节点 %1 上存在重复的板卡序号 SEQINNODE=%2（板卡 %3）")
                          .arg(alias)
                          .arg(seq)
                          .arg(sectId),
                      pageKey, QStringLiteral("CFGSECTION#SEQINNODE"));
        } else {
            boardSeqSeen.insert(seqKey);
        }
    }

    // ---------------- 2, 3, 5. 端口参数、主从备用口、漂移 IP（COMM.PORT / COMM.REDUNDANT / COMM.FLOAT_IP） ----------------
    struct PortInfo {
        QString portId;
        QString nodeAlias;
        QString sectId;
        qint64 portInSect = 0;
        qint64 slaveInSect = 0;
        qint64 usage = -1;
        qint64 type = -1;
        qint64 protocol = -1;
        bool opened = false;
    };
    QHash<QString, PortInfo> portBySectSlot;  // "normSectId:portInSect" -> PortInfo
    QHash<QString, PortInfo> portByNodeSectSlot;  // "normNode:normSectId:portInSect" -> PortInfo
    QHash<QString, PortInfo> portById;
    QVector<PortInfo> allPorts;

    const QString portTable = QStringLiteral("CFGCOMMPORT");
    for (int r = 0; r < store->rowCount(portTable); ++r) {
        PortInfo info;
        info.portId = store->primaryKeyOf(portTable, r);
        info.nodeAlias = normKey(store->cell(portTable, r, QStringLiteral("NODEALIAID")));
        info.sectId = normKey(store->cell(portTable, r, QStringLiteral("SECTID")));
        info.portInSect = intCell(store, portTable, r, QStringLiteral("PORTINSECTID"), 0);
        info.slaveInSect = intCell(store, portTable, r, QStringLiteral("SLAVEPORTINSECTID"), 0);
        info.usage = intCell(store, portTable, r, QStringLiteral("PORTUSAGE"), -1);
        info.type = intCell(store, portTable, r, QStringLiteral("PORTTYPE"), -1);
        info.protocol = intCell(store, portTable, r, QStringLiteral("PORTPROTOCOLID"), -1);
        info.opened = intCell(store, portTable, r, QStringLiteral("IFOPENED"), 0) != 0;

        const QString pageKey = QStringLiteral("comm.port:") + info.portId;
        allPorts.append(info);
        portById.insert(normKey(info.portId), info);

        if (info.sectId != QLatin1String("0") && !info.sectId.isEmpty()) {
            if (!boardNodeAlias.contains(info.sectId)) {
                pushIssue(&issues, MessageLevel::Error, "COMM.TOPO",
                          trCommVal("端口 %1 引用的通讯板卡 SECTID=%2 不存在")
                              .arg(info.portId, info.sectId),
                          pageKey, QStringLiteral("CFGCOMMPORT#SECTID"));
            } else if (boardNodeAlias.value(info.sectId) != info.nodeAlias) {
                pushIssue(&issues, MessageLevel::Error, "COMM.TOPO",
                          trCommVal("端口 %1 的逻辑节点 %2 与所属板卡 %3 的节点 %4 不一致")
                              .arg(info.portId, info.nodeAlias, info.sectId,
                                   boardNodeAlias.value(info.sectId)),
                          pageKey, QStringLiteral("CFGCOMMPORT#NODEALIAID"));
            }
            const QString slotKey = info.sectId + QLatin1Char(':') + QString::number(info.portInSect);
            if (portBySectSlot.contains(slotKey)) {
                pushIssue(&issues, MessageLevel::Error, "COMM.TOPO",
                          trCommVal("板卡 %1 上板内口号 PORTINSECTID=%2 重复（端口 %3 与 %4）")
                              .arg(info.sectId)
                              .arg(info.portInSect)
                              .arg(info.portId, portBySectSlot.value(slotKey).portId),
                          pageKey, QStringLiteral("CFGCOMMPORT#PORTINSECTID"));
            } else {
                portBySectSlot.insert(slotKey, info);
            }
        }
        const QString nSlotKey = info.nodeAlias + QLatin1Char(':') + info.sectId +
                                 QLatin1Char(':') + QString::number(info.portInSect);
        portByNodeSectSlot.insert(nSlotKey, info);

        // PORTUSAGE: 0=监控, 1=采集
        if (info.usage != kPortUsageMonitoring && info.usage != kPortUsageAcquisition) {
            pushIssue(&issues, MessageLevel::Error, "COMM.PORT",
                      trCommVal("端口 %1 的用途 PORTUSAGE=%2 无效（必须为 0=监控 或 1=采集）")
                          .arg(info.portId)
                          .arg(info.usage),
                      pageKey, QStringLiteral("CFGCOMMPORT#PORTUSAGE"));
        }

        // PORTTYPE: 1=CAN, 2..5=COM, 6=ETH（严禁 0 物理模板或未知值）
        const bool isCan = (info.type == kPortTypeCan);
        const bool isSerial = isSerialPortType(static_cast<int>(info.type));
        const bool isEth = (info.type == kPortTypeNetwork);
        if (!isCan && !isSerial && !isEth) {
            pushIssue(&issues, MessageLevel::Error, "COMM.PORT",
                      trCommVal("端口 %1 的类型 PORTTYPE=%2 无效（应为 1=CAN / 2..5=串口 / 6=网口）")
                          .arg(info.portId)
                          .arg(info.type),
                      pageKey, QStringLiteral("CFGCOMMPORT#PORTTYPE"));
        }

        // 规约目录与分段检查
        if (info.protocol > 0 && !protocolIdToRowId.isEmpty()) {
            if (!protocolIdToRowId.contains(info.protocol)) {
                pushIssue(&issues, MessageLevel::Warning, "COMM.PORT",
                          trCommVal("端口 %1 配置的规约号 %2 不在 PROTOCOLS 规约目录中")
                              .arg(info.portId)
                              .arg(info.protocol),
                          pageKey, QStringLiteral("CFGCOMMPORT#PORTPROTOCOLID"));
            } else if (segmentedProtocols) {
                const qint64 protoRowId = protocolIdToRowId.value(info.protocol);
                const bool monId =
                    (protoRowId >= 1 && protoRowId <= 31) || (protoRowId >= 224 && protoRowId <= 255);
                const bool acqId = (protoRowId >= 32 && protoRowId <= 223);
                if (info.usage == kPortUsageMonitoring && acqId) {
                    pushIssue(&issues, MessageLevel::Error, "COMM.PORT",
                              trCommVal("监控口 %1 配置了采集类规约（PROTOCOLS.ID=%2）")
                                  .arg(info.portId)
                                  .arg(protoRowId),
                              pageKey, QStringLiteral("CFGCOMMPORT#PORTPROTOCOLID"));
                } else if (info.usage == kPortUsageAcquisition && monId) {
                    pushIssue(&issues, MessageLevel::Error, "COMM.PORT",
                              trCommVal("采集口 %1 配置了监控类规约（PROTOCOLS.ID=%2）")
                                  .arg(info.portId)
                                  .arg(protoRowId),
                              pageKey, QStringLiteral("CFGCOMMPORT#PORTPROTOCOLID"));
                }
            }
        }

        // 物理传输参数校验
        if (isSerial && info.opened) {
            const qint64 baud = intCell(store, portTable, r, QStringLiteral("PARAASYNBAUD"), 0);
            const qint64 dataBits =
                intCell(store, portTable, r, QStringLiteral("PARAASYNDATABIT"), 0);
            const qint64 stopBit =
                intCell(store, portTable, r, QStringLiteral("PARAASYNSTOPBIT"), -1);
            if (baud <= 0) {
                pushIssue(&issues, MessageLevel::Error, "COMM.PORT",
                          trCommVal("串口 %1 的波特率 %2 无效").arg(info.portId).arg(baud),
                          pageKey, QStringLiteral("CFGCOMMPORT#PARAASYNBAUD"));
            }
            if (dataBits < 5 || dataBits > 8) {
                pushIssue(&issues, MessageLevel::Error, "COMM.PORT",
                          trCommVal("串口 %1 的数据位 %2 无效（应为 5..8）")
                              .arg(info.portId)
                              .arg(dataBits),
                          pageKey, QStringLiteral("CFGCOMMPORT#PARAASYNDATABIT"));
            }
            if (stopBit < 0 || stopBit > 2) {
                pushIssue(&issues, MessageLevel::Error, "COMM.PORT",
                          trCommVal("串口 %1 的停止位枚举 %2 无效（应为 0=1位 / 1=1.5位 / 2=2位）")
                              .arg(info.portId)
                              .arg(stopBit),
                          pageKey, QStringLiteral("CFGCOMMPORT#PARAASYNSTOPBIT"));
            }
        } else if (isCan && info.opened) {
            const qint64 speed = intCell(store, portTable, r, QStringLiteral("PARACANSPEED"), 0);
            if (speed < 5 || speed > 1000) {
                pushIssue(&issues, MessageLevel::Error, "COMM.PORT",
                          trCommVal("CAN 口 %1 的速率 PARACANSPEED=%2 超出范围 5..1000 Kbps")
                              .arg(info.portId)
                              .arg(speed),
                          pageKey, QStringLiteral("CFGCOMMPORT#PARACANSPEED"));
            }
        } else if (isEth) {
            const QString ipA = store->cell(portTable, r, QStringLiteral("PARANETADDR")).trimmed();
            const QString ipB = store->cell(portTable, r, QStringLiteral("PARANETADDRB")).trimmed();
            const qint64 netPort = intCell(store, portTable, r, QStringLiteral("PARANETPORT"), 0);
            const bool floatIp =
                intCell(store, portTable, r, QStringLiteral("IFUSEFLOATIP"), 0) != 0;
            if (!isValidIpv4(ipA)) {
                pushIssue(&issues, MessageLevel::Error, "COMM.PORT",
                          trCommVal("网口 %1 的 A 网地址「%2」不是有效 IPv4")
                              .arg(info.portId, ipA),
                          pageKey, QStringLiteral("CFGCOMMPORT#PARANETADDR"));
            }
            if (!isValidIpv4(ipB)) {
                pushIssue(&issues, MessageLevel::Error, "COMM.PORT",
                          trCommVal("网口 %1 的 B 网地址「%2」不是有效 IPv4")
                              .arg(info.portId, ipB),
                          pageKey, QStringLiteral("CFGCOMMPORT#PARANETADDRB"));
            }
            if (netPort < 0 || netPort > 65535) {
                pushIssue(&issues, MessageLevel::Error, "COMM.PORT",
                          trCommVal("网口 %1 的端口号 %2 超出 0..65535")
                              .arg(info.portId)
                              .arg(netPort),
                          pageKey, QStringLiteral("CFGCOMMPORT#PARANETPORT"));
            }
            if (floatIp) {
                if (ipA.isEmpty()) {
                    pushIssue(&issues, MessageLevel::Error, "COMM.FLOAT_IP",
                              trCommVal("网口 %1 启用了漂移 IP 但未填写 A 网地址")
                                  .arg(info.portId),
                              pageKey, QStringLiteral("CFGCOMMPORT#PARANETADDR"));
                } else if (!ipB.isEmpty() && ipA != ipB) {
                    pushIssue(&issues, MessageLevel::Error, "COMM.FLOAT_IP",
                              trCommVal("网口 %1 启用漂移 IP 时 A/B 网地址必须一致（A=%2, B=%3）")
                                  .arg(info.portId, ipA, ipB),
                              pageKey, QStringLiteral("CFGCOMMPORT#PARANETADDRB"));
                }
            }
        }
    }

    // 主从备用口闭环检查（COMM.REDUNDANT）
    QHash<QString, QString> claimedSlaves;  // "normSectId:slaveInSect" -> primary portId
    for (int i = 0; i < allPorts.size(); ++i) {
        const PortInfo &p = allPorts.at(i);
        if (p.slaveInSect <= 0) {
            continue;
        }
        const QString pageKey = QStringLiteral("comm.port:") + p.portId;
        if (p.slaveInSect == p.portInSect) {
            pushIssue(&issues, MessageLevel::Error, "COMM.REDUNDANT",
                      trCommVal("端口 %1 的备用口不能指向自身（SLAVEPORTINSECTID=%2）")
                          .arg(p.portId)
                          .arg(p.slaveInSect),
                      pageKey, QStringLiteral("CFGCOMMPORT#SLAVEPORTINSECTID"));
            continue;
        }
        const QString targetSlot = p.sectId + QLatin1Char(':') + QString::number(p.slaveInSect);
        if (!portBySectSlot.contains(targetSlot)) {
            pushIssue(&issues, MessageLevel::Error, "COMM.REDUNDANT",
                      trCommVal("端口 %1 指定的同板备用口板内序号 %2 不存在")
                          .arg(p.portId)
                          .arg(p.slaveInSect),
                      pageKey, QStringLiteral("CFGCOMMPORT#SLAVEPORTINSECTID"));
            continue;
        }
        const PortInfo &slave = portBySectSlot.value(targetSlot);
        if (!slave.opened) {
            pushIssue(&issues, MessageLevel::Error, "COMM.REDUNDANT",
                      trCommVal("端口 %1 的备用口 %2 未开放（IFOPENED=0）")
                          .arg(p.portId, slave.portId),
                      pageKey, QStringLiteral("CFGCOMMPORT#SLAVEPORTINSECTID"));
        }
        if (slave.usage != p.usage || slave.protocol != p.protocol) {
            pushIssue(&issues, MessageLevel::Error, "COMM.REDUNDANT",
                      trCommVal("端口 %1 与备用口 %2 的用途或规约不一致")
                          .arg(p.portId, slave.portId),
                      pageKey, QStringLiteral("CFGCOMMPORT#SLAVEPORTINSECTID"));
        }
        if (slave.slaveInSect > 0) {
            pushIssue(&issues, MessageLevel::Error, "COMM.REDUNDANT",
                      trCommVal("端口 %1 的备用口 %2 不能再串接备用口（禁止链式/环形配对）")
                          .arg(p.portId, slave.portId),
                      pageKey, QStringLiteral("CFGCOMMPORT#SLAVEPORTINSECTID"));
        }
        if (claimedSlaves.contains(targetSlot)) {
            pushIssue(&issues, MessageLevel::Error, "COMM.REDUNDANT",
                      trCommVal("端口 %1 与端口 %2 重复占用同一备用口 %3（主从口必须一对一）")
                          .arg(p.portId, claimedSlaves.value(targetSlot), slave.portId),
                      pageKey, QStringLiteral("CFGCOMMPORT#SLAVEPORTINSECTID"));
        } else {
            claimedSlaves.insert(targetSlot, p.portId);
        }
    }

    // ---------------- 4. 同采集口装置通讯地址唯一（COMM.ADDR） ----------------
    {
        CommTreeEditor editor(const_cast<arp::studio::StudioStore *>(store), nullptr);
        QHash<QString, QString> addrOwner;  // "portId:commAddr" -> unitId
        QHash<QString, qint64> addrLogic;
        const QString uTable = QStringLiteral("RTUNITINFO");
        for (int r = 0; r < store->rowCount(uTable); ++r) {
            const QString portId = editor.portOfUnit(r);
            if (portId.isEmpty()) {
                continue;
            }
            const qint64 addr = intCell(store, uTable, r, QStringLiteral("COMMADDR"), 0);
            if (addr <= 0) {
                continue;
            }
            const QString unitId = store->primaryKeyOf(uTable, r);
            const qint64 logicId = intCell(store, uTable, r, QStringLiteral("UNITLOGICID"), -1);
            const QString key = normKey(portId) + QLatin1Char(':') + QString::number(addr);
            if (addrOwner.contains(key)) {
                const qint64 otherLogic = addrLogic.value(key, -1);
                if (logicId <= 0 || otherLogic != logicId) {
                    pushIssue(&issues, MessageLevel::Error, "COMM.ADDR",
                              trCommVal("端口 %1 下装置 %2 与装置 %3 的通讯地址 COMMADDR=%4 冲突")
                                  .arg(portId, unitId, addrOwner.value(key))
                                  .arg(addr),
                              QStringLiteral("comm.port:") + portId,
                              QStringLiteral("RTUNITINFO:") + unitId);
                }
            } else {
                addrOwner.insert(key, unitId);
                addrLogic.insert(key, logicId);
            }
        }
    }

    // ---------------- 5. 双网地址（COMM.DOUBLENET） ----------------
    // 装置设成双网（DOUBLENET=1）就要有 B 网地址：A 网地址已经配了（装置的 A网IP 或网口的 A 网地址），
    // 装置的 B网IP（IPB）和所在网口的 B 网地址（PARANETADDRB）却一个都没填时，B 网那一路连不上，报错。
    // A、B 都还没填的是地址整个没配，不在这里报。同一网口挂几台装置时，除 IEC 61850
    // （每台装置各连各的）外，前置一个口只按端口的 A/B 网地址连一个对端，装置上各填各的 IP 不起作用，
    // 有效地址（装置的，没填取端口的）不一样时给警告。
    {
        CommTreeEditor editor(const_cast<arp::studio::StudioStore *>(store), nullptr);
        const QString uTable = QStringLiteral("RTUNITINFO");
        const QString pTable = QStringLiteral("CFGCOMMPORT");
        const QString mTable = QStringLiteral("CFGUNITMODEL");
        QHash<QString, qint64> unitTypeByModel;
        for (int mr = 0; mr < store->rowCount(mTable); ++mr) {
            unitTypeByModel.insert(
                normKey(store->primaryKeyOf(mTable, mr)),
                intCell(store, mTable, mr, QStringLiteral("UNITTYPE"), 0));
        }
        QHash<QString, QStringList> unitsOfPort;
        QHash<QString, QSet<QString> > ipAOfPort;
        QHash<QString, QSet<QString> > ipBOfPort;
        QStringList portOrder;
        for (int r = 0; r < store->rowCount(uTable); ++r) {
            const QString unitId = store->primaryKeyOf(uTable, r);
            const QString unitName = store->cell(uTable, r, QStringLiteral("UNITNAME")).trimmed();
            const QString ipA = store->cell(uTable, r, QStringLiteral("IPA")).trimmed();
            const QString ipB = store->cell(uTable, r, QStringLiteral("IPB")).trimmed();
            const QString portId = editor.portOfUnit(r);
            const int pRow = portId.isEmpty() ? -1 : store->findRow(pTable, QStringLiteral("PORTID"), portId);
            if (pRow < 0) {
                // 未挂端口但按 UNITTYPE=6 或 PROTOCOL=61850 直接合成通道的 61850 装置同样必须核对双网 B 网地址。
                const QString modelKey =
                    normKey(store->cell(uTable, r, QStringLiteral("UNITMODELID")));
                const bool isUnmounted61850 =
                    (unitTypeByModel.value(modelKey, 0) == 6) ||
                    (intCell(store, uTable, r, QStringLiteral("PROTOCOL"), 0) ==
                     kProtocolIdIec61850);
                if (isUnmounted61850 &&
                    intCell(store, uTable, r, QStringLiteral("DOUBLENET"), 0) == 1 &&
                    !ipA.isEmpty() && ipB.isEmpty()) {
                    pushIssue(&issues, MessageLevel::Error, "COMM.DOUBLENET",
                              trCommVal("未挂端口的 IEC 61850 装置「%1」（%2）设成双网，"
                                        "但装置的 B网IP 未填，B 网那一路连不上")
                                  .arg(unitName, unitId),
                              QStringLiteral("db.unit:") + unitId,
                              QStringLiteral("RTUNITINFO:") + unitId);
                }
                continue;
            }
            if (intCell(store, pTable, pRow, QStringLiteral("PORTTYPE"), -1) != kPortTypeNetwork) {
                continue;
            }
            const QString portA = store->cell(pTable, pRow, QStringLiteral("PARANETADDR")).trimmed();
            const QString portB = store->cell(pTable, pRow, QStringLiteral("PARANETADDRB")).trimmed();
            const bool hasA = !ipA.isEmpty() || !portA.isEmpty();
            if (intCell(store, uTable, r, QStringLiteral("DOUBLENET"), 0) == 1 && hasA &&
                ipB.isEmpty() && portB.isEmpty()) {
                pushIssue(&issues, MessageLevel::Error, "COMM.DOUBLENET",
                          trCommVal("装置「%1」（%2）设成双网，但装置的 B网IP 和所在网口 %3 的 B 网地址"
                                    "都没填，B 网那一路连不上")
                              .arg(unitName, unitId, portId),
                          QStringLiteral("comm.port:") + portId,
                          QStringLiteral("RTUNITINFO:") + unitId);
            }
            if (intCell(store, pTable, pRow, QStringLiteral("PORTPROTOCOLID"), 0) ==
                kProtocolIdIec61850) {
                continue;
            }
            if (!unitsOfPort.contains(portId)) {
                portOrder.append(portId);
            }
            unitsOfPort[portId].append(unitId);
            ipAOfPort[portId].insert(ipA.isEmpty() ? portA : ipA);
            ipBOfPort[portId].insert(ipB.isEmpty() ? portB : ipB);
        }
        for (int i = 0; i < portOrder.size(); ++i) {
            const QString &portId = portOrder.at(i);
            const QStringList &units = unitsOfPort.value(portId);
            if (units.size() < 2 ||
                (ipAOfPort.value(portId).size() < 2 && ipBOfPort.value(portId).size() < 2)) {
                continue;
            }
            pushIssue(&issues, MessageLevel::Warning, "COMM.DOUBLENET",
                      trCommVal("网口 %1 挂了 %2 台装置（%3），A/B 网 IP 不一样：这个规约一个口只按端口的"
                                " A/B 网地址连一个对端，装置上各填的 IP 不起作用；要各连各的，把装置挂到各自的网口")
                          .arg(portId)
                          .arg(units.size())
                          .arg(units.join(QStringLiteral("、"))),
                      QStringLiteral("comm.port:") + portId,
                      QStringLiteral("CFGCOMMPORT#PARANETADDR"));
        }
    }

    // ---------------- 6 & 7. 对上通道 CFGHOST → CFGDIAODU / CFGDIAODUSIG（COMM.UPSTREAM / COMM.CALC） ----------------
    QHash<QString, QString> ddByNodeNo;  // "normNode:normDdNo" -> DIAODUID
    const QString ddTable = QStringLiteral("CFGDIAODU");
    for (int r = 0; r < store->rowCount(ddTable); ++r) {
        const QString ddId = store->primaryKeyOf(ddTable, r);
        const QString node = normKey(store->cell(ddTable, r, QStringLiteral("NODEALIAID")));
        const QString ddNo = normKey(store->cell(ddTable, r, QStringLiteral("DDNO")));
        if (!ddNo.isEmpty() && ddNo != QLatin1String("0")) {
            const QString key = node + QLatin1Char(':') + ddNo;
            if (ddByNodeNo.contains(key)) {
                pushIssue(&issues, MessageLevel::Error, "COMM.UPSTREAM",
                          trCommVal("逻辑节点 %1 存在重复转发表号 DDNO=%2（调度转发 %3 与 %4）")
                              .arg(node, ddNo, ddId, ddByNodeNo.value(key)),
                          QStringLiteral("comm.dd:") + ddId, QStringLiteral("CFGDIAODU#DDNO"));
            } else {
                ddByNodeNo.insert(key, ddId);
            }
        }
    }

    QSet<QString> validYxIds;
    const QString yxTable = QStringLiteral("RTDIGITAL");
    for (int r = 0; r < store->rowCount(yxTable); ++r) {
        validYxIds.insert(normKey(store->primaryKeyOf(yxTable, r)));
    }

    // CFGHOST 检查
    const QString hostTable = QStringLiteral("CFGHOST");
    for (int r = 0; r < store->rowCount(hostTable); ++r) {
        const QString hostId = store->primaryKeyOf(hostTable, r);
        const QString pageKey = QStringLiteral("comm.host:") + hostId;
        const bool used = intCell(store, hostTable, r, QStringLiteral("ISUSED"), 0) != 0;
        if (!used) {
            continue;
        }
        const QString rawNode = store->cell(hostTable, r, QStringLiteral("NODEALIAID")).trimmed();
        const QString node = normKey(rawNode);
        const QString sect = normKey(store->cell(hostTable, r, QStringLiteral("SECTID")));
        const bool anyNode = rawNode.isEmpty();
        const bool anySect = sect.isEmpty() || sect == QLatin1String("0");
        const qint64 masterPort =
            intCell(store, hostTable, r, QStringLiteral("MASTERPORTINSECTID"), 0);
        if (masterPort <= 0) {
            pushIssue(&issues, MessageLevel::Warning, "COMM.UPSTREAM",
                      trCommVal("启用的对上主机转发 %1 尚未挂接对上端口").arg(hostId), pageKey,
                      QStringLiteral("CFGHOST#MASTERPORTINSECTID"));
        } else {
            QVector<PortInfo> monMatches;
            QVector<PortInfo> nonMonMatches;
            for (int pi = 0; pi < allPorts.size(); ++pi) {
                const PortInfo &cand = allPorts.at(pi);
                if (cand.portInSect != masterPort) {
                    continue;
                }
                if (!anyNode && cand.nodeAlias != node) {
                    continue;
                }
                if (!anySect && cand.sectId != sect) {
                    continue;
                }
                if (cand.usage < 0 || cand.usage == kPortUsageMonitoring) {
                    monMatches.append(cand);
                } else {
                    nonMonMatches.append(cand);
                }
            }
            if (monMatches.size() > 1) {
                pushIssue(&issues, MessageLevel::Error, "COMM.UPSTREAM",
                          trCommVal("对上主机转发 %1 在节点=%2、通配板卡下口号=%3 命中 %4 个监控口，"
                                    "无法唯一确定，请明确填写 SECTID")
                              .arg(hostId, node)
                              .arg(masterPort)
                              .arg(monMatches.size()),
                          pageKey, QStringLiteral("CFGHOST#SECTID"));
            } else if (monMatches.isEmpty()) {
                if (!nonMonMatches.isEmpty()) {
                    pushIssue(&issues, MessageLevel::Error, "COMM.UPSTREAM",
                              trCommVal("对上主机转发 %1 挂接到了采集口 %2（应挂接监控口 PORTUSAGE=0）")
                                  .arg(hostId, nonMonMatches.first().portId),
                              pageKey, QStringLiteral("CFGHOST#MASTERPORTINSECTID"));
                } else {
                    pushIssue(&issues, MessageLevel::Error, "COMM.UPSTREAM",
                              trCommVal("对上主机转发 %1 挂接的端口（节点=%2, 板卡=%3, 口号=%4）不存在")
                                  .arg(hostId, node, sect)
                                  .arg(masterPort),
                              pageKey, QStringLiteral("CFGHOST#MASTERPORTINSECTID"));
                }
            }
        }

        const QString ddNo = normKey(store->cell(hostTable, r, QStringLiteral("DDNO")));
        if (!ddNo.isEmpty() && ddNo != QLatin1String("0") &&
            !ddByNodeNo.contains(node + QLatin1Char(':') + ddNo)) {
            pushIssue(&issues, MessageLevel::Error, "COMM.UPSTREAM",
                      trCommVal("对上主机转发 %1 引用的转发表 DDNO=%2 在节点 %3 不存在")
                          .arg(hostId, ddNo, node),
                      pageKey, QStringLiteral("CFGHOST#DDNO"));
        }

        // NETPORTPARAM 白名单格式："上位机数(1..6),端口(0..65535),主站A[/B]网IP...,网关[A,B]"
        const QString netParam =
            store->cell(hostTable, r, QStringLiteral("NETPORTPARAM")).trimmed();
        if (!netParam.isEmpty()) {
            const QStringList tokens = netParam.split(QLatin1Char(','));
            qint64 count = 0;
            qint64 listenPort = -1;
            if (tokens.size() < 3) {
                pushIssue(&issues, MessageLevel::Error, "COMM.UPSTREAM",
                          trCommVal("对上主机转发 %1 的 NETPORTPARAM「%2」格式错误（至少 3 段）")
                              .arg(hostId, netParam),
                          pageKey, QStringLiteral("CFGHOST#NETPORTPARAM"));
            } else if (!parseInt(tokens.at(0), &count) || count < 1 || count > 6) {
                pushIssue(&issues, MessageLevel::Error, "COMM.UPSTREAM",
                          trCommVal("对上主机转发 %1 的 NETPORTPARAM 主站数量「%2」无效（应为 1..6）")
                              .arg(hostId, tokens.at(0).trimmed()),
                          pageKey, QStringLiteral("CFGHOST#NETPORTPARAM"));
            } else if (!parseInt(tokens.at(1), &listenPort) || listenPort < 0 ||
                       listenPort > 65535) {
                pushIssue(&issues, MessageLevel::Error, "COMM.UPSTREAM",
                          trCommVal("对上主机转发 %1 的 NETPORTPARAM 端口号「%2」无效（应为 0..65535）")
                              .arg(hostId, tokens.at(1).trimmed()),
                          pageKey, QStringLiteral("CFGHOST#NETPORTPARAM"));
            } else {
                const int n = static_cast<int>(count);
                const int total = tokens.size();
                const bool validSegCount = (total == 2 + n) || (total == 2 + n + 1) ||
                                           (total == 2 + 2 * n) || (total == 2 + 2 * n + 2);
                if (!validSegCount) {
                    pushIssue(&issues, MessageLevel::Error, "COMM.UPSTREAM",
                              trCommVal("对上主机转发 %1 的 NETPORTPARAM 段数 %2 与主站数量 %3 不匹配")
                                  .arg(hostId)
                                  .arg(total)
                                  .arg(count),
                              pageKey, QStringLiteral("CFGHOST#NETPORTPARAM"));
                } else {
                    for (int i = 2; i < total; ++i) {
                        const QString ip = tokens.at(i).trimmed();
                        if (ip.isEmpty() || ip == QLatin1String("0.0.0.0")) {
                            continue;
                        }
                        if (!isValidIpv4(ip) || ip == QLatin1String("255.255.255.255")) {
                            pushIssue(&issues, MessageLevel::Error, "COMM.UPSTREAM",
                                      trCommVal("对上主机转发 %1 的 NETPORTPARAM 地址「%2」无效")
                                          .arg(hostId, ip),
                                      pageKey, QStringLiteral("CFGHOST#NETPORTPARAM"));
                        }
                    }
                }
            }
        }

        // FILTERYX 遥控总允许遥信 ID
        const QString filterYx = store->cell(hostTable, r, QStringLiteral("FILTERYX")).trimmed();
        if (!filterYx.isEmpty()) {
            qint64 yxId = 0;
            if (!parseInt(filterYx, &yxId) || (yxId > 0 && !validYxIds.contains(QString::number(yxId)))) {
                pushIssue(&issues, MessageLevel::Error, "COMM.UPSTREAM",
                          trCommVal("对上主机转发 %1 的遥控允许遥信 FILTERYX=%2 不存在")
                              .arg(hostId, filterYx),
                          pageKey, QStringLiteral("CFGHOST#FILTERYX"));
            }
        }
    }

    // CFGDIAODUSIG 检查与统计核对
    const PointLookupIndex ptIndex = buildPointLookup(store);
    const QString sigTable = QStringLiteral("CFGDIAODUSIG");
    QSet<QString> ddSeqSeen;
    QHash<QString, int> actualYcCount;
    QHash<QString, int> actualYxSpCount;
    QHash<QString, int> actualYxDpCount;

    for (int r = 0; r < store->rowCount(sigTable); ++r) {
        const QString id = store->primaryKeyOf(sigTable, r);
        const QString node = normKey(store->cell(sigTable, r, QStringLiteral("NODEALIAID")));
        const QString ddNo = normKey(store->cell(sigTable, r, QStringLiteral("DDNO")));
        const QString ddKey = node + QLatin1Char(':') + ddNo;
        const QString ddId = ddByNodeNo.value(ddKey);
        const QString pageKey = ddId.isEmpty() ? QString() : QStringLiteral("comm.dd:") + ddId;
        const QString objKey = QStringLiteral("CFGDIAODUSIG:") + id;

        const qint64 validFlag = intCell(store, sigTable, r, QStringLiteral("VALIDFLAG"), 1);
        const qint64 sigType = intCell(store, sigTable, r, QStringLiteral("SIGTYPE"), 0);
        const QString rawDdSeq = store->cell(sigTable, r, QStringLiteral("DDSEQID")).trimmed();
        qint64 ddSeq = 0;
        const bool ddSeqParsed = !rawDdSeq.isEmpty() && parseInt(rawDdSeq, &ddSeq);
        const QString unitId = store->cell(sigTable, r, QStringLiteral("UNITID")).trimmed();
        const QString chId = store->cell(sigTable, r, QStringLiteral("CHANNELID")).trimmed();

        double ycRange = 0.0;
        if (parseDouble(store->cell(sigTable, r, QStringLiteral("YCRANGE")), &ycRange) &&
            ycRange < 0.0) {
            pushIssue(&issues, MessageLevel::Error, "COMM.UPSTREAM",
                      trCommVal("转发信号 %1 的遥测死区 YCRANGE=%2 不能为负数")
                          .arg(id)
                          .arg(ycRange),
                      pageKey, objKey);
        }

        if (validFlag == 0) {
            continue;
        }

        qint64 effectiveType = sigType;
        if (sigType == 0) {
            int matchedCount = 0;
            for (int t = 1; t <= 5; ++t) {
                if (ptIndex.byUnitSeq.contains(PointLookupIndex::seqKey(t, unitId, chId))) {
                    effectiveType = t;
                    ++matchedCount;
                }
            }
            if (matchedCount > 1) {
                pushIssue(&issues, MessageLevel::Error, "COMM.UPSTREAM",
                          trCommVal("转发信号 %1 未填 SIGTYPE 且 (UNITID=%2, CHANNELID=%3) 在多张点表中存在歧义")
                              .arg(id, unitId, chId),
                          pageKey, objKey);
            } else if (matchedCount == 0 && !unitId.isEmpty() && unitId != QLatin1String("0")) {
                pushIssue(&issues, MessageLevel::Error, "COMM.UPSTREAM",
                          trCommVal("转发信号 %1 未填 SIGTYPE 且 (UNITID=%2, CHANNELID=%3) 未命中任何点表")
                              .arg(id, unitId, chId),
                          pageKey, objKey);
            }
        } else if (sigType < 1 || sigType > 5) {
            pushIssue(&issues, MessageLevel::Error, "COMM.UPSTREAM",
                      trCommVal("转发信号 %1 的信号类型 SIGTYPE=%2 无效（应为 1..5）")
                          .arg(id)
                          .arg(sigType),
                      pageKey, objKey);
        }

        if (!ddSeqParsed || ddSeq < 0 || ddSeq > 0xFFFFFF) {
            pushIssue(&issues, MessageLevel::Error, "COMM.UPSTREAM",
                      trCommVal("转发信号 %1 的调度序号 DDSEQID「%2」无效（应为 0..16777215）")
                          .arg(id, rawDdSeq),
                      pageKey, objKey);
        } else if (effectiveType >= 1 && effectiveType <= 5) {
            // 与前置 dispatch_forward_config 对齐：遥控(4)与遥设(5)共享同一控制信息体地址空间，且 DDSEQID=0 也参与判重。
            const qint64 seqGroup = (effectiveType == 4 || effectiveType == 5) ? 4 : effectiveType;
            const QString seqKey = ddKey + QLatin1Char(':') + QString::number(seqGroup) +
                                   QLatin1Char(':') + QString::number(ddSeq);
            if (ddSeqSeen.contains(seqKey)) {
                pushIssue(&issues, MessageLevel::Error, "COMM.UPSTREAM",
                          trCommVal("转发表 DDNO=%1 中类型 %2 的调度序号 DDSEQID=%3 重复（记录 %4）")
                              .arg(ddNo)
                              .arg(effectiveType == 4 || effectiveType == 5
                                       ? QStringLiteral("4/5(遥控/遥设)")
                                       : QString::number(effectiveType))
                              .arg(ddSeq)
                              .arg(id),
                          pageKey, objKey);
            } else {
                ddSeqSeen.insert(seqKey);
            }
        }

        if (effectiveType == 1) {
            actualYcCount[ddKey] = actualYcCount.value(ddKey, 0) + 1;
        } else if (effectiveType == 2) {
            const qint64 subType = intCell(store, sigTable, r, QStringLiteral("SIGSUBTYPE"), 0);
            if (subType == 1) {
                actualYxDpCount[ddKey] = actualYxDpCount.value(ddKey, 0) + 1;
            } else {
                actualYxSpCount[ddKey] = actualYxSpCount.value(ddKey, 0) + 1;
            }
        }

        if (sigType >= 1 && sigType <= 5 && !unitId.isEmpty() && unitId != QLatin1String("0")) {
            const QString lk = PointLookupIndex::seqKey(int(sigType), unitId, chId);
            if (!ptIndex.byUnitSeq.contains(lk)) {
                pushIssue(&issues, MessageLevel::Error, "COMM.UPSTREAM",
                          trCommVal("转发信号 %1 的映射 (UNITID=%2, CHANNELID=%3, SIGTYPE=%4) 未命中对应点表 SEQINNODE")
                              .arg(id, unitId, chId)
                              .arg(sigType),
                          pageKey, objKey);
            } else {
                const PointTarget &pt = ptIndex.byUnitSeq.value(lk);
                const QString curUnitName =
                    store->cell(sigTable, r, QStringLiteral("UNITNAME")).trimmed();
                const QString curChName =
                    store->cell(sigTable, r, QStringLiteral("CHANNELNAME")).trimmed();
                const QString liveUnitName = ptIndex.unitNames.value(normKey(unitId));
                if ((!curUnitName.isEmpty() && !liveUnitName.isEmpty() &&
                     curUnitName != liveUnitName) ||
                    (!curChName.isEmpty() && !pt.name.isEmpty() && curChName != pt.name)) {
                    pushIssue(&issues, MessageLevel::Warning, "COMM.UPSTREAM",
                              trCommVal("转发信号 %1 的装置或点名称与当前点表不一致（可执行通讯自动纠偏刷新）")
                                  .arg(id),
                              pageKey, objKey);
                }
            }
        }
    }

    // 7. COMM.CALC：CFGDIAODU 统计列一致性（仅当已填非零统计值且与实际偏差时提示警告）。
    for (int r = 0; r < store->rowCount(ddTable); ++r) {
        const QString ddId = store->primaryKeyOf(ddTable, r);
        const QString node = normKey(store->cell(ddTable, r, QStringLiteral("NODEALIAID")));
        const QString ddNo = normKey(store->cell(ddTable, r, QStringLiteral("DDNO")));
        const QString ddKey = node + QLatin1Char(':') + ddNo;
        const qint64 cfgYc = intCell(store, ddTable, r, QStringLiteral("NUMYC_A"), 0);
        const qint64 cfgYxSp = intCell(store, ddTable, r, QStringLiteral("NUMYX_SP"), 0);
        const qint64 cfgYxDp = intCell(store, ddTable, r, QStringLiteral("NUMYX_DP"), 0);
        const int actYc = actualYcCount.value(ddKey, 0);
        const int actYxSp = actualYxSpCount.value(ddKey, 0);
        const int actYxDp = actualYxDpCount.value(ddKey, 0);
        if ((cfgYc > 0 && cfgYc != actYc) || (cfgYxSp > 0 && cfgYxSp != actYxSp) ||
            (cfgYxDp > 0 && cfgYxDp != actYxDp)) {
            pushIssue(&issues, MessageLevel::Warning, "COMM.CALC",
                      trCommVal("转发表 %1（DDNO=%2）的统计列（YC=%3/%4, 单点YX=%5/%6, 双点YX=%7/%8）与明细行数不一致")
                          .arg(ddId, ddNo)
                          .arg(cfgYc)
                          .arg(actYc)
                          .arg(cfgYxSp)
                          .arg(actYxSp)
                          .arg(cfgYxDp)
                          .arg(actYxDp),
                      QStringLiteral("comm.dd:") + ddId, QStringLiteral("CFGDIAODU#NUMYC_A"));
        }
    }

    // ---------------- 8. Modbus 保留参数规则语法校验（COMM.MODBUS_MODEL） ----------------
    {
        const QString mTable = QStringLiteral("CFGUNITMODEL");
        for (int r = 0; r < store->rowCount(mTable); ++r) {
            const QString modelId = store->primaryKeyOf(mTable, r);
            const QString modelName =
                store->cell(mTable, r, QStringLiteral("UNITMODELNAME")).trimmed();
            const QStringList rules = arp::protocol::extractCombinedModbusRuleLines(
                store->cell(mTable, r, QStringLiteral("RES")),
                store->cell(mTable, r, QStringLiteral("RESINFO")));
            if (rules.isEmpty()) {
                continue;
            }
            arp::protocol::ModbusUnitModel parsed;
            QString parseErr;
            if (!arp::protocol::parseModbusModelText(rules.join(QLatin1Char(';')), &parsed, true,
                                                     nullptr, &parseErr)) {
                pushIssue(&issues, MessageLevel::Error, "COMM.MODBUS_MODEL",
                          trCommVal("装置模板「%1」（%2）的 Modbus 保留参数错误：%3")
                              .arg(modelName, modelId, parseErr),
                          QStringLiteral("db.model:") + modelId,
                          QStringLiteral("CFGUNITMODEL#RES"));
            }
        }
        const QString uTable = QStringLiteral("RTUNITINFO");
        for (int r = 0; r < store->rowCount(uTable); ++r) {
            const QString unitId = store->primaryKeyOf(uTable, r);
            const QString unitName = store->cell(uTable, r, QStringLiteral("UNITNAME")).trimmed();
            const QStringList rules = arp::protocol::extractCombinedModbusRuleLines(
                store->cell(uTable, r, QStringLiteral("RESINFO")),
                store->cell(uTable, r, QStringLiteral("RES")));
            if (rules.isEmpty()) {
                continue;
            }
            arp::protocol::ModbusUnitModel parsed;
            QString parseErr;
            if (!arp::protocol::parseModbusModelText(rules.join(QLatin1Char(';')), &parsed, true,
                                                     nullptr, &parseErr)) {
                pushIssue(&issues, MessageLevel::Error, "COMM.MODBUS_MODEL",
                          trCommVal("装置「%1」（%2）的 Modbus 保留参数错误：%3")
                              .arg(unitName, unitId, parseErr),
                          QStringLiteral("db.unit:") + unitId,
                          QStringLiteral("RTUNITINFO#RESINFO"));
            }
        }
    }

    return issues;
}

bool repairCommConfig(arp::studio::StudioStore *store, CommRepairReport *report, QString *error) {
    CommRepairReport localReport;
    if (store == nullptr) {
        if (report != nullptr) {
            *report = localReport;
        }
        return false;
    }

    const PointLookupIndex ptIndex = buildPointLookup(store);
    const QString sigTable = QStringLiteral("CFGDIAODUSIG");
    const QString ddTable = QStringLiteral("CFGDIAODU");

    store->beginBatch();
    bool ok = true;

    QHash<QString, int> actualYcCount;
    QHash<QString, int> actualYxSpCount;
    QHash<QString, int> actualYxDpCount;

    for (int r = 0; ok && r < store->rowCount(sigTable); ++r) {
        const qint64 validFlag = intCell(store, sigTable, r, QStringLiteral("VALIDFLAG"), 1);
        const qint64 sigType = intCell(store, sigTable, r, QStringLiteral("SIGTYPE"), 0);
        const QString node = normKey(store->cell(sigTable, r, QStringLiteral("NODEALIAID")));
        const QString ddNo = normKey(store->cell(sigTable, r, QStringLiteral("DDNO")));
        const QString ddKey = node + QLatin1Char(':') + ddNo;

        if (validFlag != 0) {
            if (sigType == 1) {
                actualYcCount[ddKey] = actualYcCount.value(ddKey, 0) + 1;
            } else if (sigType == 2) {
                const qint64 subType = intCell(store, sigTable, r, QStringLiteral("SIGSUBTYPE"), 0);
                if (subType == 1) {
                    actualYxDpCount[ddKey] = actualYxDpCount.value(ddKey, 0) + 1;
                } else {
                    actualYxSpCount[ddKey] = actualYxSpCount.value(ddKey, 0) + 1;
                }
            }
        }

        const QString unitId = store->cell(sigTable, r, QStringLiteral("UNITID")).trimmed();
        const QString chId = store->cell(sigTable, r, QStringLiteral("CHANNELID")).trimmed();
        if (sigType < 1 || sigType > 5 || unitId.isEmpty() || unitId == QLatin1String("0")) {
            continue;
        }

        const PointTarget *matched = nullptr;
        bool drifted = false;
        const QString seqKey = PointLookupIndex::seqKey(int(sigType), unitId, chId);
        if (ptIndex.byUnitSeq.contains(seqKey)) {
            matched = &ptIndex.byUnitSeq.constFind(seqKey).value();
        } else {
            // CHANNELID 发生漂移：优先按 (UNITID, MMSVARNAME) 纠偏，其次按 (UNITID, CHANNELNAME)。
            const QString mms = store->cell(sigTable, r, QStringLiteral("MMSVARNAME")).trimmed();
            if (!mms.isEmpty()) {
                const QString mk = PointLookupIndex::textKey(int(sigType), unitId, mms);
                if (ptIndex.byUnitMms.contains(mk)) {
                    matched = &ptIndex.byUnitMms.constFind(mk).value();
                    drifted = true;
                }
            }
            if (matched == nullptr) {
                const QString chName =
                    store->cell(sigTable, r, QStringLiteral("CHANNELNAME")).trimmed();
                if (!chName.isEmpty()) {
                    const QString nk = PointLookupIndex::textKey(int(sigType), unitId, chName);
                    if (ptIndex.byUnitName.contains(nk)) {
                        matched = &ptIndex.byUnitName.constFind(nk).value();
                        drifted = true;
                    }
                }
            }
        }
        if (matched == nullptr) {
            continue;
        }

        QHash<QString, QString> changes;
        bool fixedChannel = false;
        bool refreshedName = false;
        if (drifted && !matched->seqInNode.isEmpty() &&
            !arp::studio::sameKey(chId, matched->seqInNode)) {
            changes.insert(QStringLiteral("CHANNELID"), matched->seqInNode);
            fixedChannel = true;
        }
        if (!matched->unitLogicId.isEmpty() &&
            !arp::studio::sameKey(store->cell(sigTable, r, QStringLiteral("UNITLOGICID")),
                                  matched->unitLogicId)) {
            changes.insert(QStringLiteral("UNITLOGICID"), matched->unitLogicId);
        }
        if (!matched->mmsVar.isEmpty() &&
            store->cell(sigTable, r, QStringLiteral("MMSVARNAME")).trimmed() != matched->mmsVar) {
            changes.insert(QStringLiteral("MMSVARNAME"), clipUtf8(matched->mmsVar, 80));
        }
        const QString liveUnitName = ptIndex.unitNames.value(normKey(unitId));
        if (!liveUnitName.isEmpty() &&
            store->cell(sigTable, r, QStringLiteral("UNITNAME")).trimmed() != liveUnitName) {
            changes.insert(QStringLiteral("UNITNAME"), clipUtf8(liveUnitName, 80));
            refreshedName = true;
        }
        if (!matched->name.isEmpty() &&
            store->cell(sigTable, r, QStringLiteral("CHANNELNAME")).trimmed() != matched->name) {
            changes.insert(QStringLiteral("CHANNELNAME"), clipUtf8(matched->name, 80));
            refreshedName = true;
        }
        if (!changes.isEmpty()) {
            ok = store->updateCells(sigTable, r, changes, error);
            if (ok) {
                if (fixedChannel) {
                    ++localReport.channelIdRepaired;
                }
                if (refreshedName) {
                    ++localReport.namesRefreshed;
                }
            }
        }
    }

    for (int r = 0; ok && r < store->rowCount(ddTable); ++r) {
        const QString node = normKey(store->cell(ddTable, r, QStringLiteral("NODEALIAID")));
        const QString ddNo = normKey(store->cell(ddTable, r, QStringLiteral("DDNO")));
        const QString ddKey = node + QLatin1Char(':') + ddNo;
        const QString actYc = QString::number(actualYcCount.value(ddKey, 0));
        const QString actYxSp = QString::number(actualYxSpCount.value(ddKey, 0));
        const QString actYxDp = QString::number(actualYxDpCount.value(ddKey, 0));
        QHash<QString, QString> changes;
        if (!arp::studio::sameKey(store->cell(ddTable, r, QStringLiteral("NUMYC_A")), actYc)) {
            changes.insert(QStringLiteral("NUMYC_A"), actYc);
        }
        if (!arp::studio::sameKey(store->cell(ddTable, r, QStringLiteral("NUMYX_SP")), actYxSp)) {
            changes.insert(QStringLiteral("NUMYX_SP"), actYxSp);
        }
        if (!arp::studio::sameKey(store->cell(ddTable, r, QStringLiteral("NUMYX_DP")), actYxDp)) {
            changes.insert(QStringLiteral("NUMYX_DP"), actYxDp);
        }
        if (!changes.isEmpty()) {
            ok = store->updateCells(ddTable, r, changes, error);
            if (ok) {
                ++localReport.dispatchCountsUpdated;
            }
        }
    }

    if (!ok) {
        store->failBatch(error != nullptr ? *error : QString());
    }
    ok = store->endBatch(error) && ok;
    if (report != nullptr) {
        *report = localReport;
    }
    return ok;
}

}  // namespace commcfg
}  // namespace arp
