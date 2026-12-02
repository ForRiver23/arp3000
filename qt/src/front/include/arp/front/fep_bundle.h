#ifndef ARP_FRONT_FEP_BUNDLE_H
#define ARP_FRONT_FEP_BUNDLE_H

#include "arp/front/port_config.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/wf/wf_config.h"

#include <QtCore/QByteArray>
#include <QtCore/QMap>
#include <QtCore/QString>
#include <QtCore/QVector>
#include <QtGlobal>

#include <vector>

namespace arp {
namespace front {

// 前置压缩配置包（.arpfep）元信息：
//   - 线上采用 8 字节魔数 "ARPFEP1\0" + 32 字节 SHA-256（未压缩 UTF-8 JSON 摘要）+ zlib 压缩体；
//   - 前置机完全无数据库、无 SQLite，仅凭本文件即可完成本地实时库建段、采集/转发驱动、
//     双网桥接与前置本地轻量实时监视（arp_fep_view）。
struct FepBundleMeta {
    int formatVersion;
    QString bundleId;
    qint64 nodeAliaId;
    QString nodeName;
    qint64 dbConfigVersion;
    QString publishedAtUtc;
    QString publisher;
    QString note;
    QString sha256;

    FepBundleMeta()
        : formatVersion(1)
        , bundleId()
        , nodeAliaId(0)
        , nodeName()
        , dbConfigVersion(0)
        , publishedAtUtc()
        , publisher()
        , note()
        , sha256()
    {
    }
};

// RTNODEINFO 节点摘要（供前置定位本机与主/备中心服务器 A/B 双网地址）。
struct FepNodeEndpoint {
    qint64 nodeId;
    qint64 nodeAliaId;
    QString nodeName;
    QString nodeAliaName;
    qint64 nodeType;
    qint64 hostSlaveProp;
    QString addressA;
    QString addressB;
    int bDoubleNet;
    qint64 abFlag;

    FepNodeEndpoint()
        : nodeId(0)
        , nodeAliaId(0)
        , nodeName()
        , nodeAliaName()
        , nodeType(0)
        , hostSlaveProp(0)
        , addressA()
        , addressB()
        , bDoubleNet(0)
        , abFlag(-1)
    {
    }
};

// 前置本地报文监视端口目录项（直接供 arp_fep_view 的 ProtoMonitorPage 使用，不连数据库）。
struct FepCatalogPort {
    qint64 portId;
    QString name;
    QString protocolName;
    QString usage;
    qint64 node;
    QString nodeName;
    qint64 board;
    QString boardName;
    qint64 boardOrder;
    qint64 order;
    bool opened;

    FepCatalogPort()
        : portId(0)
        , name()
        , protocolName()
        , usage()
        , node(-1)
        , nodeName()
        , board(-1)
        , boardName()
        , boardOrder(0)
        , order(0)
        , opened(true)
    {
    }
};

// 前置本地实时数据点表目录项（直接供 arp_fep_view 的 RealtimePage 使用，不连数据库）。
struct FepCatalogAnalog {
    qint64 signalId;
    QString signalName;
    qint64 siteId;
    qint64 bayId;
    qint64 unitId;
    qint64 pointId;
    qint64 valUnitId;
    double alarmTop;
    double alarmBottom;
    double scale;
    double scope;

    FepCatalogAnalog()
        : signalId(0)
        , signalName()
        , siteId(0)
        , bayId(0)
        , unitId(0)
        , pointId(0)
        , valUnitId(0)
        , alarmTop(0.0)
        , alarmBottom(0.0)
        , scale(0.0)
        , scope(0.0)
    {
    }
};

struct FepCatalogDigital {
    qint64 signalId;
    QString signalName;
    qint64 siteId;
    qint64 bayId;
    qint64 unitId;
    qint64 pointId;

    FepCatalogDigital()
        : signalId(0)
        , signalName()
        , siteId(0)
        , bayId(0)
        , unitId(0)
        , pointId(0)
    {
    }
};

struct FepCatalogPower {
    qint64 signalId;
    QString signalName;
    qint64 siteId;
    qint64 bayId;
    qint64 unitId;
    qint64 pointId;

