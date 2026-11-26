#include "arp/wf/wf_config.h"

#include "arp/wf/wf_convention.h"

#include <QSet>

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
        m_tables.equips, [](const arp::CFGEQUIP &row) { return row.EQUIPID; }, &m_equipIndex);
    buildIndex(
        m_tables.digitals, [](const arp::RTDIGITAL &row) { return row.YXSIGNALID; },
        &m_digitalIndex);
    buildIndex(
        m_tables.controls, [](const arp::RTCONTROL &row) { return row.CTRLSIGNALID; },
        &m_controlIndex);
}

bool WfConfig::rehearsalRequired() const {
    if (!m_hasSysParam) {
        return kRehearsalRequiredWithoutParam;
    }
    return m_sysParam.ISNEEDREHEARSEBEFOREEXE != 0;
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

const arp::CFGWFRULEWARNINGTYPE *WfConfig::findWarning(qint64 WARNINGCODE) const {
    for (const arp::CFGWFRULEWARNINGTYPE &row : m_tables.warningTypes) {
        if (row.WARNINGCODE == WARNINGCODE) {
            return &row;
        }
    }
    return nullptr;
}

qint64 WfConfig::equipOfDigital(qint64 YXSIGNALID) const {
    const arp::RTDIGITAL *digital = findDigital(YXSIGNALID);
    return digital == nullptr ? 0 : digital->EQUIPID;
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
