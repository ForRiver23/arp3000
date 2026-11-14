#include "arp/wf/ticket_builder.h"

#include "arp/wf/wf_config.h"
#include "arp/wf/wf_convention.h"

#include <QRegularExpression>

namespace arp {
namespace wf {

namespace {

QStringList splitInserts(const QString &text) {
    QStringList out;
    for (const QString &part : text.split(QRegularExpression(QStringLiteral("[;；]")))) {
        const QString trimmed = part.trimmed();
        if (!trimmed.isEmpty()) {
            out.append(trimmed);
        }
    }
    return out;
}

}  // namespace

TicketBuilder::TicketBuilder(const WfConfig *config) : m_config(config) {}

const arp::CFGWFDEFAULTOPERTERM *TicketBuilder::defaultTermOf(qint64 EQUIPID,
                                                              qint64 OPERTYPE) const {
    const arp::CFGEQUIP *equip = m_config->findEquip(EQUIPID);
    if (equip == nullptr) {
        return nullptr;
    }
    // 同类型、同操作的几行里，电压等级对得上的优先，其次是没填电压等级的。
    const arp::CFGWFDEFAULTOPERTERM *fallback = nullptr;
    for (const arp::CFGWFDEFAULTOPERTERM &term : m_config->tables().defaultTerms) {
        if (term.EQUIPTYPEID != equip->EQUIPTYPE || term.OPERTYPE != OPERTYPE) {
            continue;
        }
        if (term.VOLTAGEID != 0 && term.VOLTAGEID == equip->VOLTID) {
            return &term;
        }
        if (fallback == nullptr || (fallback->VOLTAGEID != 0 && term.VOLTAGEID == 0)) {
            fallback = &term;
        }
    }
    return fallback;
}

QString TicketBuilder::termOf(qint64 EQUIPID, qint64 OPERTYPE) const {
    const arp::CFGEQUIP *equip = m_config->findEquip(EQUIPID);
    const QString name = equip == nullptr ? QString() : equip->EQUIPNAME.trimmed();
    const arp::CFGWFDEFAULTOPERTERM *term = defaultTermOf(EQUIPID, OPERTYPE);
    QString text;
    if (term != nullptr) {
        for (const arp::CFGWFEQUIPOPERTERM &own : m_config->tables().equipTerms) {
            if (own.EQUIPID == EQUIPID && own.OPERTERMID == term->OPERTERMID &&
                !own.EQUIPOPERTERM.trimmed().isEmpty()) {
                text = own.EQUIPOPERTERM.trimmed();
                break;
            }
        }
        if (text.isEmpty() && !term->OPERTERM.trimmed().isEmpty()) {
            text = term->OPERTERM.trimmed();
        }
        if (text.isEmpty() && !term->OPERATEDESC.trimmed().isEmpty()) {
            text = term->OPERATEDESC.trimmed() + name;
        }
    }
    if (text.isEmpty()) {
        text = OPERTYPE == kOperTypeClose ? tr("合上%1").arg(name) : tr("拉开%1").arg(name);
    }
    text.replace(QString::fromLatin1(kTermEquipNameToken), name);
    return fitUtf8(text, kOperTermBytes);
}

const arp::CFGWFLINKDEFINE *TicketBuilder::linkOf(qint64 EQUIPID, qint64 OPERTYPE) const {
    const arp::CFGWFDEFAULTOPERTERM *term = defaultTermOf(EQUIPID, OPERTYPE);
    if (term == nullptr) {
        return nullptr;
    }
    for (const arp::CFGWFLINKDEFINE &link : m_config->tables().linkDefines) {
        if (link.EQUIPID == EQUIPID && link.OPERTERMID == term->OPERTERMID) {
            return &link;
        }
    }
    return nullptr;
}

QStringList TicketBuilder::insertsBefore(qint64 EQUIPID, qint64 OPERTYPE) const {
    const arp::CFGWFLINKDEFINE *link = linkOf(EQUIPID, OPERTYPE);
    return link == nullptr ? QStringList() : splitInserts(link->OPERINSERTBEFORE);
}

QStringList TicketBuilder::insertsAfter(qint64 EQUIPID, qint64 OPERTYPE) const {
    const arp::CFGWFLINKDEFINE *link = linkOf(EQUIPID, OPERTYPE);
    return link == nullptr ? QStringList() : splitInserts(link->OPERINSERTAFTER);
}

void TicketBuilder::appendItem(qint64 EXECUTETYPE, const QString &OPERTERM, qint64 YXID,
                               qint64 OPERTYPE, QList<arp::WFTICKETITEM> *items) const {
    arp::WFTICKETITEM item;
    item.ITEMINDEX = items->size() + 1;
    item.OPERTERM = fitUtf8(OPERTERM, kOperTermBytes);
    item.YXID = YXID;
    item.OPERTYPE = OPERTYPE;
    item.EXECUTETYPE = EXECUTETYPE;
    item.OPERRESULT = kItemResultNone;
    items->append(item);
}

bool TicketBuilder::appendOperation(qint64 EQUIPID, qint64 OPERTYPE,
                                    QList<arp::WFTICKETITEM> *items, QString *error) const {
    const arp::CFGEQUIP *equip = m_config->findEquip(EQUIPID);
    if (equip == nullptr) {
        *error = tr("找不到该设备");
        return false;
    }
    for (const QString &text : insertsBefore(EQUIPID, OPERTYPE)) {
        appendItem(kExecuteTypeManual, text, 0, kOperTypeOpen, items);
    }
    const qint64 yx = equip->STATEYXID > 0 ? equip->STATEYXID : 0;
    const bool controllable = yx > 0 && m_config->controlOfDigital(yx) != 0;
    appendItem(controllable ? kExecuteTypeControl : kExecuteTypeManual, termOf(EQUIPID, OPERTYPE),
               yx, OPERTYPE, items);
    for (const QString &text : insertsAfter(EQUIPID, OPERTYPE)) {
        appendItem(kExecuteTypeManual, text, 0, kOperTypeOpen, items);
    }
    return true;
}

void renumberItems(QList<arp::WFTICKETITEM> *items) {
    for (int i = 0; i < items->size(); ++i) {
        (*items)[i].ITEMINDEX = i + 1;
    }
}

}  // namespace wf
}  // namespace arp
