#include "arp/seqctrl/seq_store.h"

#include "arp/db/database.h"
#include "arp/db/sql_dialect.h"
#include "arp/db/transaction.h"
#include "arp/seqctrl/condition_evaluator.h"

#include <QtCore/QDateTime>
#include <QtCore/QHash>
#include <QtCore/QList>
#include <QtCore/QMutex>
#include <QtCore/QMutexLocker>
#include <QtCore/QThread>
#include <QtCore/QTime>

#include <algorithm>

namespace arp {
namespace seqctrl {

namespace {

struct ModelInfo {
    QString name;
    QString serverName61850;
};

struct UnitInfo {
    QString name;
    qint64 siteId;
    qint64 bayId;
    qint64 modelId;
    QString iedName;
    UnitInfo() : siteId(0), bayId(0), modelId(0) {}
};

struct UnitLookup {
    QHash<qint64, ModelInfo> models;
    QHash<qint64, UnitInfo> units;
    QHash<qint64, qint64> ctrlToYx;
};

bool fail(QString *error, const QString &message) {
    if (error != nullptr) {
        *error = message;
    }
    return false;
}

// 按 UTF-8 字节边界安全截断文本（对齐数据库列字节宽度，严禁切断多字节字符尾部续字节）。
QString truncateUtf8Bytes(const QString &text, int maxBytes) {
    if (maxBytes <= 0 || text.isEmpty()) {
        return QString();
    }
    const QByteArray utf8 = text.toUtf8();
    if (utf8.size() <= maxBytes) {
        return text;
    }
    int cut = maxBytes;
    while (cut > 0 && (static_cast<unsigned char>(utf8.at(cut)) & 0xC0u) == 0x80u) {
        --cut;
    }
    return QString::fromUtf8(utf8.constData(), cut);
}

DbParam optionalTruncatedText(const QString &text, int maxBytes) {
    if (text.isEmpty()) {
        return DbParam::nullParam();
    }
    return DbParam::text(truncateUtf8Bytes(text, maxBytes));
}

QDateTime wholeSecondUtc(qint64 utcMs) {
    const QDateTime dt =
        utcMs > 0 ? QDateTime::fromMSecsSinceEpoch(utcMs) : QDateTime::currentDateTime();
    const QTime t = dt.time();
    return QDateTime(dt.date(), QTime(t.hour(), t.minute(), t.second()));
}

QString replaceIedPrefix(const QString &ref, const QString &serverName, const QString &iedName) {
    if (ref.isEmpty() || serverName.isEmpty() || iedName.isEmpty() || serverName == iedName) {
        return ref;
    }
    if (ref.startsWith(serverName)) {
        return iedName + ref.mid(serverName.size());
    }
    return ref;
}

bool queryMaxId(db::Database *db, const QString &sql, qint64 *out, QString *error) {
    QList<DbRow> rows;
    if (!db->queryRows(sql, QList<DbParam>(), &rows, error)) {
        return false;
    }
    *out = 0;
    if (!rows.isEmpty() && !rows.first().isEmpty() && !rows.first().first().isNull()) {
        *out = rows.first().first().toInteger(0);
    }
    return true;
}

QMutex &localSeqMutex() {
    static QMutex s_mutex;
    return s_mutex;
}

// 在事务内先对 HTLOCALID 单列执行原地 UPDATE 获取跨进程写锁，再读取当前序号；
// 表为空时插入全 0 初始行（保证不改写其他并发服务的序号列，同时避免与 AGVC 并发写 HTVQCLOG 撞主键）。
bool lockAndReadLocalSeq(db::Database *db, const char *colName, qint64 *seqOut, QString *error) {
    const QString col = QString::fromLatin1(colName);
    const QString lockSql = QStringLiteral("UPDATE \"HTLOCALID\" SET \"%1\" = \"%1\"").arg(col);
    if (!db->exec(lockSql, error)) {
        return false;
    }
    QList<DbRow> localRows;
    const QString selSql = QStringLiteral("SELECT \"%1\" FROM \"HTLOCALID\"").arg(col);
    if (!db->queryRows(selSql, QList<DbParam>(), &localRows, error)) {
        return false;
    }
    *seqOut = 0;
    if (localRows.isEmpty()) {
        if (!db->exec(QStringLiteral("INSERT INTO \"HTLOCALID\" (\"FAULTCURVEID\", \"VQCID\", "
                                     "\"COSID\", \"SOEID\", \"OVERLIMITID\", \"OPERATIONID\", "
                                     "\"RELAYSETTINGID\") VALUES (0, 0, 0, 0, 0, 0, 0)"),
                      error)) {
            return false;
        }
        return db->exec(lockSql, error);
    }
    for (int i = 0; i < localRows.size(); ++i) {
        if (!localRows.at(i).isEmpty() && !localRows.at(i).first().isNull()) {
            *seqOut = std::max(*seqOut, localRows.at(i).first().toInteger(0));
        }
    }
    return true;
}

void fillControlMetaUnitFields(const UnitLookup &lookup, const SeqCatalog &cat,
                               const QString &rawMms, ControlMeta *cm) {
    const UnitInfo ui = lookup.units.value(cm->unitId);
    const ModelInfo mi = lookup.models.value(ui.modelId);
    const QString ied = ui.iedName.isEmpty() ? mi.serverName61850 : ui.iedName;
    cm->mmsVarName = replaceIedPrefix(rawMms, mi.serverName61850, ied);
    cm->unitName = ui.name;
    cm->modelId = ui.modelId;
    cm->modelName = mi.name;
    cm->bayName = cat.bayNames.value(cm->bayId);
    cm->siteName = cat.siteNames.value(cm->siteId);
}

bool loadSiteBayAndUnitMaps(db::Database *db, SeqCatalog *out, UnitLookup *lookup, QString *error) {
    QList<DbRow> rows;
    if (!db->queryRows(QStringLiteral("SELECT \"SITEID\", \"SITENAME\" FROM \"CFGSITE\""),
                       QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() >= 2) {
            out->siteNames.insert(rows.at(i).at(0).toInteger(0), rows.at(i).at(1).text().trimmed());
        }
    }

    rows.clear();
    if (!db->queryRows(QStringLiteral("SELECT \"BAYID\", \"BAYNAME\" FROM \"CFGBAY\""),
                       QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() >= 2) {
            out->bayNames.insert(rows.at(i).at(0).toInteger(0), rows.at(i).at(1).text().trimmed());
        }
    }

    rows.clear();
    if (!db->queryRows(
            QStringLiteral("SELECT \"UNITMODELID\", \"UNITMODELNAME\", \"SERVERNAME61850\" "
                           "FROM \"CFGUNITMODEL\""),
            QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() >= 3) {
            ModelInfo mi;
            mi.name = rows.at(i).at(1).text().trimmed();
            mi.serverName61850 = rows.at(i).at(2).text().trimmed();
            lookup->models.insert(rows.at(i).at(0).toInteger(0), mi);
        }
    }

    rows.clear();
    if (!db->queryRows(QStringLiteral("SELECT \"UNITID\", \"UNITNAME\", \"SITEID\", \"BAYID\", "
                                      "\"UNITMODELID\", \"IEDNAME\" FROM \"RTUNITINFO\""),
                       QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() >= 6) {
            UnitInfo ui;
            ui.name = rows.at(i).at(1).text().trimmed();
            ui.siteId = rows.at(i).at(2).toInteger(0);
            ui.bayId = rows.at(i).at(3).toInteger(0);
            ui.modelId = rows.at(i).at(4).toInteger(0);
            ui.iedName = rows.at(i).at(5).text().trimmed();
            lookup->units.insert(rows.at(i).at(0).toInteger(0), ui);
        }
    }

    rows.clear();
    if (!db->queryRows(QStringLiteral("SELECT \"YXSIGNALID\", \"LINKCTRLID\" FROM \"RTDIGITAL\" "
                                      "WHERE \"LINKCTRLID\" > 0"),
                       QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() >= 2) {
            const qint64 yxId = rows.at(i).at(0).toInteger(0);
            const qint64 ctrlId = rows.at(i).at(1).toInteger(0);
            if (ctrlId > 0 && !lookup->ctrlToYx.contains(ctrlId)) {
                lookup->ctrlToYx.insert(ctrlId, yxId);
            }
        }
    }
    return true;
}

bool loadSgcbAndControlTargets(db::Database *db, const UnitLookup &lookup, SeqCatalog *out,
                               QString *error) {
    QList<DbRow> rows;
    if (!db->queryRows(
            QStringLiteral("SELECT \"ID\", \"DEVICEID\", \"LDNAME\", \"SGCBNAME\", \"MODELID\" "
                           "FROM \"SGCBTABLE61850\""),
            QList<DbParam>(), &rows, error)) {
        return false;
    }
    struct RawModelSgcb {
        qint64 id;
        qint64 modelId;
        QString ldName;
        QString sgcbName;
    };
    QHash<qint64, RawModelSgcb> modelSgcbs;
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() < 5) {
            continue;
        }
        const qint64 rowId = rows.at(i).at(0).toInteger(0);
        const qint64 devId = rows.at(i).at(1).toInteger(0);
        const QString rawLd = rows.at(i).at(2).text().trimmed();
        QString rawSg = rows.at(i).at(3).text().trimmed();
        const int slash = rawSg.lastIndexOf(QLatin1Char('/'));
        if (slash >= 0) {
            rawSg = rawSg.mid(slash + 1).trimmed();
        }
        const qint64 mdlId = rows.at(i).at(4).toInteger(0);
        if (devId > 0) {
            if (out->sgcbsByUnit.contains(devId)) {
                continue;
            }
            SgcbMeta sg;
            sg.id = rowId;
            sg.deviceId = devId;
            sg.modelId = mdlId;
            const UnitInfo ui = lookup.units.value(devId);
            const ModelInfo mi = lookup.models.value(ui.modelId > 0 ? ui.modelId : mdlId);
            const QString ied = ui.iedName.isEmpty() ? mi.serverName61850 : ui.iedName;
            sg.ldName = replaceIedPrefix(rawLd, mi.serverName61850, ied);
            sg.sgcbName = rawSg;
            sg.unitName = ui.name;
            sg.modelName = mi.name;
            sg.bayId = ui.bayId;
            sg.bayName = out->bayNames.value(ui.bayId);
            sg.siteName = out->siteNames.value(ui.siteId);
            out->sgcbsByUnit.insert(devId, sg);
        } else if (mdlId > 0 && !modelSgcbs.contains(mdlId)) {
            RawModelSgcb ms;
            ms.id = rowId;
            ms.modelId = mdlId;
            ms.ldName = rawLd;
            ms.sgcbName = rawSg;
            modelSgcbs.insert(mdlId, ms);
        }
    }
    for (QHash<qint64, UnitInfo>::const_iterator uit = lookup.units.constBegin();
         uit != lookup.units.constEnd(); ++uit) {
        const qint64 unitId = uit.key();
        const UnitInfo &ui = uit.value();
        if (unitId <= 0 || out->sgcbsByUnit.contains(unitId) || !modelSgcbs.contains(ui.modelId)) {
            continue;
        }
        const RawModelSgcb &ms = modelSgcbs.value(ui.modelId);
        const ModelInfo mi = lookup.models.value(ui.modelId);
        const QString ied = ui.iedName.isEmpty() ? mi.serverName61850 : ui.iedName;
        SgcbMeta sg;
        sg.id = ms.id;
        sg.deviceId = unitId;
        sg.modelId = ui.modelId;
        sg.ldName = replaceIedPrefix(ms.ldName, mi.serverName61850, ied);
        sg.sgcbName = ms.sgcbName;
        sg.unitName = ui.name;
        sg.modelName = mi.name;
        sg.bayId = ui.bayId;
        sg.bayName = out->bayNames.value(ui.bayId);
        sg.siteName = out->siteNames.value(ui.siteId);
        out->sgcbsByUnit.insert(unitId, sg);
    }

