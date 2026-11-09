#include "sample_data.h"

#include "field_rules.h"
#include "schema.h"
#include "store.h"
#include "studio_ui.h"

namespace {

bool setColumn(QVector<QString>* row, const TableDef* def, const char* name,
               const QString& value, QString* error) {
    if (def == nullptr || row == nullptr) {
        return false;
    }
    const int index = def->indexOf(QString::fromLatin1(name));
    if (index < 0) {
        if (error != nullptr) {
            *error = QString::fromLatin1(name);
        }
        return false;
    }
    (*row)[index] = value;
    return true;
}

void setIf(QVector<QString>* row, const TableDef* def, const char* name, const QString& value) {
    if (def == nullptr || row == nullptr) {
        return;
    }
    const int index = def->indexOf(QString::fromLatin1(name));
    if (index >= 0) {
        (*row)[index] = value;
    }
}

bool commit(StudioStore* store, const char* table, const QVector<QString>& row, QString* error) {
    return store->appendSample(QString::fromLatin1(table), row, error);
}

bool addPoint(StudioStore* store, const char* table, const char* pk, const char* id,
              const char* equipId, const char* unitId, QString* error) {
    const QString tableName = QString::fromLatin1(table);
    const TableDef* def = findTable(tableName);
    QVector<QString> row = store->blankRow(tableName);
    if (def == nullptr || row.size() != def->columns.size()) {
        if (error != nullptr) {
            *error = StudioUi::tr("The point table is missing");
        }
        return false;
    }
    if (!setColumn(&row, def, pk, QString::fromLatin1(id), error)) {
        return false;
    }
    setIf(&row, def, "SITEID", QString::fromLatin1("1"));
    setIf(&row, def, "BAYID", QString::fromLatin1("1"));
    setIf(&row, def, "EQUIPID", QString::fromLatin1(equipId));
    setIf(&row, def, "UNITID", QString::fromLatin1(unitId));
    setIf(&row, def, "NODEALIAID", QString::fromLatin1("1"));
    setIf(&row, def, "UNITMODELID", QString::fromLatin1("1"));
    setIf(&row, def, "POINTID", QString::fromLatin1(id));
    return commit(store, table, row, error);
}

bool addGroup(StudioStore* store, const char* id, const QString& name, const char* authority,
              const char* same, const char* superGroup, const char* oper, const char* mon,
              const char* wf, const char* wfBase, const char* wfExpand,
              const char* monitorBase, const char* monitorExpand, QString* error) {
    const TableDef* def = findTable(QLatin1String("CFGSYSUSERGROUP"));
    QVector<QString> row = store->blankRow(QLatin1String("CFGSYSUSERGROUP"));
    if (!setColumn(&row, def, "ID", QString::fromLatin1(id), error)
        || !setColumn(&row, def, "USERGROUPNAME", name, error)
        || !setColumn(&row, def, "USERGROUPAUTHORITY", QString::fromLatin1(authority), error)
        || !setColumn(&row, def, "SAMEAUTHORITY", QString::fromLatin1(same), error)
        || !setColumn(&row, def, "SUPERUSERGROUP", QString::fromLatin1(superGroup), error)
        || !setColumn(&row, def, "ALLOWOPER", QString::fromLatin1(oper), error)
        || !setColumn(&row, def, "ALLOWMON", QString::fromLatin1(mon), error)
        || !setColumn(&row, def, "WFAUTHORITY", QString::fromLatin1(wf), error)
        || !setColumn(&row, def, "WFAUTHORITYBASE", QString::fromLatin1(wfBase), error)
        || !setColumn(&row, def, "WFAUTHORITYEXPAND", QString::fromLatin1(wfExpand), error)
        || !setColumn(&row, def, "MONITORAUTHORITYBASE", QString::fromLatin1(monitorBase), error)
        || !setColumn(&row, def, "MONITORAUTHORITYEXPAND", QString::fromLatin1(monitorExpand), error)
        || !commit(store, "CFGSYSUSERGROUP", row, error)) {
        return false;
    }
    return true;
}

bool addUser(StudioStore* store, const char* id, const QString& name, const char* group,
             const char* authority, const char* oper, const char* mon,
             const char* wf, const char* wfBase, const char* wfExpand,
             const char* monitorBase, const char* monitorExpand, QString* error) {
    const TableDef* def = findTable(QLatin1String("CFGSYSUSER"));
    QVector<QString> row = store->blankRow(QLatin1String("CFGSYSUSER"));
    if (!setColumn(&row, def, "PERSONID", QString::fromLatin1(id), error)
        || !setColumn(&row, def, "PERSONNAME", name, error)
        || !setColumn(&row, def, "USERGROUPID", QString::fromLatin1(group), error)
        || !setColumn(&row, def, "USERAUTHORITY", QString::fromLatin1(authority), error)
        || !setColumn(&row, def, "ALLOWOPER", QString::fromLatin1(oper), error)
        || !setColumn(&row, def, "ALLOWMON", QString::fromLatin1(mon), error)
        || !setColumn(&row, def, "WFAUTHORITY", QString::fromLatin1(wf), error)
        || !setColumn(&row, def, "WFAUTHORITYBASE", QString::fromLatin1(wfBase), error)
        || !setColumn(&row, def, "WFAUTHORITYEXPAND", QString::fromLatin1(wfExpand), error)
        || !setColumn(&row, def, "MONITORAUTHORITYBASE", QString::fromLatin1(monitorBase), error)
        || !setColumn(&row, def, "MONITORAUTHORITYEXPAND", QString::fromLatin1(monitorExpand), error)
        || !commit(store, "CFGSYSUSER", row, error)) {
        return false;
    }
    return true;
}

bool addStandard(StudioStore* store, const char* id, const QString& name, const char* authority,
                 QString* error) {
    const TableDef* def = findTable(QLatin1String("STDUSERGROUPAUTHORITY"));
    QVector<QString> row = store->blankRow(QLatin1String("STDUSERGROUPAUTHORITY"));
    if (!setColumn(&row, def, "USERGROUPID", QString::fromLatin1(id), error)
        || !setColumn(&row, def, "USERGROUPNAME", name, error)
        || !setColumn(&row, def, "GROUPAUTHORITY", QString::fromLatin1(authority), error)
        || !commit(store, "STDUSERGROUPAUTHORITY", row, error)) {
        return false;
    }
    return true;
}

}  // namespace