    FepCatalogPower()
        : signalId(0)
        , signalName()
        , siteId(0)
        , bayId(0)
        , unitId(0)
        , pointId(0)
    {
    }
};

struct FepCatalogControl {
    qint64 signalId;
    QString signalName;
    qint64 siteId;
    qint64 bayId;
    qint64 unitId;
    qint64 closePointId;
    qint64 controlType;

    FepCatalogControl()
        : signalId(0)
        , signalName()
        , siteId(0)
        , bayId(0)
        , unitId(0)
        , closePointId(0)
        , controlType(0)
    {
    }
};

struct FepCatalogUnit {
    qint64 unitId;
    QString unitName;
    qint64 siteId;

    FepCatalogUnit() : unitId(0), unitName(), siteId(0) {}
};

// 前置无库实时界面目录（供 RealtimePage 与 ProtoMonitorPage 加载）。
struct FepCatalog {
    QMap<qint64, QString> sites;
    QMap<qint64, QString> bays;
    QMap<qint64, QString> valueUnits;
    QVector<FepCatalogUnit> units;
    QVector<FepCatalogPort> ports;
    QVector<FepCatalogAnalog> analogs;
    QVector<FepCatalogDigital> digitals;
    QVector<FepCatalogPower> powers;
    QVector<FepCatalogControl> controls;
};

// 前置完整离线/下发配置包。
struct FepBundle {
    FepBundleMeta meta;
    rtdb::Capacity capacity;
    QVector<FepNodeEndpoint> nodes;
    QVector<PortConfig> ports;
    QVector<PortConfig> forwards;
    bool hasWfTables;
    wf::WfTables wfTables;
    FepCatalog catalog;

    FepBundle();

    // 编码为带魔数与 SHA-256 校验的 zlib 压缩包；sha256Hex 可选输出 64 位小写十六进制摘要。
    QByteArray encode(QString* sha256Hex = nullptr) const;
    // 解码并校验 SHA-256（同时兼容未压缩 UTF-8 JSON 以便人工排查）。
    static bool decode(const QByteArray& rawBytes, FepBundle* out, QString* error);

    bool saveToFile(const QString& path, QString* error) const;
    static bool loadFromFile(const QString& path, FepBundle* out, QString* error);

    // 中心服务器侧：从配置库按 NODEALIAID 打包生成完整 .arpfep（nodeAliaId == 0 表示整站）。
    static bool exportFromDatabase(const QString& dbIniPath, qint64 nodeAliaId,
                                   const QString& publisher, const QString& note, FepBundle* out,
                                   QString* error);
    // 列出配置库 RTNODEINFO 中的全部节点（供 arp_fep_deploy / arp_studio 选节点）。
    static bool listNodesFromDatabase(const QString& dbIniPath, QVector<FepNodeEndpoint>* out,
                                      QString* error);

    // 提取本前置管辖的点号与控制目标集合（已去重升序，供桥接上送与 popControlDownForTargets 使用）。
    std::vector<std::int64_t> ownedAnalogIds() const;
    std::vector<std::int64_t> ownedDigitalIds() const;
    std::vector<std::int64_t> ownedPowerIds() const;
    std::vector<rtdb::ControlTargetKey> ownedControlTargets() const;
};

// 前置机本地配置包原子存储：维护 active.arpfep 与 previous.arpfep，支持校验后原子替换与一键回滚。
class FepBundleStore {
public:
    explicit FepBundleStore(const QString& directory);

    QString directory() const;
    QString activePath() const;
    QString previousPath() const;
    bool hasActive() const;
    bool hasPrevious() const;

    bool loadActive(FepBundle* out, QString* error) const;
    // 先校验 SHA-256 并解码，通过后备份旧 active -> previous，再经 QSaveFile 原子写入新 active。
    bool applyBytes(const QByteArray& rawBytes, FepBundle* appliedOut, QString* error);
    // 校验 previous.arpfep 后与 active.arpfep 原子互换。
    bool rollback(FepBundle* restoredOut, QString* error);

private:
    QString m_directory;
};

}  // namespace front
}  // namespace arp

#endif  // ARP_FRONT_FEP_BUNDLE_H
