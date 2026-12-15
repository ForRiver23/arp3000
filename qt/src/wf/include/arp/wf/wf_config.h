#ifndef ARP_WF_WF_CONFIG_H
#define ARP_WF_WF_CONFIG_H

#include "arp/wf/export.h"

#include "arp/model/primary_equipment.h"
#include "arp/model/signal_calc.h"
#include "arp/operate/sign_types.h"
#include "arp/operate/sysinfo_types.h"
#include "arp/operate/wf_types.h"

#include <QHash>
#include <QList>
#include <QString>
#include <QtGlobal>

namespace arp {
namespace wf {

// 五防用到的配置行，一张表一个列表，结构沿用各模块已有的行结构（字段名与原列一致）。
// 由 WfConfigLoader 从库里装，自检也可以直接在代码里填。
struct WfTables {
    QList<arp::SYSINFOTABLE> sysInfo;     // 只用第一行
    QList<arp::CFGWFSYSPARAM> sysParams;  // 只用 ID 最小的一行
    QList<arp::CFGWFRULE> rules;
    QList<arp::CFGWFRULEWARNINGTYPE> warningTypes;
    QList<arp::CFGSITE> sites;
    QList<arp::CFGBAY> bays;
    QList<arp::CFGEQUIP> equips;
    QList<arp::RTDIGITAL> digitals;
    QList<arp::RTCONTROL> controls;
    QList<arp::CFGWFDEFAULTOPERTERM> defaultTerms;
    QList<arp::CFGWFEQUIPOPERTERM> equipTerms;
    QList<arp::CFGWFLINKDEFINE> linkDefines;
    QList<arp::CFGWFTICKETTEMPLATEPARA> ticketTemplates;  // 只用 ID 最小的一行
    QList<arp::WFHOSTCFG> hosts;
    QList<arp::WFSIGMAP> sigMaps;
    QList<arp::CFGWFEQUIPLOCK> equipLocks;
    QList<arp::STDWFLOCKTYPE> lockTypes;
    QList<arp::CFGWFKEYCOMMPARAM> keyCommParams;
    QList<arp::CFGSIGNMODEL> signModels;
    QList<arp::HISSIGNDATA> activeSigns;  // 仅在线未摘牌行（SIGNONLINE 非 0 且 OVERTIME 为空）
};

// 挂牌硬闭锁的判定结论。同设备多牌叠加时 blockingSigns 收齐全部起闭锁作用的标志牌。
struct SignBlockInfo {
    bool blocked = false;
    QList<arp::HISSIGNDATA> blockingSigns;
    QString reason;
};

// 装好索引的五防配置。只读（运行中可经 setSignModels / setActiveSigns 刷新挂牌快照），
// 一次装载多处共用（校验器、开票、执行、调度转发）。
class ARP_WF_EXPORT WfConfig {
public:
    WfConfig();
    explicit WfConfig(const WfTables &tables);

    void reset(const WfTables &tables);
    const WfTables &tables() const { return m_tables; }

    // 热刷新标志牌模板与当前在线挂牌（不重建规则和点表索引）。
    void setSignModels(const QList<arp::CFGSIGNMODEL> &models);
    void setActiveSigns(const QList<arp::HISSIGNDATA> &activeSigns);

    // 系统参数；没有行时返回各列为 0 的行。
    const arp::SYSINFOTABLE &sysInfo() const { return m_sysInfo; }
    bool hasSysParam() const { return m_hasSysParam; }
    const arp::CFGWFSYSPARAM &sysParam() const { return m_sysParam; }

    // 未预演通过的票能不能执行（CFGWFSYSPARAM.ISNEEDREHEARSEBEFOREEXE，见 wf_convention.h）。
    bool rehearsalRequired() const;
    // 开票后是否必须经过审核批准才能执行（CFGWFSYSPARAM.ISNEEDCHECKAFTERTICKET）。
    bool reviewRequired() const;