bool fillSampleData(StudioStore* store, QString* error) {
    if (store == nullptr) {
        return false;
    }

    /* 厂站名称、节点地址和口令不写入示例。树和表格用编号显示。 */
    {
        const TableDef* def = findTable(QLatin1String("CFGSITE"));
        QVector<QString> row = store->blankRow(QLatin1String("CFGSITE"));
        if (!setColumn(&row, def, "SITEID", QString::fromLatin1("1"), error)
            || !setColumn(&row, def, "SITETYPE", QString::fromLatin1("1"), error)
            || !commit(store, "CFGSITE", row, error)) {
            return false;
        }
    }
    {
        const TableDef* def = findTable(QLatin1String("CFGBAY"));
        QVector<QString> row = store->blankRow(QLatin1String("CFGBAY"));
        if (!setColumn(&row, def, "BAYID", QString::fromLatin1("1"), error)
            || !setColumn(&row, def, "SITEID", QString::fromLatin1("1"), error)
            || !setColumn(&row, def, "ABNORMALFLASHFLAG", QString::fromLatin1("0"), error)
            || !commit(store, "CFGBAY", row, error)) {
            return false;
        }
    }
    {
        const TableDef* def = findTable(QLatin1String("CFGEQUIP"));
        QVector<QString> first = store->blankRow(QLatin1String("CFGEQUIP"));
        QVector<QString> second = store->blankRow(QLatin1String("CFGEQUIP"));
        if (!setColumn(&first, def, "EQUIPID", QString::fromLatin1("1"), error)
            || !setColumn(&first, def, "BAYID", QString::fromLatin1("1"), error)
            || !setColumn(&first, def, "LINKUNITID", QString::fromLatin1("1"), error)
            || !setColumn(&first, def, "ABNORMALFLASHFLAG", QString::fromLatin1("0"), error)
            || !commit(store, "CFGEQUIP", first, error)) {
            return false;
        }
        if (!setColumn(&second, def, "EQUIPID", QString::fromLatin1("2"), error)
            || !setColumn(&second, def, "BAYID", QString::fromLatin1("1"), error)
            || !setColumn(&second, def, "LINKUNITID", QString::fromLatin1("2"), error)
            || !setColumn(&second, def, "ABNORMALFLASHFLAG", QString::fromLatin1("1"), error)
            || !commit(store, "CFGEQUIP", second, error)) {
            return false;
        }
    }
    {
        const TableDef* def = findTable(QLatin1String("RTUNITINFO"));
        for (int i = 1; i <= 2; ++i) {
            QVector<QString> row = store->blankRow(QLatin1String("RTUNITINFO"));
            const QString id = QString::number(i);
            const QString online = i == 1 ? QString::fromLatin1("1") : QString::fromLatin1("0");
            if (!setColumn(&row, def, "UNITID", id, error)
                || !setColumn(&row, def, "SITEID", QString::fromLatin1("1"), error)
                || !setColumn(&row, def, "BAYID", QString::fromLatin1("1"), error)
                || !setColumn(&row, def, "UNITMODELID", QString::fromLatin1("1"), error)
                || !setColumn(&row, def, "ONLINESTATUS", online, error)
                || !commit(store, "RTUNITINFO", row, error)) {
                return false;
            }
        }
    }

    if (!addPoint(store, "RTANALOG", "YCSIGNALID", "1", "1", "1", error)
        || !addPoint(store, "RTDIGITAL", "YXSIGNALID", "1", "1", "1", error)
        || !addPoint(store, "RTCONTROL", "CTRLSIGNALID", "1", "1", "1", error)
        || !addPoint(store, "RTPOWER", "YMSIGNALID", "1", "1", "1", error)
        || !addPoint(store, "ARPSET", "YSSIGNALID", "1", "1", "1", error)
        || !addPoint(store, "RTANALOG", "YCSIGNALID", "2", "2", "2", error)) {
        return false;
    }

    {
        const TableDef* def = findTable(QLatin1String("PROTOCOLS"));
        const char* ids[] = {"1", "2", "3", "4"};
        const char* protocolIds[] = {"103", "104", "3", "4"};
        const char* names[] = {"IEC 103", "IEC 104", "Modbus RTU", "Modbus TCP"};
        for (int i = 0; i < 4; ++i) {
            QVector<QString> row = store->blankRow(QLatin1String("PROTOCOLS"));
            if (!setColumn(&row, def, "ID", QString::fromLatin1(ids[i]), error)
                || !setColumn(&row, def, "PROTOCOLID", QString::fromLatin1(protocolIds[i]), error)
                || !setColumn(&row, def, "PROTOCOLNAME", QString::fromLatin1(names[i]), error)
                || !setColumn(&row, def, "REALPROTOCOLID", QString::fromLatin1(protocolIds[i]), error)
                || !commit(store, "PROTOCOLS", row, error)) {
                return false;
            }
        }
    }
    {
        const TableDef* def = findTable(QLatin1String("CFGCOMMPORT"));
        const char* ids[] = {"1", "2", "3"};
        const char* types[] = {"1", "2", "3"};
        const char* protocols[] = {"103", "104", "3"};
        for (int i = 0; i < 3; ++i) {
            QString portName = StudioUi::tr("CAN");
            if (i == 0) {
                portName = StudioUi::tr("Serial port");
            } else if (i == 1) {
                portName = StudioUi::tr("Network port");
            }
            QVector<QString> row = store->blankRow(QLatin1String("CFGCOMMPORT"));
            if (!setColumn(&row, def, "PORTID", QString::fromLatin1(ids[i]), error)
                || !setColumn(&row, def, "NODEALIAID", QString::fromLatin1("1"), error)
                || !setColumn(&row, def, "SITEID", QString::fromLatin1("1"), error)
                || !setColumn(&row, def, "PORTINSECTID", QString::fromLatin1(ids[i]), error)
                || !setColumn(&row, def, "PORTNAME", portName, error)
                || !setColumn(&row, def, "PORTTYPE", QString::fromLatin1(types[i]), error)
                || !setColumn(&row, def, "PORTPROTOCOLID", QString::fromLatin1(protocols[i]), error)
                || !setColumn(&row, def, "IFOPENED", QString::fromLatin1("1"), error)) {
                return false;
            }
            if (i == 0) {
                setIf(&row, def, "PARAASYNBAUD", QString::fromLatin1("9600"));
                setIf(&row, def, "PARAASYNDATABIT", QString::fromLatin1("8"));
                setIf(&row, def, "PARAASYNSTOPBIT", QString::fromLatin1("1"));
            }
            if (i == 2) {
                setIf(&row, def, "PARACANSPEED", QString::fromLatin1("500"));
            }
            if (!commit(store, "CFGCOMMPORT", row, error)) {
                return false;
            }
        }
    }
    {
        const TableDef* def = findTable(QLatin1String("RTNODEINFO"));
        for (int i = 1; i <= 2; ++i) {
            QVector<QString> row = store->blankRow(QLatin1String("RTNODEINFO"));
            const QString id = QString::number(i);
            const bool host = i == 1;
            if (!setColumn(&row, def, "NODEID", id, error)
                || !setColumn(&row, def, "NODEALIAID", QString::fromLatin1("1"), error)
                || !setColumn(&row, def, "SITEID", QString::fromLatin1("1"), error)
                || !setColumn(&row, def, "NODETYPE", QString::fromLatin1("1"), error)
                || !setColumn(&row, def, "HOSTSLAVEPROP", host ? QString::fromLatin1("1") : QString::fromLatin1("0"), error)
                || !setColumn(&row, def, "BDOUBLENET", QString::fromLatin1("1"), error)
                || !setColumn(&row, def, "CARD1STATUS", QString::fromLatin1("1"), error)
                || !setColumn(&row, def, "CARD2STATUS", host ? QString::fromLatin1("1") : QString::fromLatin1("0"), error)
                || !setColumn(&row, def, "NODESTATUS", host ? QString::fromLatin1("1") : QString::fromLatin1("0"), error)
                || !commit(store, "RTNODEINFO", row, error)) {
                return false;
            }
        }
    }
    {
        /* 维护组是超级用户组。监视组只用监视位。标准组 SAMEAUTHORITY=1，功能位取 STD 的 4（前置端口）。 */
        if (!addGroup(store, "1", StudioUi::tr("Maintainer"), "0", "0", "1", "1", "1", "0", "0", "0", "-1", "-1", error)
            || !addGroup(store, "2", StudioUi::tr("Monitor"), "0", "0", "0", "0", "1", "0", "0", "0", "-1", "0", error)
            || !addGroup(store, "3", StudioUi::tr("Standard"), "0", "1", "0", "1", "1", "0", "0", "0", "0", "0", error)
            || !addUser(store, "1", StudioUi::tr("Maintainer"), "1", "0", "1", "1", "0", "0", "0", "-1", "-1", error)
            || !addUser(store, "2", StudioUi::tr("Monitor"), "2", "0", "0", "1", "0", "0", "0", "-1", "0", error)
            || !addUser(store, "3", StudioUi::tr("Standard"), "3", "63", "0", "0", "0", "0", "0", "0", "0", error)
            || !addStandard(store, "2", StudioUi::tr("Monitor"), "1", error)
            || !addStandard(store, "3", StudioUi::tr("Standard"), "4", error)) {
            return false;
        }
    }

    const QStringList categories = studioMessageCategories();
    for (int i = 0; i < categories.size(); ++i) {
        MessageRecord message;
        message.timeText = QString::fromLatin1("2026-01-01 08:00:%1").arg(i, 2, 10, QLatin1Char('0'));
        message.direction = (i % 2 == 0) ? StudioUi::tr("Uplink") : StudioUi::tr("Downlink");
        message.moduleName = (i % 2 == 0) ? StudioUi::tr("Front end") : StudioUi::tr("Acquisition");
        message.netName = (i % 2 == 0) ? StudioUi::tr("Network A") : StudioUi::tr("Network B");
        message.category = categories.at(i);
        message.hexText = QString::fromLatin1("0%1 00 01 02").arg(i);
        store->appendMessage(message);
    }
    return true;
}