    rows.clear();
    if (!db->queryRows(
            QStringLiteral("SELECT \"CTRLSIGNALID\", \"CTRLSIGNALNAME\", \"CONTROLTYPE\", "
                           "\"UNITID\", \"EQUIPID\", \"BAYID\", \"SITEID\", \"MMSVARNAME\" "
                           "FROM \"RTCONTROL\""),
            QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() < 8) {
            continue;
        }
        ControlMeta cm;
        cm.signalId = rows.at(i).at(0).toInteger(0);
        cm.targetKind = rtdb::SetpointTargetControl;
        cm.signalName = rows.at(i).at(1).text().trimmed();
        cm.controlType = rows.at(i).at(2).toInteger(0);
        cm.unitId = rows.at(i).at(3).toInteger(0);
        cm.equipId = rows.at(i).at(4).toInteger(0);
        cm.bayId = rows.at(i).at(5).toInteger(0);
        cm.siteId = rows.at(i).at(6).toInteger(0);
        cm.linkedYxId = lookup.ctrlToYx.value(cm.signalId, 0);
        fillControlMetaUnitFields(lookup, *out, rows.at(i).at(7).text().trimmed(), &cm);
        out->controls.insert(cm.signalId, cm);
    }

    rows.clear();
    if (!db->queryRows(
            QStringLiteral("SELECT \"YSSIGNALID\", \"YSSIGNALNAME\", \"UNITID\", \"EQUIPID\", "
                           "\"BAYID\", \"SITEID\", \"MMSVARNAME\" FROM \"ARPSET\""),
            QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() < 7) {
            continue;
        }
        ControlMeta cm;
        cm.signalId = rows.at(i).at(0).toInteger(0);
        cm.targetKind = rtdb::SetpointTargetArpSet;
        cm.signalName = rows.at(i).at(1).text().trimmed();
        cm.unitId = rows.at(i).at(2).toInteger(0);
        cm.equipId = rows.at(i).at(3).toInteger(0);
        cm.bayId = rows.at(i).at(4).toInteger(0);
        cm.siteId = rows.at(i).at(5).toInteger(0);
        fillControlMetaUnitFields(lookup, *out, rows.at(i).at(6).text().trimmed(), &cm);
        out->setpoints.insert(cm.signalId, cm);
    }
    return true;
}

bool loadScriptsAndGroups(db::Database *db, SeqCatalog *out, QString *error) {
    QList<DbRow> rows;
    if (!db->queryRows(
            QStringLiteral("SELECT \"SCRIPTID\", \"SCRIPTEXP\" FROM \"RTSCRIPTEXPRESSINFO\""),
            QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() >= 2) {
            out->scripts.insert(rows.at(i).at(0).toInteger(0), rows.at(i).at(1).text().trimmed());
        }
    }

    rows.clear();
    if (!db->queryRows(
            QStringLiteral("SELECT \"DEVSTATUSGROUPID\", \"DEVSTATUSGROUPNAME\", \"LINKUNITID\", "
                           "\"SITEID\", \"LINKYSID\", \"FILECRCCODE\", \"BAYID\", "
                           "\"LINKVIRTUALSEQUNITID\", \"LINKVIRTUALSEQYSID\", "
                           "\"DEVSTATUSGROUPTYPE\" FROM \"SEQDEVSTATUSGROUP\""),
            QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() < 10) {
            continue;
        }
        DevStatusGroup g;
        g.DEVSTATUSGROUPID = rows.at(i).at(0).toInteger(0);
        g.DEVSTATUSGROUPNAME = rows.at(i).at(1).text().trimmed();
        g.LINKUNITID = rows.at(i).at(2).toInteger(0);
        g.SITEID = rows.at(i).at(3).toInteger(0);
        g.LINKYSID = rows.at(i).at(4).toInteger(0);
        g.FILECRCCODE = rows.at(i).at(5).toInteger(0);
        g.BAYID = rows.at(i).at(6).toInteger(0);
        g.LINKVIRTUALSEQUNITID = rows.at(i).at(7).toInteger(0);
        g.LINKVIRTUALSEQYSID = rows.at(i).at(8).toInteger(0);
        g.DEVSTATUSGROUPTYPE = rows.at(i).at(9).toInteger(0);
        out->groups.insert(g.DEVSTATUSGROUPID, g);
    }

    rows.clear();
    if (!db->queryRows(
            QStringLiteral("SELECT \"DEVSTATUSID\", \"DEVSTATUSNAME\", \"DEVSTATUSGROUPID\", "
                           "\"DEVSTATUSINGROUPNO\", \"DEVSTATUSFORMULAID\" FROM \"SEQDEVSTATUS\""),
            QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() < 5) {
            continue;
        }
        DevStatus st;
        st.DEVSTATUSID = rows.at(i).at(0).toInteger(0);
        st.DEVSTATUSNAME = rows.at(i).at(1).text().trimmed();
        st.DEVSTATUSGROUPID = rows.at(i).at(2).toInteger(0);
        st.DEVSTATUSINGROUPNO = rows.at(i).at(3).toInteger(0);
        st.DEVSTATUSFORMULAID = rows.at(i).at(4).toInteger(0);
        out->statuses.insert(st.DEVSTATUSID, st);
    }
    return true;
}

bool loadTicketsAndItems(db::Database *db, SeqCatalog *out, QString *error) {
    QList<DbRow> rows;
    if (!db->queryRows(
            QStringLiteral("SELECT \"SEQCTRLTICKETID\", \"SEQCTRLTICKETNAME\", "
                           "\"DEVSTATUSGROUPID\", \"SOURCEDEVSTATEID\", \"TARGETDEVSTATEID\", "
                           "\"ERROREXPID\", \"DEALERRORTYPE\", \"TICKETTYPE\", \"OVERTIME\", "
                           "\"SITEID\", \"BAYID\", \"LINKSEQYKID\", \"MULTISRCTICKETPROPERTY\", "
                           "\"TICKETUSERPROPERTY\" FROM \"SEQCTRLTICKET\""),
            QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() < 14) {
            continue;
        }
        SeqTicket t;
        t.SEQCTRLTICKETID = rows.at(i).at(0).toInteger(0);
        t.SEQCTRLTICKETNAME = rows.at(i).at(1).text().trimmed();
        t.DEVSTATUSGROUPID = rows.at(i).at(2).toInteger(0);
        t.SOURCEDEVSTATEID = rows.at(i).at(3).toInteger(0);
        t.TARGETDEVSTATEID = rows.at(i).at(4).toInteger(0);
        t.ERROREXPID = rows.at(i).at(5).toInteger(0);
        t.DEALERRORTYPE = rows.at(i).at(6).toInteger(0);
        t.TICKETTYPE = rows.at(i).at(7).toInteger(0);
        t.OVERTIME = rows.at(i).at(8).toInteger(0);
        t.SITEID = rows.at(i).at(9).toInteger(0);
        t.BAYID = rows.at(i).at(10).toInteger(0);
        t.LINKSEQYKID = rows.at(i).at(11).toInteger(0);
        t.MULTISRCTICKETPROPERTY = rows.at(i).at(12).toInteger(0);
        t.TICKETUSERPROPERTY = rows.at(i).at(13).toInteger(0);
        out->tickets.insert(t.SEQCTRLTICKETID, t);
    }

    rows.clear();
    if (!db->queryRows(
            QStringLiteral("SELECT \"SEQCTRLTICKETITEMID\", \"SEQCTRLTICKETITEMDESC\", "
                           "\"SEQCTRLTICKETID\", \"SEQCTRLTICKETITEMNO\", "
                           "\"EXECUTECONDITIONID\", \"CONFIRMCONDITIONID\", \"DELAYTIME\", "
                           "\"DEALERRORTYPE\", \"DEVICEID\", \"OPERTYPE\", "
                           "\"STATUSBEFOREOPER\", \"STATUSAFTEROPER\", \"ADDITIONALINFO\", "
                           "\"ADDITIONALTYPE\", \"AFFIRMTIME\", \"ORIGNOPERTERM\" "
                           "FROM \"SEQCTRLTICKETITEM\" ORDER BY \"SEQCTRLTICKETID\", "
                           "\"SEQCTRLTICKETITEMNO\", \"SEQCTRLTICKETITEMID\""),
            QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() < 16) {
            continue;
        }
        SeqTicketItem item;
        item.SEQCTRLTICKETITEMID = rows.at(i).at(0).toInteger(0);
        item.SEQCTRLTICKETITEMDESC = rows.at(i).at(1).text().trimmed();
        item.SEQCTRLTICKETID = rows.at(i).at(2).toInteger(0);
        item.SEQCTRLTICKETITEMNO = rows.at(i).at(3).toInteger(0);
        item.EXECUTECONDITIONID = rows.at(i).at(4).toInteger(0);
        item.CONFIRMCONDITIONID = rows.at(i).at(5).toInteger(0);
        item.DELAYTIME = rows.at(i).at(6).toInteger(0);
        item.DEALERRORTYPE = rows.at(i).at(7).toInteger(0);
        item.DEVICEID = rows.at(i).at(8).toInteger(0);
        item.OPERTYPE = rows.at(i).at(9).toInteger(0);
        item.STATUSBEFOREOPER = rows.at(i).at(10).toInteger(0);
        item.STATUSAFTEROPER = rows.at(i).at(11).toInteger(0);
        item.ADDITIONALINFO = rows.at(i).at(12).text().trimmed();
        item.ADDITIONALTYPE = rows.at(i).at(13).toInteger(0);
        item.AFFIRMTIME = rows.at(i).at(14).toInteger(0);
        item.ORIGNOPERTERM = rows.at(i).at(15).text().trimmed();

        const QHash<qint64, SeqTicket>::iterator tit = out->tickets.find(item.SEQCTRLTICKETID);
        if (tit != out->tickets.end()) {
            tit.value().items.append(item);
        }
    }
    return true;
}

}  // namespace

