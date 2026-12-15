#include "arp/wf/wf_config.h"

#include "arp/wf/wf_convention.h"

#include <QCoreApplication>
#include <QSet>
#include <QStringList>

#include <algorithm>

namespace arp {
namespace wf {

namespace {

template <typename Row, typename KeyOf>
void buildIndex(const QList<Row> &rows, KeyOf keyOf, QHash<qint64, int> *index) {
    index->clear();
    for (int i = 0; i < rows.size(); ++i) {
        const qint64 key = keyOf(rows.at(i));
        if (!index->contains(key)) {
            index->insert(key, i);
        }
    }
}

// ID 最小的一行的下标；没有行时为 -1。
template <typename Row>
int firstById(const QList<Row> &rows) {
    int best = -1;
    for (int i = 0; i < rows.size(); ++i) {
        if (best < 0 || rows.at(i).ID < rows.at(best).ID) {
            best = i;
        }
    }
    return best;
}

bool signRowActive(const arp::HISSIGNDATA &row) {
    return row.SIGNONLINE != 0 && !row.OVERTIME.isValid();
}

}  // namespace

WfConfig::WfConfig() : m_hasSysParam(false) {}

WfConfig::WfConfig(const WfTables &tables) : m_hasSysParam(false) { reset(tables); }

void WfConfig::reset(const WfTables &tables) {
    m_tables = tables;
    m_sysInfo = m_tables.sysInfo.isEmpty() ? arp::SYSINFOTABLE() : m_tables.sysInfo.first();
    const int param = firstById(m_tables.sysParams);
    m_hasSysParam = param >= 0;
    m_sysParam = m_hasSysParam ? m_tables.sysParams.at(param) : arp::CFGWFSYSPARAM();
    buildIndex(
        m_tables.sites, [](const arp::CFGSITE &row) { return row.SITEID; }, &m_siteIndex);
    buildIndex(
        m_tables.bays, [](const arp::CFGBAY &row) { return row.BAYID; }, &m_bayIndex);
    buildIndex(
        m_tables.equips, [](const arp::CFGEQUIP &row) { return row.EQUIPID; }, &m_equipIndex);
    m_stateYxEquipIndex.clear();
    for (int i = 0; i < m_tables.equips.size(); ++i) {
        const arp::CFGEQUIP &eq = m_tables.equips.at(i);
        if (eq.STATEYXID > 0 && eq.EQUIPID > 0 && !m_stateYxEquipIndex.contains(eq.STATEYXID)) {
            m_stateYxEquipIndex.insert(eq.STATEYXID, eq.EQUIPID);
        }
    }
    buildIndex(
        m_tables.digitals, [](const arp::RTDIGITAL &row) { return row.YXSIGNALID; },
        &m_digitalIndex);
    buildIndex(
        m_tables.controls, [](const arp::RTCONTROL &row) { return row.CTRLSIGNALID; },
        &m_controlIndex);
    buildIndex(
        m_tables.signModels, [](const arp::CFGSIGNMODEL &row) { return row.SIGNID; },
        &m_signModelIndex);
}

void WfConfig::setSignModels(const QList<arp::CFGSIGNMODEL> &models) {
    m_tables.signModels = models;
    buildIndex(
        m_tables.signModels, [](const arp::CFGSIGNMODEL &row) { return row.SIGNID; },
        &m_signModelIndex);
}

void WfConfig::setActiveSigns(const QList<arp::HISSIGNDATA> &activeSigns) {
    m_tables.activeSigns = activeSigns;
}

bool WfConfig::rehearsalRequired() const {
    if (!m_hasSysParam) {
        return kRehearsalRequiredWithoutParam;
    }
    return m_sysParam.ISNEEDREHEARSEBEFOREEXE != 0;
}

bool WfConfig::reviewRequired() const {
    if (!m_hasSysParam) {
        return false;
    }
    return m_sysParam.ISNEEDCHECKAFTERTICKET != 0;
}

const arp::CFGSITE *WfConfig::findSite(qint64 SITEID) const {
    const auto it = m_siteIndex.constFind(SITEID);
    return it == m_siteIndex.constEnd() ? nullptr : &m_tables.sites.at(it.value());
}

const arp::CFGBAY *WfConfig::findBay(qint64 BAYID) const {
    const auto it = m_bayIndex.constFind(BAYID);
    return it == m_bayIndex.constEnd() ? nullptr : &m_tables.bays.at(it.value());
}

const arp::CFGEQUIP *WfConfig::findEquip(qint64 EQUIPID) const {
    const auto it = m_equipIndex.constFind(EQUIPID);
    return it == m_equipIndex.constEnd() ? nullptr : &m_tables.equips.at(it.value());
}

const arp::RTDIGITAL *WfConfig::findDigital(qint64 YXSIGNALID) const {
    const auto it = m_digitalIndex.constFind(YXSIGNALID);
    return it == m_digitalIndex.constEnd() ? nullptr : &m_tables.digitals.at(it.value());
}

const arp::RTCONTROL *WfConfig::findControl(qint64 CTRLSIGNALID) const {
    const auto it = m_controlIndex.constFind(CTRLSIGNALID);
    return it == m_controlIndex.constEnd() ? nullptr : &m_tables.controls.at(it.value());
}

const arp::CFGSIGNMODEL *WfConfig::findSignModel(qint64 SIGNID) const {
    const auto it = m_signModelIndex.constFind(SIGNID);
    return it == m_signModelIndex.constEnd() ? nullptr : &m_tables.signModels.at(it.value());
}

const arp::CFGWFRULEWARNINGTYPE *WfConfig::findWarning(qint64 WARNINGCODE) const {
    for (const arp::CFGWFRULEWARNINGTYPE &row : m_tables.warningTypes) {
        if (row.WARNINGCODE == WARNINGCODE) {
            return &row;
        }
    }
    return nullptr;
}

const arp::CFGWFEQUIPLOCK *WfConfig::findEquipLock(qint64 EQUIPID, qint64 OPERTYPE) const {
    const arp::CFGWFEQUIPLOCK *fallback = nullptr;
    for (const arp::CFGWFEQUIPLOCK &row : m_tables.equipLocks) {
        if (row.EQUIPID != EQUIPID) {
            continue;
        }
        if (row.OPERTYPE == OPERTYPE) {
            return &row;
        }
        if (fallback == nullptr) {
            fallback = &row;
        }
    }
    return fallback;
}

const arp::STDWFLOCKTYPE *WfConfig::findLockType(qint64 WFLOCKTYPEID) const {
    for (const arp::STDWFLOCKTYPE &row : m_tables.lockTypes) {
        if (row.WFLOCKTYPEID == WFLOCKTYPEID) {
            return &row;
        }
    }
    return nullptr;
}

const arp::CFGWFKEYCOMMPARAM *WfConfig::findKeyCommParam(const QString &hostName) const {
    const QString wanted = hostName.trimmed();
    if (!wanted.isEmpty()) {
        for (const arp::CFGWFKEYCOMMPARAM &row : m_tables.keyCommParams) {
            if (row.HOSTNAME.trimmed().compare(wanted, Qt::CaseInsensitive) == 0) {
                return &row;
            }
        }
    }
    const int idx = firstById(m_tables.keyCommParams);
    return idx >= 0 ? &m_tables.keyCommParams.at(idx) : nullptr;
}

QList<arp::WFSIGMAP> WfConfig::signalMaps() const {
    QList<arp::WFSIGMAP> out = m_tables.sigMaps;
    std::stable_sort(out.begin(), out.end(), [](const arp::WFSIGMAP &a, const arp::WFSIGMAP &b) {
        if (a.SEQNUM != b.SEQNUM) {
            return a.SEQNUM < b.SEQNUM;
        }
        return a.WFKEY < b.WFKEY;
    });
    return out;
}

qint64 WfConfig::equipOfDigital(qint64 YXSIGNALID) const {
    if (YXSIGNALID < 0) {
        return findEquip(-YXSIGNALID) != nullptr ? -YXSIGNALID : 0;
    }
    const arp::RTDIGITAL *digital = findDigital(YXSIGNALID);
    if (digital != nullptr && digital->EQUIPID > 0) {
        return digital->EQUIPID;
    }
    if (YXSIGNALID > 0) {
        const auto it = m_stateYxEquipIndex.constFind(YXSIGNALID);
        if (it != m_stateYxEquipIndex.constEnd()) {
            return it.value();
        }
    }
    return 0;
}

qint64 WfConfig::controlOfDigital(qint64 YXSIGNALID) const {
    const arp::RTDIGITAL *digital = findDigital(YXSIGNALID);
    if (digital == nullptr) {
        return 0;
    }
    if (digital->LINKCTRLID > 0 && findControl(digital->LINKCTRLID) != nullptr) {
        return digital->LINKCTRLID;
    }
    if (digital->EQUIPID <= 0) {
        return 0;
    }
    for (const arp::RTCONTROL &control : m_tables.controls) {
        if (control.EQUIPID == digital->EQUIPID) {
            return control.CTRLSIGNALID;
        }
    }
    return 0;
}

qint64 WfConfig::bayWfLockYxIdFor(qint64 EQUIPID, qint64 CTRLSIGNALID, qint64 BAYID) const {
    qint64 bayId = BAYID;
    if (CTRLSIGNALID > 0) {
        const arp::RTCONTROL *control = findControl(CTRLSIGNALID);
        if (control != nullptr) {
            if (bayId <= 0 && control->BAYID > 0) {
                bayId = control->BAYID;
            }
            if (EQUIPID <= 0 && control->EQUIPID > 0) {
                EQUIPID = control->EQUIPID;
            }
        }
    }
    if (bayId <= 0 && EQUIPID > 0) {
        const arp::CFGEQUIP *equip = findEquip(EQUIPID);
        if (equip != nullptr && equip->BAYID > 0) {
            bayId = equip->BAYID;
        }
    }
    if (bayId <= 0) {
        return 0;
    }
    const arp::CFGBAY *bay = findBay(bayId);
    return (bay != nullptr && bay->BAYWFLOCKYXID > 0) ? bay->BAYWFLOCKYXID : 0;
}

QList<arp::HISSIGNDATA> WfConfig::activeSignsFor(qint64 EQUIPID, qint64 CTRLSIGNALID,
                                                 qint64 BAYID, qint64 SITEID) const {
    return activeSignsForIn(EQUIPID, CTRLSIGNALID, m_tables.activeSigns, BAYID, SITEID);
}

QList<arp::HISSIGNDATA> WfConfig::activeSignsForIn(qint64 EQUIPID, qint64 CTRLSIGNALID,
                                                   const QList<arp::HISSIGNDATA> &signs,
                                                   qint64 BAYID, qint64 SITEID) const {
    QList<arp::HISSIGNDATA> out;
    if (signs.isEmpty()) {
        return out;
    }
    qint64 targetEquipId = EQUIPID;
    qint64 targetBayId = BAYID;
    qint64 targetSiteId = SITEID;
    if (CTRLSIGNALID > 0) {
        const arp::RTCONTROL *control = findControl(CTRLSIGNALID);
        if (control != nullptr) {
            if (targetEquipId <= 0 && control->EQUIPID > 0) {
                targetEquipId = control->EQUIPID;
            }
            if (targetBayId <= 0 && control->BAYID > 0) {
                targetBayId = control->BAYID;
            }
            if (targetSiteId <= 0 && control->SITEID > 0) {
                targetSiteId = control->SITEID;
            }
        }
    }
    if (targetEquipId > 0 && targetBayId <= 0) {
        const arp::CFGEQUIP *equip = findEquip(targetEquipId);
        if (equip != nullptr && equip->BAYID > 0) {
            targetBayId = equip->BAYID;
        }
    }
    if (targetBayId > 0 && targetSiteId <= 0) {
        const arp::CFGBAY *bay = findBay(targetBayId);
        if (bay != nullptr && bay->SITEID > 0) {
            targetSiteId = bay->SITEID;
        }
    }
    if (targetEquipId <= 0 && targetBayId <= 0 && targetSiteId <= 0) {
        return out;
    }

    for (const arp::HISSIGNDATA &sign : signs) {
        if (!signRowActive(sign) || sign.EQUIPID <= 0) {
            continue;
        }
        const arp::CFGSIGNMODEL *model = findSignModel(sign.MODELID);
        const qint64 scope = model == nullptr ? kSignBanObjectEquip : model->BANOBJECT;
        bool matches = false;
        if (scope == kSignBanObjectSite) {
            if (targetSiteId > 0) {
                const arp::CFGEQUIP *signEquip = findEquip(sign.EQUIPID);
                const arp::CFGBAY *signBay =
                    signEquip != nullptr ? findBay(signEquip->BAYID) : nullptr;
                matches = (signBay != nullptr && signBay->SITEID == targetSiteId);
            }
            if (!matches && targetEquipId > 0) {
                matches = (sign.EQUIPID == targetEquipId);
            }
        } else if (scope == kSignBanObjectBay) {
            if (targetBayId > 0) {
                const arp::CFGEQUIP *signEquip = findEquip(sign.EQUIPID);
                matches = (signEquip != nullptr && signEquip->BAYID == targetBayId);
            }
            if (!matches && targetEquipId > 0) {
                matches = (sign.EQUIPID == targetEquipId);
            }
        } else {
            matches = (targetEquipId > 0 && sign.EQUIPID == targetEquipId);
        }
        if (matches) {
            out.append(sign);
        }
    }
    return out;
}

SignBlockInfo WfConfig::checkSignBlock(qint64 EQUIPID, qint64 CTRLSIGNALID, qint64 OPERTYPE,
                                       qint64 BAYID, qint64 SITEID) const {
    return checkSignBlockIn(EQUIPID, CTRLSIGNALID, OPERTYPE, m_tables.activeSigns, BAYID, SITEID);
}

SignBlockInfo WfConfig::checkSignBlockIn(qint64 EQUIPID, qint64 CTRLSIGNALID, qint64 OPERTYPE,
                                         const QList<arp::HISSIGNDATA> &activeSigns,
                                         qint64 BAYID, qint64 SITEID) const {
    SignBlockInfo info;
    const QList<arp::HISSIGNDATA> signs =
        activeSignsForIn(EQUIPID, CTRLSIGNALID, activeSigns, BAYID, SITEID);
    if (signs.isEmpty()) {
        return info;
    }
    QStringList descriptions;
    for (const arp::HISSIGNDATA &sign : signs) {
        const arp::CFGSIGNMODEL *model = findSignModel(sign.MODELID);
        bool bans = false;
        QString label;
        if (model == nullptr) {
            // 模板缺失时按从严原则闭锁，绝不静默放行在线标志牌。
            bans = true;
            label = QCoreApplication::translate("arp::wf::WfConfig", "未知标志牌模板 %1")
                        .arg(sign.MODELID);
        } else {
            bans = signBansOperation(model->BANTYPE, OPERTYPE);
            if (bans) {
                const QString name = model->SIGNNAME.trimmed().isEmpty()
                                         ? signBanText(model->BANTYPE)
                                         : model->SIGNNAME.trimmed();
                label = name;
            }
        }
        if (!bans) {
            continue;
        }
        info.blockingSigns.append(sign);
        const QString person = sign.CREATEPERSON.trimmed();
        if (!person.isEmpty()) {
            descriptions.append(
                QCoreApplication::translate("arp::wf::WfConfig", "%1（挂牌人：%2）")
                    .arg(label, person));
        } else {
            descriptions.append(label);
        }
    }
    if (info.blockingSigns.isEmpty()) {
        return info;
    }
    info.blocked = true;
    const QString actionBan = OPERTYPE == kOperTypeClose
                                  ? QCoreApplication::translate("arp::wf::WfConfig", "禁止合闸")
                              : OPERTYPE == kOperTypeOpen
                                  ? QCoreApplication::translate("arp::wf::WfConfig", "禁止分闸")
                                  : QCoreApplication::translate("arp::wf::WfConfig", "禁止操作");
    if (info.blockingSigns.size() == 1) {
        info.reason = QCoreApplication::translate("arp::wf::WfConfig", "设备已挂牌%1：%2")
                          .arg(actionBan, descriptions.first());
    } else {
        info.reason = QCoreApplication::translate("arp::wf::WfConfig", "设备已挂 %1 块闭锁牌%2：%3")
                          .arg(info.blockingSigns.size())
                          .arg(actionBan, descriptions.join(QStringLiteral("、")));
    }
    return info;
}

QList<const arp::CFGWFRULE *> WfConfig::rulesFor(qint64 EQUIPID, qint64 CTRLSIGNALID,
                                                 qint64 OPERTYPE) const {
    qint64 linkedRule = -1;
    const arp::RTCONTROL *control = findControl(CTRLSIGNALID);
    if (control != nullptr) {
        if (OPERTYPE == kOperTypeClose) {
            linkedRule = control->CLOSERULEID;
        } else if (OPERTYPE == kOperTypeOpen) {
            linkedRule = control->TRIPRULEID;
        }
    }
    const arp::CFGEQUIP *equip = findEquip(EQUIPID);
    const QString sn = equip == nullptr ? QString() : equip->WFEQUIPSN.trimmed();
    const qint64 ruleType = ruleTypeOf(OPERTYPE);

    QList<const arp::CFGWFRULE *> out;
    QSet<qint64> seen;
    for (const arp::CFGWFRULE &rule : m_tables.rules) {
        if (!ruleValid(rule.VALID) || seen.contains(rule.ID)) {
            continue;
        }
        const bool byControl = linkedRule > 0 && rule.RULEID == linkedRule;
        const bool byEquip =
            !sn.isEmpty() && rule.WFEQUIPSN.trimmed() == sn && rule.RULETYPE == ruleType;
        if (byControl || byEquip) {
            seen.insert(rule.ID);
            out.append(&rule);
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const arp::CFGWFRULE *a, const arp::CFGWFRULE *b) {
        return a->RULEID < b->RULEID;
    });
    return out;
}

}  // namespace wf
}  // namespace arp
