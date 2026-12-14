#include "arp/wf/wf_config_loader.h"

#include "sql_support.h"

#include "arp/wf/sign_store.h"

#include "arp/config/config_loader.h"
#include "arp/db/database.h"

#include <QList>

namespace arp {
namespace wf {

namespace {

template <typename Row>
QList<Row> rowsOf(const QList<config::ConfigRow<Row>> &rows) {
    QList<Row> out;
    for (const config::ConfigRow<Row> &row : rows) {
        out.append(row.row);
    }
    return out;
}

// 读一张表：select 是列清单，fill 按列序装一行。
template <typename Row, typename Fill>
bool loadTable(db::Database &db, const QString &table, const QString &select, Fill fill,
               QList<Row> *out, QString *error) {
    QList<DbRow> rows;
    const QString statement = QStringLiteral("SELECT %1 FROM %2").arg(select, table);
    if (!db.queryRows(statement, QList<DbParam>(), &rows, error)) {
        *error = QStringLiteral("%1: %2").arg(table, *error);
        return false;
    }
    out->clear();
    for (const DbRow &row : rows) {
        sql::Cells cells(row);
        Row value;
        fill(cells, &value);
        out->append(value);
    }
    return true;
}

bool loadSysParams(db::Database &db, QList<arp::CFGWFSYSPARAM> *out, QString *error) {
    const QString select = QStringLiteral(
        "ID, ISWFFORCEDINTO, ISHAVEMONITORMODE, WFINITIALSTATE, ISNEEDINPUTTICKETINFO, "
        "ISUSEDXKMANAGE, ISPICINTEGRATIVE, WFLAYER, MONITORLAYER, INFOONENTERTICKET, "
        "INFOONENDTICKET, ISSENDTIPINFO, ISUSEALARMVOICE, VOICETYPE, ISNEEDREHEARSEBEFOREEXE, "
        "ISNEEDCHECKAFTERTICKET, TICKETNAMEPATTERN, ISTIPINFOAUTOCOFIRM, ISPOPUPCOFIRMDLG");
    return loadTable(
        db, QStringLiteral("CFGWFSYSPARAM"), select,
        [](sql::Cells &c, arp::CFGWFSYSPARAM *r) {
            r->ID = c.integer();
            r->ISWFFORCEDINTO = c.integer();
            r->ISHAVEMONITORMODE = c.integer();
            r->WFINITIALSTATE = c.integer();
            r->ISNEEDINPUTTICKETINFO = c.integer();
            r->ISUSEDXKMANAGE = c.integer();
            r->ISPICINTEGRATIVE = c.integer();
            r->WFLAYER = c.integer();
            r->MONITORLAYER = c.integer();
            r->INFOONENTERTICKET = c.text();
            r->INFOONENDTICKET = c.text();
            r->ISSENDTIPINFO = c.integer();
            r->ISUSEALARMVOICE = c.integer();
            r->VOICETYPE = c.integer();
            r->ISNEEDREHEARSEBEFOREEXE = c.integer();
            r->ISNEEDCHECKAFTERTICKET = c.integer();
            r->TICKETNAMEPATTERN = c.text();
            r->ISTIPINFOAUTOCOFIRM = c.integer();
            r->ISPOPUPCOFIRMDLG = c.integer();
        },
        out, error);
}

bool loadRules(db::Database &db, QList<arp::CFGWFRULE> *out, QString *error) {
    const QString select = QStringLiteral(
                               "ID, RULEID, SITEID, WFEQUIPSN, RULETYPE, WFEXP, "
                               "WFRULEMIDCODEFILEID, VALID, %1")
                               .arg(sql::dateColumn(db, "LASTMODIFYTIME"));
    return loadTable(
        db, QStringLiteral("CFGWFRULE"), select,
        [](sql::Cells &c, arp::CFGWFRULE *r) {
            r->ID = c.integer();
            r->RULEID = c.integer();
            r->SITEID = c.integer();
            r->WFEQUIPSN = c.text();
            r->RULETYPE = c.integer();
            r->WFEXP = c.text();
            r->WFRULEMIDCODEFILEID = c.integer();
            r->VALID = c.integer();
            r->LASTMODIFYTIME = c.date();
        },
        out, error);
}

bool loadWarningTypes(db::Database &db, QList<arp::CFGWFRULEWARNINGTYPE> *out, QString *error) {
    return loadTable(
        db, QStringLiteral("CFGWFRULEWARNINGTYPE"),
        QStringLiteral("ID, WARNINGTYPEID, WARNINGCODE, WARNINGINFO"),
        [](sql::Cells &c, arp::CFGWFRULEWARNINGTYPE *r) {
            r->ID = c.integer();
            r->WARNINGTYPEID = c.integer();
            r->WARNINGCODE = c.integer();
            r->WARNINGINFO = c.text();
        },
        out, error);
}

bool loadDefaultTerms(db::Database &db, QList<arp::CFGWFDEFAULTOPERTERM> *out, QString *error) {
    const QString select = QStringLiteral(
        "ID, OPERTERMID, EQUIPTYPEID, OPERTYPE, SITEID, VOLTAGEID, OPERTERMTYPE, "
        "STATUSBEFOREOPER, STATUSAFTEROPER, STATUSDESCBEFOREOPER, STATUSDESCAFTEROPER, "
        "OPERATEDESC, OPERTERM, INFOBEFOREOPER, INFOAFTEROPER, SELECTINFOBEFOREANDAFTEROPER, "
        "OTHERTIPINFO");
    return loadTable(
        db, QStringLiteral("CFGWFDEFAULTOPERTERM"), select,
        [](sql::Cells &c, arp::CFGWFDEFAULTOPERTERM *r) {
            r->ID = c.integer();
            r->OPERTERMID = c.integer();
            r->EQUIPTYPEID = c.integer();
            r->OPERTYPE = c.integer();
            r->SITEID = c.integer();
            r->VOLTAGEID = c.integer();
            r->OPERTERMTYPE = c.integer();
            r->STATUSBEFOREOPER = c.integer();
            r->STATUSAFTEROPER = c.integer();
            r->STATUSDESCBEFOREOPER = c.text();
            r->STATUSDESCAFTEROPER = c.text();
            r->OPERATEDESC = c.text();
            r->OPERTERM = c.text();
            r->INFOBEFOREOPER = c.text();
            r->INFOAFTEROPER = c.text();
            r->SELECTINFOBEFOREANDAFTEROPER = c.text();
            r->OTHERTIPINFO = c.text();
        },
        out, error);
}

bool loadEquipTerms(db::Database &db, QList<arp::CFGWFEQUIPOPERTERM> *out, QString *error) {
    const QString select = QStringLiteral(
        "ID, EQUIPOPERTERMID, EQUIPID, OPERTERMID, EQUIPOPERTERM, INFOBEFOREOPER, "
        "INFOAFTEROPER, SELECTINFOBEFOREANDAFTEROPER, OTHERTIPINFO");
    return loadTable(
        db, QStringLiteral("CFGWFEQUIPOPERTERM"), select,
        [](sql::Cells &c, arp::CFGWFEQUIPOPERTERM *r) {
            r->ID = c.integer();
            r->EQUIPOPERTERMID = c.integer();
            r->EQUIPID = c.integer();
            r->OPERTERMID = c.integer();
            r->EQUIPOPERTERM = c.text();
            r->INFOBEFOREOPER = c.text();
            r->INFOAFTEROPER = c.text();
            r->SELECTINFOBEFOREANDAFTEROPER = c.text();
            r->OTHERTIPINFO = c.text();
        },
        out, error);
}

bool loadLinkDefines(db::Database &db, QList<arp::CFGWFLINKDEFINE> *out, QString *error) {
    return loadTable(
        db, QStringLiteral("CFGWFLINKDEFINE"),
        QStringLiteral("ID, EQUIPID, OPERTERMID, OPERINSERTBEFORE, OPERINSERTAFTER"),
        [](sql::Cells &c, arp::CFGWFLINKDEFINE *r) {
            r->ID = c.integer();
            r->EQUIPID = c.integer();
            r->OPERTERMID = c.integer();
            r->OPERINSERTBEFORE = c.text();
            r->OPERINSERTAFTER = c.text();
        },
        out, error);
}

bool loadTicketTemplates(db::Database &db, QList<arp::CFGWFTICKETTEMPLATEPARA> *out,
                         QString *error) {
    const QString select = QStringLiteral(
        "ID, TICKETNO, TICKETNOLENGTH, PREFIXOFTICKETNO, TICKETNOGROWMODE, TASKNAMESHOW, "
        "UPFOLLOWPROP, UPFOLLOWDESC, DOWNFOLLOWPROP, DOWNFOLLOWDESC, TICKETPRINTFILEID");
    return loadTable(
        db, QStringLiteral("CFGWFTICKETTEMPLATEPARA"), select,
        [](sql::Cells &c, arp::CFGWFTICKETTEMPLATEPARA *r) {
            r->ID = c.integer();
            r->TICKETNO = c.integer();
            r->TICKETNOLENGTH = c.integer();
            r->PREFIXOFTICKETNO = c.text();
            r->TICKETNOGROWMODE = c.integer();
            r->TASKNAMESHOW = c.integer();
            r->UPFOLLOWPROP = c.integer();
            r->UPFOLLOWDESC = c.text();
            r->DOWNFOLLOWPROP = c.integer();
            r->DOWNFOLLOWDESC = c.text();
            r->TICKETPRINTFILEID = c.integer();
        },
        out, error);
}

bool loadHosts(db::Database &db, QList<arp::WFHOSTCFG> *out, QString *error) {
    const QString select = QStringLiteral(
        "ISWFHOSTEXIST, PROTOCOLTYPE, COMMTYPE, COMNO, BAUDRATE, DATABITS, STOPBITS, PARITY, "
        "IP_A, IP_B, LOCALPORT, WFHOSTPORT, RELATEDWFUNITID, ID, COMNAME");
    return loadTable(
        db, QStringLiteral("WFHOSTCFG"), select,
        [](sql::Cells &c, arp::WFHOSTCFG *r) {
            r->ISWFHOSTEXIST = c.integer();
            r->PROTOCOLTYPE = c.integer();
            r->COMMTYPE = c.integer();
            r->COMNO = c.integer();
            r->BAUDRATE = c.integer();
            r->DATABITS = c.integer();
            r->STOPBITS = c.integer();
            r->PARITY = c.integer();
            r->IP_A = c.text();
            r->IP_B = c.text();
            r->LOCALPORT = c.integer();
            r->WFHOSTPORT = c.integer();
            r->RELATEDWFUNITID = c.integer();
            r->ID = c.integer();
            r->COMNAME = c.text();
        },
        out, error);
}

bool loadSigMaps(db::Database &db, QList<arp::WFSIGMAP> *out, QString *error) {
    return loadTable(
        db, QStringLiteral("WFSIGMAP"),
        QStringLiteral("WFKEY, SEQNUM, UNITID, CHANNELID, MMSVARNAME, POINTTYPE, UNITLOGICID"),
        [](sql::Cells &c, arp::WFSIGMAP *r) {
            r->WFKEY = c.integer();
            r->SEQNUM = c.integer();
            r->UNITID = c.integer();
            r->CHANNELID = c.integer();
            r->MMSVARNAME = c.text();
            r->POINTTYPE = c.integer();
            r->UNITLOGICID = c.integer();
        },
        out, error);
}

bool loadEquipLocks(db::Database &db, QList<arp::CFGWFEQUIPLOCK> *out, QString *error) {
    const QString select = QStringLiteral(
        "ID, EQUIPLOCKID, EQUIPID, OPERTYPE, WFLOCKTYPEID, LOCKCODE, LOCKYKID, RFIDCODE, "
        "REPEATOPERCONTROLTIMES, TAGINFO");
    return loadTable(
        db, QStringLiteral("CFGWFEQUIPLOCK"), select,
        [](sql::Cells &c, arp::CFGWFEQUIPLOCK *r) {
            r->ID = c.integer();
            r->EQUIPLOCKID = c.integer();
            r->EQUIPID = c.integer();
            r->OPERTYPE = c.integer();
            r->WFLOCKTYPEID = c.integer();
            r->LOCKCODE = c.integer();
            r->LOCKYKID = c.integer();
            r->RFIDCODE = c.text();
            r->REPEATOPERCONTROLTIMES = c.integer();
            r->TAGINFO = c.text();
        },
        out, error);
}

bool loadLockTypes(db::Database &db, QList<arp::STDWFLOCKTYPE> *out, QString *error) {
    return loadTable(
        db, QStringLiteral("STDWFLOCKTYPE"),
        QStringLiteral("ID, WFLOCKTYPEID, WFLOCKTYPENAME, SHORTOFLOCKTYPE, WFLOCKTYPEVALUE, TAGINFO"),
        [](sql::Cells &c, arp::STDWFLOCKTYPE *r) {
            r->ID = c.integer();
            r->WFLOCKTYPEID = c.integer();
            r->WFLOCKTYPENAME = c.text();
            r->SHORTOFLOCKTYPE = c.text();
            r->WFLOCKTYPEVALUE = c.integer();
            r->TAGINFO = c.text();
        },
        out, error);
}

bool loadKeyCommParams(db::Database &db, QList<arp::CFGWFKEYCOMMPARAM> *out, QString *error) {
    const QString select = QStringLiteral(
        "ID, KEYID, HOSTNAME, KEYTYPEID, SERIALPORTNAME, BAUDRATE, STOPBIT, DATABIT, CHECKBIT");
    return loadTable(
        db, QStringLiteral("CFGWFKEYCOMMPARAM"), select,
        [](sql::Cells &c, arp::CFGWFKEYCOMMPARAM *r) {
            r->ID = c.integer();
            r->KEYID = c.integer();
            r->HOSTNAME = c.text();
            r->KEYTYPEID = c.integer();
            r->SERIALPORTNAME = c.text();
            r->BAUDRATE = c.integer();
            r->STOPBIT = c.integer();
            r->DATABIT = c.integer();
            r->CHECKBIT = c.integer();
        },
        out, error);
}

// 兼容存量库仅填 WFDEFAULTOPERTERM / WFEQUIPOPERTERM / WFEQUIPLOCK 而未填 CFGWF* 表的场景。
bool loadLegacyFallbacks(db::Database &db, WfTables *out, QString *error) {
    if (out->defaultTerms.isEmpty()) {
        QList<arp::WFDEFAULTOPERTERM> legacyDefaults;
        if (!loadTable(
                db, QStringLiteral("WFDEFAULTOPERTERM"),
                QStringLiteral("ID, EQUIPTYPEID, OPERTYPE, OPERTERM, INSERTBEFORE, INSERTAFTER"),
                [](sql::Cells &c, arp::WFDEFAULTOPERTERM *r) {
                    r->ID = c.integer();
                    r->EQUIPTYPEID = c.integer();
                    r->OPERTYPE = c.integer();
                    r->OPERTERM = c.text();
                    r->INSERTBEFORE = c.text();
                    r->INSERTAFTER = c.text();
                },
                &legacyDefaults, error)) {
            return false;
        }
        for (int i = 0; i < legacyDefaults.size(); ++i) {
            const arp::WFDEFAULTOPERTERM &src = legacyDefaults.at(i);
            arp::CFGWFDEFAULTOPERTERM dst;
            dst.ID = src.ID;
            dst.OPERTERMID = src.ID;
            dst.EQUIPTYPEID = src.EQUIPTYPEID;
            dst.OPERTYPE = src.OPERTYPE;
            dst.OPERTERM = src.OPERTERM;
            out->defaultTerms.append(dst);
        }
    }
    if (out->equipTerms.isEmpty()) {
        QList<arp::WFEQUIPOPERTERM> legacyEquips;
        if (!loadTable(
                db, QStringLiteral("WFEQUIPOPERTERM"),
                QStringLiteral("ID, EQUIPID, OPERTYPE, OPERTERM, INSERTBEFORE, INSERTAFTER"),
                [](sql::Cells &c, arp::WFEQUIPOPERTERM *r) {
                    r->ID = c.integer();
                    r->EQUIPID = c.integer();
                    r->OPERTYPE = c.integer();
                    r->OPERTERM = c.text();
                    r->INSERTBEFORE = c.text();
                    r->INSERTAFTER = c.text();
                },
                &legacyEquips, error)) {
            return false;
        }
        for (int i = 0; i < legacyEquips.size(); ++i) {
            const arp::WFEQUIPOPERTERM &src = legacyEquips.at(i);
            qint64 equipType = 0;
            for (int e = 0; e < out->equips.size(); ++e) {
                if (out->equips.at(e).EQUIPID == src.EQUIPID) {
                    equipType = out->equips.at(e).EQUIPTYPE;
                    break;
                }
            }
            qint64 termId = 0;
            for (int d = 0; d < out->defaultTerms.size(); ++d) {
                if (out->defaultTerms.at(d).EQUIPTYPEID == equipType &&
                    out->defaultTerms.at(d).OPERTYPE == src.OPERTYPE) {
                    termId = out->defaultTerms.at(d).OPERTERMID;
                    break;
                }
            }
            if (termId == 0) {
                termId = 1000000 + src.ID;
                arp::CFGWFDEFAULTOPERTERM synth;
                synth.ID = termId;
                synth.OPERTERMID = termId;
                synth.EQUIPTYPEID = equipType;
                synth.OPERTYPE = src.OPERTYPE;
                out->defaultTerms.append(synth);
            }
            arp::CFGWFEQUIPOPERTERM dst;
            dst.ID = src.ID;
            dst.EQUIPOPERTERMID = src.ID;
            dst.EQUIPID = src.EQUIPID;
            dst.OPERTERMID = termId;
            dst.EQUIPOPERTERM = src.OPERTERM;
            out->equipTerms.append(dst);
            if (!src.INSERTBEFORE.trimmed().isEmpty() || !src.INSERTAFTER.trimmed().isEmpty()) {
                arp::CFGWFLINKDEFINE link;
                link.ID = 1000000 + src.ID;
                link.EQUIPID = src.EQUIPID;
                link.OPERTERMID = termId;
                link.OPERINSERTBEFORE = src.INSERTBEFORE;
                link.OPERINSERTAFTER = src.INSERTAFTER;
                out->linkDefines.append(link);
            }
        }
    }
    if (out->equipLocks.isEmpty()) {
        QList<arp::WFEQUIPLOCK> legacyLocks;
        if (!loadTable(
                db, QStringLiteral("WFEQUIPLOCK"),
                QStringLiteral("ID, EQUIPID, OPERTYPE, LOCKTYPE, LOCKCODE"),
                [](sql::Cells &c, arp::WFEQUIPLOCK *r) {
                    r->ID = c.integer();
                    r->EQUIPID = c.integer();
                    r->OPERTYPE = c.integer();
                    r->LOCKTYPE = c.integer();
                    r->LOCKCODE = c.integer();
                },
                &legacyLocks, error)) {
            return false;
        }
        for (int i = 0; i < legacyLocks.size(); ++i) {
            const arp::WFEQUIPLOCK &src = legacyLocks.at(i);
            arp::CFGWFEQUIPLOCK dst;
            dst.ID = src.ID;
            dst.EQUIPLOCKID = src.ID;
            dst.EQUIPID = src.EQUIPID;
            dst.OPERTYPE = src.OPERTYPE;
            dst.WFLOCKTYPEID = src.LOCKTYPE;
            dst.LOCKCODE = src.LOCKCODE;
            out->equipLocks.append(dst);
        }
    }
    return true;
}

}  // namespace

bool WfConfigLoader::load(db::Database &db, WfTables *out, QString *error) const {
    const config::ConfigLoader loader;
    QList<config::ConfigRow<arp::SYSINFOTABLE>> sysInfo;
    QList<config::ConfigRow<arp::CFGSITE>> sites;
    QList<config::ConfigRow<arp::CFGBAY>> bays;
    QList<config::ConfigRow<arp::CFGEQUIP>> equips;
    QList<config::ConfigRow<arp::RTDIGITAL>> digitals;
    QList<config::ConfigRow<arp::RTCONTROL>> controls;
    if (!loader.loadSysInfo(db, &sysInfo, error) || !loader.loadSites(db, &sites, error) ||
        !loader.loadBays(db, &bays, error) || !loader.loadEquips(db, &equips, error) ||
        !loader.loadDigitals(db, &digitals, error) || !loader.loadControls(db, &controls, error)) {
        return false;
    }
    out->sysInfo = rowsOf(sysInfo);
    out->sites = rowsOf(sites);
    out->bays = rowsOf(bays);
    out->equips = rowsOf(equips);
    out->digitals = rowsOf(digitals);
    out->controls = rowsOf(controls);
    return loadSysParams(db, &out->sysParams, error) && loadRules(db, &out->rules, error) &&
           loadWarningTypes(db, &out->warningTypes, error) &&
           loadDefaultTerms(db, &out->defaultTerms, error) &&
           loadEquipTerms(db, &out->equipTerms, error) &&
           loadLinkDefines(db, &out->linkDefines, error) &&
           loadTicketTemplates(db, &out->ticketTemplates, error) &&
           loadHosts(db, &out->hosts, error) &&
           loadSigMaps(db, &out->sigMaps, error) &&
           loadEquipLocks(db, &out->equipLocks, error) &&
           loadLockTypes(db, &out->lockTypes, error) &&
           loadKeyCommParams(db, &out->keyCommParams, error) &&
           loadLegacyFallbacks(db, out, error) &&
           SignStore::loadModels(db, &out->signModels, error) &&
           SignStore::loadActiveSigns(db, &out->activeSigns, error);
}

}  // namespace wf
}  // namespace arp
