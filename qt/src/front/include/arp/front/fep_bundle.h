#ifndef ARP_FRONT_FEP_BUNDLE_H
#define ARP_FRONT_FEP_BUNDLE_H

#include "arp/front/export.h"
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

// 前置受保护二进制配置包（.arpfep）元信息：
//   - 线上与落盘采用纯二进制紧凑结构 + zlib 压缩 + RFC 8439 ChaCha20 加密 +
//     Encrypt-then-MAC HMAC-SHA256 认证封装（魔数 "ARPFEP2\0"），彻底无 JSON/INI 明文，
//     既无法人工阅读，又拒绝任何单比特篡改、截断、附加数据或降级攻击；
//   - 生产环境通过环境变量 ARP_FEP_KEY（缺省回退 ARP_NETBUS_SECRET）启用站内密钥保护，
//     可选设置 ARP_FEP_REQUIRE_KEY=1 强制拒绝未带站内密钥的配置包；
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
    bool siteKeyProtected;

    FepBundleMeta()
        : formatVersion(2)
        , bundleId()
        , nodeAliaId(0)
        , nodeName()
        , dbConfigVersion(0)
        , publishedAtUtc()
        , publisher()
        , note()
        , sha256()
        , siteKeyProtected(false)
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

// 前置本地实时数据点表目录项（直接供 arp_fep_view 的 realtime::Page 使用，不连数据库）。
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

// 前置无库实时界面目录（供 realtime::Page 与 ProtoMonitorPage 加载）。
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

// 前置完整离线/下发配置包（纯二进制认证加密格式 ARPFEP2\0）。
struct ARP_FRONT_IO_EXPORT FepBundle {
    FepBundleMeta meta;
    rtdb::Capacity capacity;
    QVector<FepNodeEndpoint> nodes;
    QVector<PortConfig> ports;
    QVector<PortConfig> forwards;
    bool hasWfTables;
    wf::WfTables wfTables;
    FepCatalog catalog;

    FepBundle();

    // 从运行环境读取配置包保护密钥（优先 ARP_FEP_KEY，未设时回退 ARP_NETBUS_SECRET）。
    static QByteArray envSecret();
    // 从运行环境读取是否强制要求站内密钥（ARP_FEP_REQUIRE_KEY=1/true/yes）。
    static bool envRequireSiteKey();

    // 使用当前环境密钥策略编码为不可读、防篡改二进制包（ARPFEP2\0）；
    // sha256Hex 可选输出规范二进制明文载荷的 64 位小写十六进制内容指纹。
    QByteArray encode(QString* sha256Hex = nullptr) const;
    // 显式指定密钥与强制策略编码为二进制包；失败时返回 false 并填写 error。
    bool encodeWithSecret(const QByteArray& secret, bool requireSiteKey, QByteArray* outBytes,
                          QString* sha256Hex = nullptr, QString* error = nullptr) const;

    // 使用当前环境密钥策略验签、解密并解析二进制配置包（拒绝任何明文 JSON/INI 或旧版格式）。
    static bool decode(const QByteArray& rawBytes, FepBundle* out, QString* error);
    // 显式指定密钥与强制策略验签、解密并解析二进制配置包。
    static bool decodeWithSecret(const QByteArray& rawBytes, const QByteArray& secret,
                                 bool requireSiteKey, FepBundle* out, QString* error);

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

// 前置机本地配置包原子存储：维护 active.arpfep 与 previous.arpfep，支持验签后原子替换与一键回滚。
class ARP_FRONT_IO_EXPORT FepBundleStore {
public:
    explicit FepBundleStore(const QString& directory);

    QString directory() const;
    QString activePath() const;
    QString previousPath() const;
    bool hasActive() const;
    bool hasPrevious() const;

    bool loadActive(FepBundle* out, QString* error) const;
    // 先校验 HMAC-SHA256、解密并解码，通过后备份旧 active -> previous，再经 QSaveFile 原子写入新 active。
    bool applyBytes(const QByteArray& rawBytes, FepBundle* appliedOut, QString* error);
    // 校验 previous.arpfep 后与 active.arpfep 原子互换。
    bool rollback(FepBundle* restoredOut, QString* error);

private:
    QString m_directory;
};

}  // namespace front
}  // namespace arp

#endif  // ARP_FRONT_FEP_BUNDLE_H