    // 按主键查找，找不到返回空指针。
    const arp::CFGSITE *findSite(qint64 SITEID) const;
    const arp::CFGBAY *findBay(qint64 BAYID) const;
    const arp::CFGEQUIP *findEquip(qint64 EQUIPID) const;
    const arp::RTDIGITAL *findDigital(qint64 YXSIGNALID) const;
    const arp::RTCONTROL *findControl(qint64 CTRLSIGNALID) const;
    const arp::CFGSIGNMODEL *findSignModel(qint64 SIGNID) const;
    // CFGWFRULEWARNINGTYPE 里 WARNINGCODE 等于 code 的第一行。
    const arp::CFGWFRULEWARNINGTYPE *findWarning(qint64 WARNINGCODE) const;
    // 设备编码锁（CFGWFEQUIPLOCK）：按 EQUIPID 与 OPERTYPE 匹配，找不到回退 EQUIPID 任意操作行。
    const arp::CFGWFEQUIPLOCK *findEquipLock(qint64 EQUIPID, qint64 OPERTYPE) const;
    // 锁类型标准（STDWFLOCKTYPE）：按 WFLOCKTYPEID 查找。
    const arp::STDWFLOCKTYPE *findLockType(qint64 WFLOCKTYPEID) const;
    // 电脑钥匙通讯参数（CFGWFKEYCOMMPARAM）：优先匹配 HOSTNAME（空串取 ID 最小行）。
    const arp::CFGWFKEYCOMMPARAM *findKeyCommParam(const QString &hostName = QString()) const;
    // 五防遥信对位映射表（WFSIGMAP，按 SEQNUM 升序）。
    QList<arp::WFSIGMAP> signalMaps() const;

    // 遥信所属设备：RTDIGITAL.EQUIPID；找不到遥信时为 0。
    qint64 equipOfDigital(qint64 YXSIGNALID) const;
    // 遥信对应的遥控：RTDIGITAL.LINKCTRLID 指向的遥控；没有时取该设备（RTCONTROL.EQUIPID）
    // 的第一个遥控。
    // 都没有时为 0。
    qint64 controlOfDigital(qint64 YXSIGNALID) const;

    // 设备、遥控或间隔所属间隔的五防闭锁遥信（CFGBAY.BAYWFLOCKYXID）；未配置（<= 0）返回 0。
    qint64 bayWfLockYxIdFor(qint64 EQUIPID, qint64 CTRLSIGNALID, qint64 BAYID = 0) const;

    // 作用于指定设备/间隔/厂站的全部在线挂牌（含提示牌与闭锁牌，按各牌模板 BANOBJECT 匹配）。
    QList<arp::HISSIGNDATA> activeSignsFor(qint64 EQUIPID, qint64 CTRLSIGNALID = 0,
                                           qint64 BAYID = 0, qint64 SITEID = 0) const;
    QList<arp::HISSIGNDATA> activeSignsForIn(qint64 EQUIPID, qint64 CTRLSIGNALID,
                                             const QList<arp::HISSIGNDATA> &signs,
                                             qint64 BAYID = 0, qint64 SITEID = 0) const;

    // 挂牌硬闭锁校验：汇总全部生效闭锁标志牌（支持同设备多牌叠加与设备/间隔/厂站三级作用范围）。
    SignBlockInfo checkSignBlock(qint64 EQUIPID, qint64 CTRLSIGNALID, qint64 OPERTYPE,
                                 qint64 BAYID = 0, qint64 SITEID = 0) const;
    SignBlockInfo checkSignBlockIn(qint64 EQUIPID, qint64 CTRLSIGNALID, qint64 OPERTYPE,
                                   const QList<arp::HISSIGNDATA> &signs,
                                   qint64 BAYID = 0, qint64 SITEID = 0) const;

    // 一次操作要校验的有效规则（取法见 wf_convention.h），按 RULEID 升序。
    QList<const arp::CFGWFRULE *> rulesFor(qint64 EQUIPID, qint64 CTRLSIGNALID,
                                           qint64 OPERTYPE) const;

private:
    WfTables m_tables;
    arp::SYSINFOTABLE m_sysInfo;
    arp::CFGWFSYSPARAM m_sysParam;
    bool m_hasSysParam;
    QHash<qint64, int> m_siteIndex;
    QHash<qint64, int> m_bayIndex;
    QHash<qint64, int> m_equipIndex;
    QHash<qint64, qint64> m_stateYxEquipIndex;
    QHash<qint64, int> m_digitalIndex;
    QHash<qint64, int> m_controlIndex;
    QHash<qint64, int> m_signModelIndex;
};

}  // namespace wf
}  // namespace arp

#endif