bool SeqStore::loadCatalog(db::Database *db, SeqCatalog *out, QString *error) {
    if (db == nullptr || !db->isOpen() || out == nullptr) {
        return fail(error, QStringLiteral("数据库连接未打开或参数无效"));
    }
    *out = SeqCatalog();

    UnitLookup lookup;
    if (!loadSiteBayAndUnitMaps(db, out, &lookup, error)) {
        return false;
    }
    if (!loadSgcbAndControlTargets(db, lookup, out, error)) {
        return false;
    }
    if (!loadScriptsAndGroups(db, out, error)) {
        return false;
    }
    return loadTicketsAndItems(db, out, error);
}

bool SeqStore::validateCatalog(const SeqCatalog &catalog, QVector<SeqValidationIssue> *issues) {
    bool hasError = false;
    auto report = [&](bool isErr, const QString &target, const QString &msg) {
        if (isErr) {
            hasError = true;
        }
        if (issues != nullptr) {
            issues->append(SeqValidationIssue(isErr, target, msg));
        }
    };

    ConditionEvaluator evaluator;
    if (!evaluator.isReady()) {
        report(true, QStringLiteral("calc"), evaluator.initError());
        return false;
    }

    auto checkScript = [&](qint64 scriptId, const QString &owner) {
        if (scriptId <= 0) {
            return;
        }
        if (!catalog.scripts.contains(scriptId)) {
            report(true, owner, QStringLiteral("引用的脚本 SCRIPTID=%1 不存在").arg(scriptId));
            return;
        }
        QString syntaxErr;
        if (!evaluator.validateExpression(catalog.scripts.value(scriptId), &syntaxErr)) {
            report(true, owner,
                   QStringLiteral("脚本 SCRIPTID=%1 编译失败：%2").arg(scriptId).arg(syntaxErr));
        }
    };

    for (QHash<qint64, DevStatus>::const_iterator it = catalog.statuses.constBegin();
         it != catalog.statuses.constEnd(); ++it) {
        const DevStatus &st = it.value();
        const QString tag = QStringLiteral("SEQDEVSTATUS:%1").arg(st.DEVSTATUSID);
        if (!catalog.groups.contains(st.DEVSTATUSGROUPID)) {
            report(true, tag, QStringLiteral("所属设备态组 %1 不存在").arg(st.DEVSTATUSGROUPID));
        }
        if (st.DEVSTATUSFORMULAID <= 0) {
            report(true, tag, QStringLiteral("设备态未配置有效判据公式 DEVSTATUSFORMULAID"));
        } else {
            checkScript(st.DEVSTATUSFORMULAID, tag);
        }
    }

    for (QHash<qint64, SeqTicket>::const_iterator it = catalog.tickets.constBegin();
         it != catalog.tickets.constEnd(); ++it) {
        const SeqTicket &t = it.value();
        const QString tag = QStringLiteral("SEQCTRLTICKET:%1").arg(t.SEQCTRLTICKETID);
        if (t.DEVSTATUSGROUPID > 0 && !catalog.groups.contains(t.DEVSTATUSGROUPID)) {
            report(true, tag, QStringLiteral("所属设备态组 %1 不存在").arg(t.DEVSTATUSGROUPID));
        }
        if (t.SOURCEDEVSTATEID > 0 && !catalog.statuses.contains(t.SOURCEDEVSTATEID)) {
            report(true, tag, QStringLiteral("起始设备态 %1 不存在").arg(t.SOURCEDEVSTATEID));
        }
        if (t.TARGETDEVSTATEID > 0 && !catalog.statuses.contains(t.TARGETDEVSTATEID)) {
            report(true, tag, QStringLiteral("目标设备态 %1 不存在").arg(t.TARGETDEVSTATEID));
        }
        checkScript(t.ERROREXPID, tag + QStringLiteral(".ERROREXPID"));
        if (t.items.isEmpty()) {
            report(true, tag, QStringLiteral("顺控票未配置任何步骤项"));
        }

        for (int i = 0; i < t.items.size(); ++i) {
            const SeqTicketItem &item = t.items.at(i);
            const QString iTag = QStringLiteral("%1#%2").arg(tag).arg(item.SEQCTRLTICKETITEMNO);
            checkScript(item.EXECUTECONDITIONID, iTag + QStringLiteral(".EXEC"));
            checkScript(item.CONFIRMCONDITIONID, iTag + QStringLiteral(".CONFIRM"));

            if (item.ADDITIONALTYPE == StepControl) {
                if (!catalog.controls.contains(item.DEVICEID)) {
                    report(true, iTag,
                           QStringLiteral("遥控项指向的 RTCONTROL=%1 不存在").arg(item.DEVICEID));
                }
            } else if (item.ADDITIONALTYPE == StepSetpoint) {
                if (!catalog.setpoints.contains(item.DEVICEID) &&
                    !catalog.controls.contains(item.DEVICEID)) {
                    report(true, iTag,
                           QStringLiteral("遥设项指向的 ARPSET/RTCONTROL=%1 不存在")
                               .arg(item.DEVICEID));
                }
            } else if (item.ADDITIONALTYPE == StepSettingGroup) {
                const quint32 sg = parseSettingGroupNumber(item);
                if (sg == 0u || sg > 255u) {
                    report(true, iTag, QStringLiteral("定值区切换项的区号必须为 1~255"));
                }
                const ControlMeta *meta = nullptr;
                if (catalog.setpoints.contains(item.DEVICEID)) {
                    meta = &catalog.setpoints.find(item.DEVICEID).value();
                } else if (catalog.controls.contains(item.DEVICEID)) {
                    meta = &catalog.controls.find(item.DEVICEID).value();
                }
                if (meta == nullptr) {
                    report(true, iTag,
                           QStringLiteral("定值区切换项指向的 ARPSET/RTCONTROL=%1 不存在")
                               .arg(item.DEVICEID));
                } else if (!meta->mmsVarName.contains(QStringLiteral("$SGCB")) &&
                           !meta->mmsVarName.endsWith(QStringLiteral("$ActSG"))) {
                    report(false, iTag,
                           QStringLiteral("定值区目标点 %1 的 MMSVARNAME(%2) 未指向 $SGCB/$ActSG")
                               .arg(item.DEVICEID)
                               .arg(meta->mmsVarName));
                }
            } else if (item.ADDITIONALTYPE != StepCheck && item.ADDITIONALTYPE != StepDelay &&
                       item.ADDITIONALTYPE != StepManualConfirm) {
                report(
                    true, iTag,
                    QStringLiteral("不支持的动作类型 ADDITIONALTYPE=%1").arg(item.ADDITIONALTYPE));
            }
        }
    }

    return !hasError;
}

bool SeqStore::appendRelaySettingLog(db::Database *db, const RelaySettingLogEntry &entry,
                                     QString *error) {
    if (db == nullptr || !db->isOpen()) {
        return fail(error, QStringLiteral("数据库未打开"));
    }

    QMutexLocker locker(&localSeqMutex());
    const db::SqlDialect dialect = db->dialect();
    const bool transactional = db->supportsTransactions() && !db->inTransaction();
    const int maxAttempts = transactional ? 8 : 1;

    const QString sql =
        QStringLiteral(
            "INSERT INTO \"HTRLYSETTINGLOG\" ("
            "\"ID\", \"SITENAME\", \"BAYID\", \"BAYNAME\", \"UNITID\", \"UNITNAME\", "
            "\"UNITMODELID\", \"UNITMODELNAME\", \"DEFGROUP\", \"DEFID\", \"DEFNAME\", "
            "\"DEFTYPENAME\", \"DEFDETAILNAME\", \"DEFDETAILPOSITION\", \"DEFTYPEID\", "
            "\"SETTINGDEFVALUE\", \"OLDDEFVALUE\", \"OPERATORNAME\", "
            "\"SUPERVISORNAME\", \"STARTTIME\") "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, 0, ?, ?, ?, 0, 0, ?, ?, ?, ?, %1)")
            .arg(dialect.dateSlot());

    for (int attempt = 0; attempt < maxAttempts; ++attempt) {
        QString attemptErr;
        db::Transaction tx(db);
        if (transactional && !tx.begin(&attemptErr)) {
            if (attempt + 1 == maxAttempts) {
                return fail(error, attemptErr);
            }
            QThread::msleep(static_cast<unsigned long>(3 * (attempt + 1)));
            continue;
        }

        // 仅锁定并推进 HTLOCALID.RELAYSETTINGID 单列，绝不覆写 COSID/SOEID/VQCID/OPERATIONID。
        qint64 seqId = 0;
        qint64 maxTableId = 0;
        if (!lockAndReadLocalSeq(db, "RELAYSETTINGID", &seqId, &attemptErr) ||
            !queryMaxId(db, QStringLiteral("SELECT MAX(\"ID\") FROM \"HTRLYSETTINGLOG\""),
                        &maxTableId, &attemptErr)) {
            if (!transactional || attempt + 1 == maxAttempts) {
                return fail(error, attemptErr);
            }
            QThread::msleep(static_cast<unsigned long>(3 * (attempt + 1)));
            continue;
        }
        const qint64 nextId = std::max(seqId, maxTableId) + 1;

        QList<DbParam> p;
        p << DbParam::integerParam(nextId) << optionalTruncatedText(entry.siteName, 50)
          << DbParam::integerParam(entry.bayId) << optionalTruncatedText(entry.bayName, 50)
          << DbParam::integerParam(entry.unitId) << optionalTruncatedText(entry.unitName, 50)
          << DbParam::integerParam(entry.modelId) << optionalTruncatedText(entry.modelName, 50)
          << DbParam::integerParam(entry.defGroup) << optionalTruncatedText(entry.defName, 50)
          << optionalTruncatedText(entry.defTypeName, 50)
          << optionalTruncatedText(entry.defDetailName, 50)
          << optionalTruncatedText(entry.settingDefValue, 50)
          << optionalTruncatedText(entry.oldDefValue, 50)
          << optionalTruncatedText(entry.operatorName, 50)
          << optionalTruncatedText(entry.supervisorName, 50)
          << db::SqlDialect::dateParam(wholeSecondUtc(entry.utcMs));
        QList<DbParam> upd;
        upd << DbParam::integerParam(nextId);
        if (!db->execParams(sql, p, &attemptErr) ||
            !db->execParams(QStringLiteral("UPDATE \"HTLOCALID\" SET \"RELAYSETTINGID\" = ?"), upd,
                            &attemptErr) ||
            (transactional && !tx.commit(&attemptErr))) {
            if (!transactional || attempt + 1 == maxAttempts) {
                return fail(error, attemptErr);
            }
            QThread::msleep(static_cast<unsigned long>(3 * (attempt + 1)));
            continue;
        }
        return true;
    }
    return false;
}

bool SeqStore::appendAuditLogs(db::Database *db, const QVector<SeqAuditLogEntry> &entries,
                               QString *error) {
    if (entries.isEmpty()) {
        return true;
    }
    if (db == nullptr || !db->isOpen()) {
        return fail(error, QStringLiteral("数据库未打开"));
    }

    QMutexLocker locker(&localSeqMutex());
    const db::SqlDialect dialect = db->dialect();
    const bool transactional = db->supportsTransactions() && !db->inTransaction();
    const int maxAttempts = transactional ? 8 : 1;

    const QString insertSql =
        QStringLiteral(
            "INSERT INTO \"HTVQCLOG\" ("
            "\"LOCALID\", \"REMOTEID\", \"ACTTIME\", \"SITEID\", \"SITENAME\", "
            "\"ACTDEVICEID\", \"ACTDEVICENAME\", \"TFUNITNAME\", \"ADJUSTSITE\", "
            "\"RECTYPE\", \"ACTTACTIC\", \"ACTRESULT\", \"ACTSET\", "
            "\"ACTINFOBEFORE\", \"ACTINFOAFTER\", \"ORIGSTATION\", \"OPERATORNAME\", "
            "\"SUPERVISORNAME\", \"FLAGACK\", \"ACKPERSON\") "
            "VALUES (?, 0, %1, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 0, ?)")
            .arg(dialect.dateSlot());

    for (int attempt = 0; attempt < maxAttempts; ++attempt) {
        QString attemptErr;
        db::Transaction tx(db);
        if (transactional && !tx.begin(&attemptErr)) {
            if (attempt + 1 == maxAttempts) {
                return fail(error, attemptErr);
            }
            QThread::msleep(static_cast<unsigned long>(3 * (attempt + 1)));
            continue;
        }

        qint64 vqcSeq = 0;
        qint64 maxLocalId = 0;
        if (!lockAndReadLocalSeq(db, "VQCID", &vqcSeq, &attemptErr) ||
            !queryMaxId(
                db,
                QStringLiteral("SELECT MAX(\"LOCALID\") FROM \"HTVQCLOG\" WHERE \"REMOTEID\" = 0"),
                &maxLocalId, &attemptErr)) {
            if (!transactional || attempt + 1 == maxAttempts) {
                return fail(error, attemptErr);
            }
            QThread::msleep(static_cast<unsigned long>(3 * (attempt + 1)));
            continue;
        }
        qint64 nextId = std::max(vqcSeq, maxLocalId);
        bool rowFailed = false;

        for (int i = 0; i < entries.size(); ++i) {
            const SeqAuditLogEntry &e = entries.at(i);
            nextId += 1;
            QList<DbParam> p;
            p << DbParam::integerParam(nextId) << db::SqlDialect::dateParam(wholeSecondUtc(e.utcMs))
              << DbParam::integerParam(e.siteId) << optionalTruncatedText(e.siteName, 80)
              << DbParam::integerParam(e.deviceId) << optionalTruncatedText(e.deviceName, 80)
              << optionalTruncatedText(e.tfUnitName, 80) << DbParam::integerParam(e.siteId)
              << DbParam::integerParam(e.recType) << DbParam::integerParam(e.actTactic)
              << optionalTruncatedText(e.actResult, 80) << optionalTruncatedText(e.actSet, 512)
              << optionalTruncatedText(e.actInfoBefore, 512)
              << optionalTruncatedText(e.actInfoAfter, 512)
              << optionalTruncatedText(e.origStation, 80)
              << optionalTruncatedText(e.operatorName, 80)
              << optionalTruncatedText(e.supervisorName, 80) << DbParam::nullParam();
            if (!db->execParams(insertSql, p, &attemptErr)) {
                rowFailed = true;
                break;
            }
        }

        QList<DbParam> upd;
        upd << DbParam::integerParam(nextId);
        if (rowFailed ||
            !db->execParams(QStringLiteral("UPDATE \"HTLOCALID\" SET \"VQCID\" = ?"), upd,
                            &attemptErr) ||
            (transactional && !tx.commit(&attemptErr))) {
            if (!transactional || attempt + 1 == maxAttempts) {
                return fail(error, attemptErr);
            }
            QThread::msleep(static_cast<unsigned long>(3 * (attempt + 1)));
            continue;
        }
        return true;
    }
    return false;
}

}  // namespace seqctrl
}  // namespace arp
